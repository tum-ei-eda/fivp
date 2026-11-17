# CVA6 runtime smoke fixture

Build with an LLVM toolchain supporting RV64GC:

```sh
clang --target=riscv64 -march=rv64imafdc -mabi=lp64d -nostdlib -fuse-ld=lld \
  -Wl,--no-relax -Wl,-T,tests/cva6/smoke.ld tests/cva6/smoke.S -o smoke.elf
```

Use `vp.ini` and `plugins.ini` from this directory with the modern CVA6 executable,
boot mode `NONE` and convergence mode `NONE`.
The fixtures use the shared 100 MHz, ROM-free SoC layout: one MiB of RAM at
`0x80000000`, with entry point `0x80000080`. Fixture data starts at `0x80001000`.
The expected final state is `a0=1`, `a1=a2=mscratch=0x123456789abcdef7`, and
`smoke_data={0x123456789abcdef7,1}`. `F0` contains the same 64-bit pattern.
A failure branch sets `a0=0xdead`. The instruction at `smoke_done` is a breakpoint.
The fixture exercises the AXI atomic adapter, integer state beyond bit31, FPR
state, a 64-bit CSR, loads/stores, and taken and untaken branches. It also flushes
the data cache before completion so external memory can be checked.

This fixture validates runtime behavior; it does not validate nonzero checkpoint
restoration or ISS/RTL architectural switching.

`branch_break.S` is a focused termination fixture: two taken branches bypass
EBREAK instructions. With instruction-data termination the run must reach
`branch_done` with `a0=2`; an unissued exception entry must not stop it early.
Compile it using the same command and linker script as `smoke.S`.

`fault_csr.S` writes `0x123456789abcdef0` to MSCRATCH, waits 64 ordinary
instructions and then copies it to `a1` and RAM. The validation runner triggers
a single flip of MSCRATCH bit 40 as soon as the committed value appears, expecting
`0x123457789abcdef0` in the faulty CSR/readback and the original value in the
reference. Its final second RAM word and `a0` are 1.

## Native regression runner

Requirements: Python 3 with `h5py`, an LLVM Clang/LLD toolchain supporting RV64GC,
and the completed `fivp-cva6` build with its matching generated model API source.
The runner does not build FIVP or download tools. Run from the FIVP repository:

```sh
python3 tests/cva6/run.py \
  --binary build/fivp-cva6 \
  --model-api build/vrtl/cva6/obj_dir/vrtlmod/Vcva6_vrtlmodapi.cpp \
  --clang clang \
  --output build/tests/cva6
```

This prepares three fixture ELFs and records seven commands without executing the
simulator. Add `--execute` to run them, or `--only smoke branch_break` to select
cases. Supply the actual build directory and compiler path when they differ
from this example. The executable's shared libraries must be available through
its configured runtime paths or the environment used for its normal execution.
The runner returns nonzero when any executed check fails or exceeds the default
90-second wall-clock limit (`--timeout` overrides it).

The seven cases cover ordinary RTL execution, the same fixture in reference mode,
squashed EBREAKs, a fault-free CSR reference, a deterministic MSCRATCH bit 40 flip,
a trigger beyond program termination, and a cycle limit before injection. Checks require correct completion
flags, 64-bit HDF5 register/TLM types, integer/FPR/CSR/privilege state, expected
external RAM writes, nonempty pipeline traces with 64-bit PC/exception fields,
and a dormant ISS marked invalid. The injected run must
report successful injection, show the exact altered CSR/readback and preserve
the reference CSR. The late-trigger and pre-arm timeout cases must fail explicitly with their
respective exit causes, without claiming successful injection or hanging. `results.json` records commands, executable/
fixture/model hashes, outcomes and assertions; per-case `run.log` and `result.h5`
retain the detailed evidence. Generated outputs stay in `--output`.

The CVA6 HDF5 pipeline trace records both commit ports. Its `event_flags` bits
are: 0 reset; 1 valid fetch; 2 accepted decode; 3 accepted issue; 4/5 retired
commit ports 0/1; 6/7 exceptions on ports 0/1. Invalid stages retain their sampled
bus values, so consumers must consult these flags. All PCs and exception causes
are 64-bit; decoded instruction words are at most 32-bit.

The runtime stop configuration accepts both 32-bit EBREAK (`0x00100073`) and
compressed C.EBREAK (`0x9002`), as the RV64GC smoke fixture contains compressed
instructions. The focused branch and CSR fixtures use `.option norvc`.

RV64 bit injection requires the width-correct vrtlmod target dictionary. See
[the upstream fix and independent regression](../../docs/verilator-v5.md#target-word-width)
and `target_bits.cpp` for an independent check before running native FI cases.
