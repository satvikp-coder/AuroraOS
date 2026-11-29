# Real-weight Qwen3 first-token probe in EL0

The opt-in QEMU probe runs the published Qwen3-0.6B configuration through
all 28 layers in an isolated userspace process. It reads quantized tenso
blocks from the verified model volume through SYS_MODEL and uses the tied
embedding matrix for output logits. It reports the greedy next token afte
one input token, 151643.

At position zero, each query head has one eligible key. Its attention
weight is exactly one, so the compact probe can use the corresponding value
head directly. This keeps its activation workspace within the existing
128 KiB userspace heap. Multi-token prefill, KV caching, autoregressive EL0
decode, a tokenizer, and Aura integration still require separate work.

Use the Apache-2.0 [Qwen3-0.6B checkpoint](https://huggingface.co/Qwen/Qwen3-0.6B)
and the existing converter. The upstream single-file checkpoint has SHA-256
f47f71177f32bcd101b7573ec9171e6a57f4f4d31148d38e382306f42996874b.

```sh
python3 tools/model/convert_qwen3_checkpoint.py --allow-scale-out model.safetensors model.aurq3
sh tests/qemu/qwen3-real-el0-tests.sh model.aurq3
```

The probe requires a native C compiler, the AArch64 GNU toolchain, Python 3,
and QEMU. It keeps host output, guest serial output, and disposable disk
images in the printed scratch directory. Allow about 600 MiB of scratch
disk space in addition to the converted model. QEMU uses 256 MiB of guest
RAM and runs with networking disabled.

The test compares the quantized host and guest token IDs exactly and checks
the selected logit with absolute and relative tolerances of 1e-4. It also
checks the authorized process exit and the kernel's page and process
accounting. The independent NumPy reference uses the original BF16 weights
and reports its own greedy token and selected logit.

```sh
python3 tools/model/reference_qwen3_position0.py model.safetensors
```

A local run with QEMU 11.1 and the converted 569 MiB model produced token
2 on both host and guest. The selected logits were 7.5526276 on the host
and 7.5526309 in EL0. The guest reported a 64,664-byte arena, refused the
ordinary application identity, and reclaimed all process and page resources.
QEMU boot, model verification, and inference together took 96 seconds.

The independent BF16 reference returned token 14582 with logit 12.2307625.
Host and EL0 agreement establishes cross-platform consistency for this
quantized model. The first token differs from the original BF16 checkpoint,
so the current conversion needs an accuracy investigation before acceptance.

## Two-position decoding and ASCII prefill

The two-position profile keeps position zero keys and values in four 56 KiB
EL0 allocations. Its arena is 80,856 bytes. With the V3 mixed-precision model,
the QEMU probe generated IDs 14582 and 25 and decoded their published pieces
as Question:. The converted host and source BF16 reference picked the same
IDs for this input. Boot and both model steps took 204 seconds. The guest
recorded 69,600 and 82,949 scheduler ticks for the two steps.

The prompt fixture accepts up to 64 printable ASCII bytes, excluding the
added-token delimiter. This profile requires the prompt to encode to two
IDs. Obtain the expected IDs with the published tokenizer.

```sh
sh tests/qemu/qwen3-real-el0-tests.sh --prompt 'Open Notes' 5002 18068 \
  mixed.aurq3 tokenizer.json
```

The native fixture encoded Open Notes to those IDs, ran both real-weight
prefill positions, and selected token 25 (a colon). It matched the converted
host result with selected-logit difference 3.77e-06. Boot and prefill took
160 seconds, and the native harness passed seven checks.

Unicode pretokenization, added tokens, chat templates, longer native context
and Aura inference integration remain outside this profile.

## Comparing V3 row reductions

Run the two-position profile twice with the same local V3 model and QEMU
configuration. Set MODEL to the path of the converted file.

```sh
sh tests/qemu/qwen3-real-el0-tests.sh --two-position "$MODEL"
sh tests/qemu/qwen3-real-el0-tests.sh --neon --two-position "$MODEL"
```

The second command enables Advanced SIMD in the EL0 client's row-int8 dot
product. Its eight-lane reduction changes the order of FP32 additions. Both
profiles check the generated tokens and selected logits against the scala
host. The NEON profile also exercises vector lengths, tails, and malformed
weights before inference. Compare the reported boot-and-inference seconds
over repeated alternating runs. This timing includes model verification and
measures QEMU performance.
