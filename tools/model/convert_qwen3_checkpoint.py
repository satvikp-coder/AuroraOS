"""Convert the original Qwen3-0.6B BF16 safetensors to an AURQ3V2 int8 object.

Usage: python tools/model/convert_qwen3_checkpoint.py model.safetensors model.aurq3
Use --format v3 for row-scaled int8 matrices and unchanged BF16 normalization
gains. Add --bf16-tail-layers 1 or 2 to preserve all matrices in the final
decoder layer(s). Matrix rows reconstruct as signed int8 times their stored
little-endian float32 scale. Quantization rounds to nearest, ties to even,
using that stored scale. Zero rows use scale 1. The following applies to V2.

The destination must be new and its filesystem must support hard links. Keep
the source immutable during conversion. Each tensor uses the greatest shift
in [0,31] for which max(abs(weight)) * 2**shift <= 127. For an all-zero
tensor shift is 0. Round to nearest with ties to even. Decode as q / 2**shift.
Finite inputs exceeding 127 and nonfinite inputs are rejected; no clipping.
Each representable value has absolute error at most 0.5 / 2**shift. This
per-tensor baseline does not calibrate activations or establish inference quality.
"""
import argparse
from array import array
import math
import os
from pathlib import Path
import struct
import sys
import tempfile

from check_qwen3_checkpoint import read_checkpoint_directory

CHUNK = 256 * 1024  # even number of bytes
LAYER_ROLES = (
    ("input_layernorm", 2), ("self_attn.q_proj", 3), ("self_attn.k_proj", 4),
    ("self_attn.v_proj", 5), ("self_attn.q_norm", 12), ("self_attn.k_norm", 13),
    ("self_attn.o_proj", 6), ("post_attention_layernorm", 11),
    ("mlp.gate_proj", 7), ("mlp.up_proj", 8), ("mlp.down_proj", 9),
)


def blocks(stream, offset, length):
    while length:
        stream.seek(offset)
        size = min(CHUNK, length)
        block = stream.read(size)
        if len(block) != size:
            raise ValueError("truncated tensor data")
        yield block
        offset += size
        length -= size


def words(block):
    result = array("H")
    result.frombytes(block)
    if sys.byteorder != "little":
        result.byteswap()
    return result


def bf16(bits):
    return struct.unpack("<f", struct.pack("<I", bits << 16))[0]


def tensor_shift(stream, offset, length, allow_scale_out=False):
    # Unsigned BF16 magnitudes are ordered by their bit representations.
    peak = 0
    for block in blocks(stream, offset, length):
        peak = max(peak, max(word & 0x7fff for word in words(block)))
    value = bf16(peak)
    if not math.isfinite(value) or (not allow_scale_out and value > 127) or value > 127 * (1 << 15):
        raise ValueError("unrepresentable BF16 weight")
    if value == 0:
        return 0
    shift = 31
    while math.ldexp(value, shift) > 127:
        shift -= 1
    return shift


def quantized_values(shift):
    # Cache a bounded 64 KiB lookup table for each shift actually encountered.
    table = bytearray(65536)
    for word in range(65536):
        x = math.ldexp(bf16(word), shift)
        if abs(x) <= 127:
            table[word] = round(x) & 255
    return table


def tensor_layout(layers, tied):
    yield "model.embed_tokens.weight", 65535, 1
    yield "model.norm.weight", 65535, 14
    if not tied:
        yield "lm_head.weight", 65535, 10
    for layer in range(layers):
        for name, role in LAYER_ROLES:
            yield f"model.layers.{layer}.{name}.weight", layer, role


ROW_I8_F32 = 1
PACKED_BF16 = 2


def write_v3_tensor(stream, out, offset, rows, cols, encoding, values):
    if encoding == PACKED_BF16:
        for block in blocks(stream, offset, 2 * rows * cols):
            if any((word & 0x7fff) >= 0x7f80 for word in words(block)):
                raise ValueError("nonfinite BF16 weight")
            out.write(block)
        return

    # Leave room for the scale plane and stream quantized rows directly to
    # disk. Scale memory is at most 4 * 151936 bytes (the embedding matrix).
    scale_start = out.tell()
    scales = bytearray()
    out.seek(scale_start + rows * 4)
    rows_per_batch = max(1, CHUNK // (2 * cols))
    for first in range(0, rows, rows_per_batch):
        count = min(rows_per_batch, rows - first)
        stream.seek(offset + first * cols * 2)
        raw = stream.read(count * cols * 2)
        if len(raw) != count * cols * 2:
            raise ValueError("truncated tensor data")
        batch = words(raw)
        quantized = bytearray()
        for start in range(0, len(batch), cols):
            row = batch[start:start + cols]
            peak = max(bits & 0x7fff for bits in row)
            if peak >= 0x7f80:
                raise ValueError("nonfinite BF16 weight")
            packed = struct.pack("<f", values[peak] / 127 if peak else 1.0)
            scale, = struct.unpack("<f", packed)
            scales.extend(packed)
            quantized.extend(round(values[bits] / scale) & 255 for bits in row)
        out.write(quantized)
    end = out.tell()
    out.seek(scale_start)
    out.write(scales)
    out.seek(end)


def convert(stream, out, allow_scale_out=False, *, version=2, bf16_tail_layers=0):
    if version not in (2, 3) or bf16_tail_layers not in (0, 1, 2):
        raise ValueError("unsupported format or BF16 tail length")
    if version == 2 and bf16_tail_layers:
        raise ValueError("BF16 tail requires V3")
    if version == 3 and allow_scale_out:
        raise ValueError("--allow-scale-out applies only to V2")
    header, base, _ = read_checkpoint_directory(stream)
    embed = header["model.embed_tokens.weight"]
    head = header["lm_head.weight"]
    start, end = embed["data_offsets"]
    tied = all(a == b for a, b in zip(blocks(stream, base + start, end - start),
               blocks(stream, base + head["data_offsets"][0], end - start)))
    vocab, hidden = embed["shape"]
    first = "model.layers.0."
    dim, = header[first + "self_attn.q_norm.weight"]["shape"]
    q_heads = header[first + "self_attn.q_proj.weight"]["shape"][0] // dim
    kv_heads = header[first + "self_attn.k_proj.weight"]["shape"][0] // dim
    intermediate = header[first + "mlp.gate_proj.weight"]["shape"][0]
    layers = sum(name.endswith(".input_layernorm.weight") for name in header)
    if bf16_tail_layers > layers:
        raise ValueError("BF16 tail exceeds layer count")
    layout = list(tensor_layout(layers, tied))
    cursor = 56 + 32 * len(layout)
    out.seek(cursor)
    directory = bytearray()
    tables = {}
    values = [bf16(bits) for bits in range(65536)] if version == 3 else None
    for name, layer, role in layout:
        entry = header[name]
        start, end = entry["data_offsets"]
        shape = entry["shape"]
        rows, cols = shape if len(shape) == 2 else (1, shape[0])
        size = rows * cols
        try:
            if version == 3:
                preserve = len(shape) == 1 or layers - bf16_tail_layers <= layer < layers
                field = PACKED_BF16 if preserve else ROW_I8_F32
                write_v3_tensor(stream, out, base + start, rows, cols, field, values)
                size = 2 * size if preserve else 4 * rows + size
            else:
                field = tensor_shift(stream, base + start, end - start, allow_scale_out=allow_scale_out)
                if field not in tables:
                    tables[field] = quantized_values(field)
                lut = tables[field]
                for block in blocks(stream, base + start, end - start):
                    out.write(bytes(lut[word] for word in words(block)))
        except ValueError as error:
            raise ValueError(f"{name}: {error}") from error
        directory.extend(struct.pack("<HHIIiQQ", layer, role, rows, cols, field, cursor, size))
        cursor += size
    out.seek(0)
    out.write(struct.pack("<8s8IQ2I", f"AURQ3V{version}".encode(), version, vocab, hidden, intermediate, layers,
                          q_heads, dim, len(layout), cursor, kv_heads, tied))
    out.write(directory)
    return len(layout), cursor


def convert_file(source, destination, allow_scale_out=False, *, version=2, bf16_tail_layers=0):
    if os.path.lexists(destination):
        raise FileExistsError(f"destination exists: {destination}")
    with source.open("rb") as stream:
        original = os.fstat(stream.fileno())
        with tempfile.NamedTemporaryFile(dir=destination.parent, delete=False) as temp:
            temp_path = Path(temp.name)
            try:
                stats = convert(stream, temp, allow_scale_out=allow_scale_out, version=version,
                                bf16_tail_layers=bf16_tail_layers)
                current = os.fstat(stream.fileno())
                if (original.st_size, original.st_mtime_ns) != (current.st_size, current.st_mtime_ns):
                    raise ValueError("source changed during conversion")
                temp.flush()
                os.fsync(temp.fileno())
                temp.close()
                os.link(temp_path, destination)
                return stats
            finally:
                temp.close()
                temp_path.unlink()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("destination", type=Path)
    parser.add_argument("--allow-scale-out", action="store_true",
                        help="Allow negative shift for finite weights > 127 (e.g., Qwen3-0.6B layer 27 norm)")
    parser.add_argument("--format", choices=("v2", "v3"), default="v2")
    parser.add_argument("--bf16-tail-layers", choices=(0, 1, 2), type=int, default=0)
    args = parser.parse_args()
    try:
        tensors, size = convert_file(args.source, args.destination, allow_scale_out=args.allow_scale_out,
                                     version=int(args.format[1:]), bf16_tail_layers=args.bf16_tail_layers)
    except (ValueError, OSError, RecursionError) as error:
        parser.exit(1, f"conversion failed: {error}\n")
    print(f"Converted {tensors} tensors into {size} bytes")


if __name__ == "__main__":
    main()
