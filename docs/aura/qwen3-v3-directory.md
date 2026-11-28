# AURQ3V3 mixed-precision tensor directory

AURQ3V3 uses the same 56-byte header geometry, flags, 32-byte descriptors,
and canonical role order as [V2](qwen3-v2-directory.md). The header magic
is AURQ3V3 followed by NUL and the version is 3. V1 and V2 readers retain
their original shift rules.

In V3, the descriptor field at byte 12 specifies the payload encoding.

| Value | Encoding | Exact payload size |
| --- | --- | --- |
| 1 | A plane of little-endian FP32 row scales, then signed int8 weights in row-major order | 4 × rows + rows × columns |
| 2 | Row-major little-endian BF16 | 2 × rows × columns |

Every gain vector uses BF16. Matrices may use either encoding. The converter
defaults to row-scaled int8 matrices for V3 and can preserve the final one
or two decoder layers in BF16. Tied embeddings still require byte-identical
source embedding and output matrices. Each nonzero int8 row is rounded to
nearest even using its stored positive scale, which represents its largest
magnitude divided by 127. A zero row has scale 1.

The runtime verifies the descriptor type, geometry, and contiguous extents
before inference. It checks scale positivity and finite decoded values
during reads. It buffers weight and scale batches independently and tiles
wide rows across bounded reads. It applies each row's scale before selecting
the top vocabulary ID.

An opt-in conversion and native check use an existing local BF16 checkpoint.
The source license and reproducibility details are in the
[first-token probe documentation](qwen3-real-el0.md).

```sh
python3 tools/model/convert_qwen3_checkpoint.py model.safetensors mixed.aurq3 \
  --format v3 --bf16-tail-layers 1
sh tests/qemu/qwen3-real-el0-tests.sh mixed.aurq3
```

The original converter invocation remains V2. Tests compare the native
winner and logit with the same converted model on the host. Quality versus
the original BF16 weights is measured separately.
