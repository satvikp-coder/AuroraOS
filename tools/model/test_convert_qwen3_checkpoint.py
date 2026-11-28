"""Synthetic end-to-end conversion, using the same preflight with tiny shapes."""
import io
import json
from pathlib import Path
import struct
import tempfile
import unittest
from unittest.mock import patch

from convert_qwen3_checkpoint import convert, convert_file

# A single GQA layer, two query heads, one KV head of width two.
SHAPES = {"model.embed_tokens.weight": [3, 2], "model.norm.weight": [2],
          "lm_head.weight": [3, 2]}
for name, shape in [
    ("input_layernorm", [2]), ("self_attn.q_proj", [4, 2]), ("self_attn.k_proj", [2, 2]),
    ("self_attn.v_proj", [2, 2]), ("self_attn.q_norm", [2]), ("self_attn.k_norm", [2]),
    ("self_attn.o_proj", [2, 4]), ("post_attention_layernorm", [2]),
    ("mlp.gate_proj", [3, 2]), ("mlp.up_proj", [3, 2]), ("mlp.down_proj", [2, 3]),
]:
    SHAPES[f"model.layers.0.{name}.weight"] = shape


def fixture(tied=True, first_value=None, shapes=None):
    header, payload, values = {}, bytearray(), {}
    for name, shape in reversed(list((shapes or SHAPES).items())):
        count = shape[0] * (shape[1] if len(shape) == 2 else 1)
        # Halfway cases at shift 0 exercise ties-to-even on both signs.
        vector = ([127, -1.5, 2.5, -2.5, 0.5, -0.5, 3.5, -3.5])[:count]
        if name == "model.norm.weight":
            vector = [0, 0]
        if name == "model.layers.0.self_attn.q_norm.weight":
            vector = [0.125, -0.25]
        if name == "lm_head.weight" and not tied:
            vector[1] = -1.75  # same int8 result as -1.5; raw BF16 still differs
        if first_value is not None and name == "model.embed_tokens.weight":
            vector[0] = first_value
        start = len(payload)
        for value in vector:
            payload.extend(struct.pack("<f", value)[2:])
        header[name] = dict(dtype="BF16", shape=shape, data_offsets=[start, len(payload)])
        values[name] = vector
    raw = json.dumps(header).encode()
    return struct.pack("<Q", len(raw)) + raw + payload, values


class ConvertTest(unittest.TestCase):
    def setUp(self):
        stub = patch("check_qwen3_checkpoint.expected_shapes", return_value=SHAPES)
        stub.start()
        self.addCleanup(stub.stop)

    def test_full_geometry_and_reconstruction(self):
        for tied in (False, True):
            src, values = fixture(tied)
            dest = io.BytesIO()
            with patch("convert_qwen3_checkpoint.CHUNK", 4):
                count, size = convert(io.BytesIO(src), dest)
            data = dest.getvalue()
            self.assertEqual(size, len(data))
            self.assertEqual(struct.unpack_from("<8s8IQ2I", data),
                             (b"AURQ3V2\0", 2, 3, 2, 3, 1, 2, 2, 13 if tied else 14,
                              size, 1, tied))
            cursor = 56 + 32 * count
            expected = list(SHAPES)
            roles = [1, 14, 10, 2, 3, 4, 5, 12, 13, 6, 11, 7, 8, 9]
            if tied:
                del expected[2], roles[2]
            for i, (name, expected_role) in enumerate(zip(expected, roles)):
                layer, role, rows, cols, shift, offset, n = struct.unpack_from("<HHIIIQQ", data, 56 + 32*i)
                self.assertEqual((offset, role, layer), (cursor, expected_role, 0 if name.startswith("model.layers") else 65535))
                self.assertEqual((rows, cols), tuple(SHAPES[name]) if len(SHAPES[name]) == 2 else (1, SHAPES[name][0]))
                self.assertEqual(n, rows * cols)
                integers = struct.unpack_from(f"<{n}b", data, cursor)
                for original, q in zip(values[name], integers):
                    self.assertEqual(q, round(original * 2**shift))
                    self.assertLessEqual(abs(original - q / 2**shift), 0.5 / 2**shift)
                if name.endswith("q_norm.weight"):
                    self.assertEqual(shift, 8)
                cursor += n
            self.assertEqual(cursor, size)

    def test_v3_scale_planes_bf16_norms_and_tail(self):
        shapes = dict(SHAPES)
        for layer in (1, 2):
            for name, shape in SHAPES.items():
                if "layers.0." in name:
                    shapes[name.replace("layers.0.", f"layers.{layer}.")] = shape
        for tail in (0, 1, 2):
            for tied in (False, True):
                src, values = fixture(tied=tied, shapes=shapes)
                out = io.BytesIO()
                with patch("check_qwen3_checkpoint.expected_shapes", return_value=shapes):
                    count, size = convert(io.BytesIO(src), out, version=3, bf16_tail_layers=tail)
                data = out.getvalue()
                self.assertEqual(struct.unpack_from("<8s8IQ2I", data),
                                 (b"AURQ3V3\0", 3, 3, 2, 3, 3, 2, 2, 35 if tied else 36,
                                  len(data), 1, tied))
                names = [n for n in shapes if not (tied and n == "lm_head.weight")]
                cursor = 56 + 32 * count
                for i, name in enumerate(names):
                    layer, role, rows, cols, encoding, offset, length = struct.unpack_from(
                        "<HHIIIQQ", data, 56 + 32*i)
                    self.assertEqual(offset, cursor)
                    cursor += length
                    preserve = len(shapes[name]) == 1 or 3 - tail <= layer < 3
                    self.assertEqual(encoding, 2 if preserve else 1)
                    payload = data[offset:cursor]
                    if preserve:
                        self.assertEqual(payload, b"".join(struct.pack("<f", x)[2:] for x in values[name]))
                    else:
                        self.assertEqual(length, 4*rows + rows*cols)
                        scales = struct.unpack_from(f"<{rows}f", payload)
                        for row, scale in enumerate(scales):
                            raw = values[name][row*cols:(row+1)*cols]
                            expected_scale = max(map(abs, raw)) / 127
                            self.assertEqual(scale, struct.unpack("<f", struct.pack("<f", expected_scale))[0])
                            quant = struct.unpack_from(f"<{cols}b", payload, 4*rows + row*cols)
                            self.assertEqual(quant, tuple(round(x / scale) for x in raw))
                self.assertEqual(cursor, size)

    def test_v3_zero_rows_and_nonfinite_rejection(self):
        src, _ = fixture()
        n, = struct.unpack_from("<Q", src)
        header = json.loads(src[8:8+n])
        for name in ("model.embed_tokens.weight", "model.norm.weight"):
            start = 8 + n + header[name]["data_offsets"][0]
            modified = bytearray(src)
            modified[start:start+2] = struct.pack("<H", 0x7f80)
            with self.assertRaisesRegex(ValueError, "nonfinite"):
                convert(io.BytesIO(modified), io.BytesIO(), version=3)
        start = 8 + n + header["model.embed_tokens.weight"]["data_offsets"][0]
        modified = bytearray(src)
        modified[start:start+4] = bytes(4)
        out = io.BytesIO()
        convert(io.BytesIO(modified), out, version=3)
        data = out.getvalue()
        _, _, rows, _, _, offset, _ = struct.unpack_from("<HHIIIQQ", data, 56)
        self.assertEqual(struct.unpack_from("<f", data, offset)[0], 1)
        self.assertEqual(data[offset+4*rows:offset+4*rows+2], bytes(2))

    def test_preserve_files_and_clean_up_after_failure(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            src, dst = root / "in", root / "out"
            src.write_bytes(fixture()[0])
            convert_file(src, dst)
            before = dst.read_bytes()
            with self.assertRaises(FileExistsError):
                convert_file(src, dst)
            self.assertEqual(before, dst.read_bytes())
            dst.unlink()
            for invalid in (float("nan"), float("inf"), -128):
                src.write_bytes(fixture(first_value=invalid)[0])
                with self.assertRaisesRegex(ValueError, "unrepresentable"):
                    convert_file(src, dst)
                self.assertEqual(list(root.iterdir()), [src])


if __name__ == "__main__":
    unittest.main()
