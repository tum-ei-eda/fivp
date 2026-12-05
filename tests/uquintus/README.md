# Uquintus native regressions

These fixtures exercise `MODE=rtl` with RV32IM+Zicsr and optional native SACC.
Both profiles disable XIF, C, F and Zfinx. They use the shared SoC configuration:
no ROM, 1 MiB of RAM at `0x80000000`, and a 100 MHz clock. Code starts at the
common boot address `0x80000080`; result data starts at `0x80001000`.
Ordinary Clang/LLD compiles
`-march=rv32im_zicsr`; custom SACC words need no modified toolchain.

Use Python with `h5py`, Clang/LLD with RISC-V support, and a completed
`fivp-uquintus` build with its matching generated model API:

```sh
python3 tests/uquintus/run.py \
  --binary build/uquintus-rtl/fivp-uquintus \
  --model-api build/uquintus-rtl/vrtl/uquintus/obj_dir/vrtlmod/Vuquintus_vrtlmodapi.cpp \
  --sacc off \
  --clang clang \
  --output build/uquintus-rtl/tests/uquintus --execute
```

The default `--sacc off` matches `-DFIVP_UQUINTUS_SACC=OFF`. To check a build
configured with `-DFIVP_UQUINTUS_SACC=ON`, use its matching executable and API:

```sh
python3 tests/uquintus/run.py \
  --binary build/uquintus-rtl-sacc/fivp-uquintus \
  --model-api build/uquintus-rtl-sacc/vrtl/uquintus/obj_dir/vrtlmod/Vuquintus_vrtlmodapi.cpp \
  --sacc on --output build/uquintus-rtl-sacc/tests/uquintus --execute
```

Each profile compiles six assembly fixtures and runs ten cases. Omit `--execute`
to prepare inputs and commands. `--only rv32m sacc_unsupported` selects cases
and compiles only their fixtures. The runner rejects cases unavailable in the
chosen profile, such as `--sacc off --only sacc_mixed`, before creating output.
Each invocation requires a new output directory.
The runner uses explicit `--mode RTL --boot NONE --converge NONE`. It neither
builds FIVP nor downloads dependencies. The executable needs the same library
search environment as a normal FIVP run.

| Case | Required result |
| --- | --- |
| `smoke` | Integer arithmetic, signed/unsigned branches, word and subword stores/loads; `a0=1`, `a1=a2=0x89abcdf7`. |
| `smoke_reference` | The same fixture with `--reference` and matching architectural results. |
| `branch_break` | Two taken branches skip EBREAKs; both final stores commit and `a0=2`. |
| `csr_reference` | `mscratch=0x12345678` is read back into `a1` and RAM. |
| `csr_bit5` | One bit flip produces `mscratch=a1=0x12345658` and the same RAM value; the reference CSR remains `0x12345678`. |
| `late_trigger` | A fault scheduled beyond program termination returns a clean failure, preserves the EBREAK exit reason, and does not report injection success. |
| `prearm_timeout` | A cycle limit before the fault trigger returns a clean failure with the timeout reason and no injection success. |
| `rv32m` | All eight M operations produce 72 literal expected results, covering signed/unsigned products, high halves, signed boundaries, divide by zero, `INT_MIN / -1`, and signed quotient/remainder behavior. |
| `sacc_unsupported` | In both profiles, every custom-1 `funct3=1..7` word raises illegal instruction with exact `mcause=2`, `mepc` and `mtval`; its destination stays intact. |
| `sacc_disabled` | OFF only: two valid SACC words with zero/nonzero conditions trap with exact cause/PC/word and unchanged destination. |
| `sacc_mixed` | ON only: 54 literal results check all eight M operations immediately producing SACC's old destination, condition or both, and consuming SACC through either M source; loads, adjacent SACC, branches, aliasing, x0, -32/+31 immediates, zero/nonzero conditions and wraparound are also checked. |

Each invocation records its current outcomes and requested profile in
`results.json`. Earlier RV32I-only measurements do not validate these
RV32IM/SACC profiles. Run both complete suites to check enabled SACC execution
and disabled SACC rejection; a restricted smoke run alone cannot distinguish
the extension setting.

SACC is `rd = rd + (rs1 != 0 ? sext(immNZ) : sext(immZ))` modulo 2^32,
encoded with opcode `0x2b`, `funct3=0`, `immNZ[5:0]` in bits 25:20 and
`immZ[5:0]` in bits 31:26. The fixture emits `.word` values; the assembler
does not reinterpret custom instructions. Unsupported forms, including other
`funct3` values, must trap. These tests do not invent an architectural MAC
instruction for the multiplier component.

The CSR fixture waits 64 NOPs between writing MSCRATCH and reading it. Its
trigger observes the persistent 32-bit
`core_i.u_wb.u_csregfile.mscratch_q` value; the runner resolves and validates the
actual target name from the generated model API. This checks the common
vrtlmod fault-injection path, architectural CSR readback, and reference isolation.
In this runtime path the reference stops after injection, so its GPR snapshot
does not include the later readback and completion instructions.

The checks read HDF5 `res`, `march`, `tlm`, and `rtl`. They require the expected
completion/injection flags, complete integer state, 32-bit architectural and TLM
values, machine privilege, `misa=0x40101100` (RV32 I/M/U), the final EBREAK's
`mepc`/`mcause`, and an explicitly
invalid dormant ISS snapshot. Successful write
transactions, including byte enables, must match the fixture's exact store
sequence. Memory dump reads cannot satisfy the store check. Pipeline samples
must contain retired instructions; any valid writeback EBREAK event must belong
to the final breakpoint, never a skipped branch path. The terminating event
itself may fall after the last pipeline sample.

Illegal-instruction handlers store the destination and `mcause`/`mepc`/`mtval`
before returning past each bad word. Checks compare every capture with the
literal instruction and its ELF symbol, require matching valid pipeline trap
events, and still require the final EBREAK completion. Arithmetic expectations
are stored constants, independent of the hardware and its decoder.

The pipeline dataset records IF, ID, EX, MEM, and WB PC/instruction pairs,
trap PC/cause/value, privilege, and a 64-bit cycle counter. In `event_flags`, bit
0 is reset, bits 1–5 indicate valid IF through WB stages, bit 6 is retirement,
bit 7 a WB exception, and bit 8 a valid trap. Consult these flags before using
stage bus values.

For a compact trace of selected instruction addresses, set
`pipelinetrace0.pc_ranges=0x80000080:0x80000084;0x80000100:0x80000100`
in the plugin configuration. Decimal or hexadecimal 32-bit endpoints are
inclusive; reversed pairs are normalized. With only `pc_ranges`, every cycle
is eligible. If `pipelinetrace0.trace_ranges` is also configured, both filters
must match. A row is retained when any **valid** IF, ID, EX, MEM or WB stage PC
matches. Repeated stalled samples and non-retiring valid WB samples are kept;
invalid stage buses cannot create matches. The CSV and HDF5 fields and capture
phase are unchanged. With both settings empty, tracing stays disabled.

The `rtltrace_uquintus` CMake target and `fivp::common::rtltrace_uquintus` CTest
exercise this filtering against the real plugin, including invalid buses,
stalls, retirement, cycle-range intersection and malformed PC ranges.

`results.json` records the requested profile and CMake SACC setting, source,
ELF, model API, and executable hashes, exact commands, limits, and outcomes.
The caller must supply a build matching `--sacc`; the tests exercise that
choice rather than infer it from an executable filename. Each case keeps `command.json`,
`result.json`, `run.log`, and `result.h5`. Default per-process limits are 30 wall
seconds, 20 CPU seconds, and 32 MiB per output file; adjust them with `--timeout`,
`--cpu-seconds`, and `--max-file-mib`. Core dumps are disabled. Any executed
failure or exceeded limit makes the runner return nonzero. Baseline cases keep
their 2,000-cycle bound, new M/SACC cases allow 10,000 cycles, and the prearm
negative control keeps its 10-cycle bound.

These are direct RTL and fault-injection checks. The separate checkpoint
regression below exercises acceleration. ISS/RTL switching and XIF
accelerators remain outside both suites.

## Checkpoint and equivalence regression

Build `MODE=crb_cdif_feec`, then run the bounded checkpoint fixtures:

```sh
python3 tests/uquintus/checkpoint.py \
  --binary build/uquintus-feec/fivp-uquintus \
  --dhash-server build/uquintus-feec/src/common/dhash_server \
  --model-api build/uquintus-feec/vrtl/uquintus/obj_dir/vrtlmod/Vuquintus_vrtlmodapi.cpp \
  --output build/uquintus-feec/tests/checkpoints
```

For a build with native SACC enabled, pass `--sacc on`. This replaces the
128-instruction prefix with `nz.sacc.i` updates and requires the accumulator to
finish at exactly 128, while exercising the same checkpoint and equivalence
checks. The default `--sacc off` uses ordinary instructions.

This command executes small fixtures, not a benchmark fault campaign. Use a
new output directory and Python with `h5py`. Each simulation has wall-time,
CPU-time and output-size limits. The runner starts a private Dhash server for
each fixture and retains logs, checkpoints, differences and HDF5 results.

The fixtures cover persistent and subsequently overwritten CSR faults at zero
and 25 ns RAM delay, including a fault that disappears from RTL state after
corrupting RAM. Uninterrupted and checkpoint-restored executions must
agree on architectural state, full-RAM hashes, final cycle and ordered
committed stores. A masked fault must converge to the reference. Repeating a
persistent fault must hit the earlier validated experiment through Dhash;
changing the flipped bit must not reuse that result. Missing, truncated and
incompatible checkpoint images must fail cleanly. The independent
`uquintus_memory_bridge` CTest also checks restoring pending responses without
repeating an already committed transaction.

A further fixture commits a corrupted value to RAM, then restores the CSR and
temporary registers. Retained checkpoint differences must show RAM corruption
after the RTL state has reconverged, and masking must remain unsuccessful.
Missing replay images or metadata, truncated RAM, trailing interface data and
mismatched platform metadata must all produce a clean restoration error.

These tests cover specific state and timing boundaries. They do not establish
general peripheral serialization, every injection target or whole-workload
fault coverage. See the [checkpoint guide](../../docs/checkpoint-orchestration.md#uquintus)
for the supported state and fallback behavior.

## Terminal state comparison

With a rebuilt `MODE=crb_cdif_feec` executable, run the separate EOS fixtures:

```sh
python3 tests/uquintus/eos.py \
  --binary build/uquintus-feec/fivp-uquintus \
  --model-api build/uquintus-feec/vrtl/uquintus/obj_dir/vrtlmod/Vuquintus_vrtlmodapi.cpp \
  --output build/uquintus-feec/tests/eos
```

The twenty-one runs check an explicit clean reference EOS snapshot, clean
`--force_rtl` comparisons with zero and 25 ns memory delay, fault-free checkpoint
probes from cycle 0 and 96 using the launcher's dummy injection, persistent RTL
corruption, retained RAM corruption, and earlier/later completion at the same
terminal instruction. Each injected
case runs both directly and through checkpoint boot. The checks bind the EOS
record to the reference identity, reference endpoint and actual terminal cycle;
they also compare architectural results and RAM hashes and verify that the
reference files remain unchanged. Missing EOS metadata must report unavailable
evidence; stale reference cycle, PC or phase metadata must fail cleanly.

The `eos` dataset records full instrumented RTL differences, including raw
counters, and system differences covering RAM and supported memory-bridge
state. Consequently a changed runtime may itself leave RTL counter differences.
The fixture retains that evidence and does not assume a timing-only outcome.
This suite uses the ordinary RV32IM+Zicsr instruction set and needs no Dhash
server. It creates a new output directory and retains commands, logs, native
captures, reference snapshots and a `results.json` report. The process limits
are the same as the checkpoint suite.


## ELF loading bounds

The shared loader rejects segments that exceed the configured RAM before
ETISS-SC copies their bytes. After building the native fixtures above, check
valid and empty segments, the former zero-based map, boundary crossings,
oversized BSS, invalid size ordering, unmapped addresses, non-load metadata
copies, and missing or invalid files:

```sh
python3 tests/uquintus/elf_bounds.py \
  --binary build/uquintus-rtl/fivp-uquintus \
  --elf build/uquintus-rtl/tests/uquintus/smoke.elf \
  --output build/uquintus-rtl/tests/elf-bounds --execute
```

The eleven cases require a new output directory, Python with `h5py`, and the
shared default RAM layout. Positive cases must finish on EBREAK; negative
cases must fail with the expected loader diagnostic. Generated ELF variants,
commands and results stay in the output directory. Omit `--execute` to prepare
inputs only.

### Adjacent checkpoint verification

`checkpoint_chain.py --binary <fivp-uquintus> --clang clang-18 --output <new-dir>`
checks the dedicated no-fault segment mode, full serialized state equality,
parallel execution, resume, and rejected checkpoint/EOS payloads at zero and
half-cycle RAM delay. Run with both SACC build settings. See
[the verification contract](../../docs/checkpoint-orchestration.md#adjacent-checkpoint-verification-uquintus).
