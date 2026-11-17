# Uquintus RTL integration

Use `make VP=uquintus MODE=rtl` to build `fivp-uquintus`.
The adapter executes a faulty and a reference RTL core through FIVP's memory
system, with vrtlmod injection, architectural snapshots, pipeline traces and
HDF5 results. Runtime instruction/PC breakpoints observe writeback retirement
or synchronous exceptions, so a discarded instruction in fetch/decode cannot
terminate a run.

## Core and memory configuration

The build fetches Uquintus revision
`04d73e3ac663cad86b26e82833087c7c853eed79`. An existing matching checkout can be
selected through `vrtl/uquintus/Bender.local`; see the
[dependency guide](dependencies.md) for scope, lockfile and checkout requirements.
The former `FETCHCONTENT_SOURCE_DIR_UQUINTUS_RTL` override is rejected.
FIVP stages a patched RTL copy and generates the selector header in the build
tree, keeping the pinned Bender checkout clean. Both SACC settings use the same
[native SACC patch](../vrtl/uquintus/patches/native-sacc-third-source.patch),
which combines the CompaSPEc native-SACC and third-source patches against this
pin. The build option controls whether the extension is enabled.

The wrapper uses the following configuration:

- RV32IM with Zicsr and machine/user modes; C, A, F/Zfinx, PMP and XIF disabled.
- `MUA_MUL=UQU_MUL_DADDA_MAC` (selector 13),
  `MUA_DIV=UQU_DIV_ITERATIVE` (selector 0), and
  `MUA_MULDIV_ITERUNROLL=8`.
- Flip-flop register file with the third-source datapath enabled by the Dadda
  MAC multiplier configuration, forwarding enabled, no branch predictor or
  branch target buffer.
- Separate 32-bit instruction and data interfaces; one outstanding transaction
  per interface, byte-enabled stores and read/write error responses.
- Software, timer and external interrupt inputs at architectural indices 3, 7
  and 11. Other platform interrupt lines are unconnected.

The supplied `ini/uquintus/vp.ini` inherits the shared 100 MHz clock, 1 MiB RAM
at `0x80000000`, disabled ROM and entry point `0x80000080`. Match the ELF's
linker layout to that configuration. The fixture puts data at `0x80001000`. ETISS supplies platform infrastructure and a
dormant CPU object; its configured RV32 architecture does not extend the RTL
instruction set. No ISS execution or architectural ISS reference is claimed.
The Dadda MAC implementation supplies native M-extension multiplication;
its internal MAC operation has no assigned architectural instruction encoding.

## Optional native SACC

`FIVP_UQUINTUS_SACC` defaults to `OFF`. Setting it to `ON` enables the native
selective-accumulate instruction with `ISA_XSACC=1` and
`MUA_SACC_THIRD_SOURCE=1`, while retaining the RV32IM configuration and disabled
XIF. This is the native SACC subset of XPred; other XPred operations are not
enabled.

```text
nz.sacc.i rd, rs1, imm_nonzero, imm_zero
rd <- old(rd) + sext(rs1 != 0 ? imm_nonzero : imm_zero) modulo 2^32
```

Both immediates are signed six-bit values from -32 through 31. The encoding is:

| Bits | Value |
| --- | --- |
| 31:26 | `imm_zero[5:0]` |
| 25:20 | `imm_nonzero[5:0]` |
| 19:15 | `rs1` |
| 14:12 | `funct3=0` |
| 11:7 | `rd` |
| 6:0 | custom-1 opcode `0x2b` |

`ez.sacc.i` denotes the alias with its immediate operands swapped; it has no
separate encoding. The condition uses source slot 0, and old `rd` uses source
slot 2 through the existing third GPR read and hazard path. SACC performs an
ordinary ALU addition and requires old `rd` at EX; the multiplier's late-C
handling does not apply. `rd=rs1` uses the same old value for both operands,
and a write to `x0` is discarded. With SACC disabled, the custom instruction
is illegal; other custom-1 `funct3` values remain illegal in either setting.

Use matched workloads and separate generated models, target maps and reference
results for SACC-off and SACC-on comparisons. Sharing the third-source
infrastructure does not establish its physical cost or a performance benefit.

## Build and run

Set up the pinned toolchain and dependencies following the
[project README](../README.md#setup), then use a separate build directory:

```sh
# Set dependency paths in config.mk as described in the setup guide.
make test VP=uquintus MODE=rtl JOBS=2 \
  BUILD_DIR=build/uquintus-rtl \
  CMAKE_ARGS='-DFIVP_UQUINTUS_SACC=OFF'
make test VP=uquintus MODE=rtl JOBS=2 \
  BUILD_DIR=build/uquintus-rtl-sacc \
  CMAKE_ARGS='-DFIVP_UQUINTUS_SACC=ON'
```

These commands build and run CTest separately for each setting. The
[native fixture guide](../tests/uquintus/README.md) describes execution checks
for the selected model. Previous RV32I-only measurements do not validate the
RV32IM or SACC configurations.

For workload execution, create an HDF5 output group (using Python with `h5py`)
and pass the platform, ETISS and plugin INIs through FIVP:

```sh
mkdir -p build/uquintus-run
python3 - <<'PYTHON'
import h5py
with h5py.File("build/uquintus-run/results.h5", "x") as result:
    result.create_group("run")
PYTHON
build/uquintus-rtl/fivp-uquintus \
  --vp ini/uquintus/vp.ini --etiss ini/uquintus/etiss.ini \
  --pf ini/uquintus/vrtl.ini --elfs /path/to/workload.elf \
  --mode RTL --boot NONE --converge NONE --out build/uquintus-run \
  --h5_out_file build/uquintus-run/results.h5 --h5_out_group run
```

Reusable options can go in an [argument file](runtime-arguments.md); direct
command-line values override file values. Use the [native fixture runner](../tests/uquintus/README.md)
to prepare an HDF5 reference and an injection experiment with the matching
generated target dictionary. It records commands and verifies architectural
state, committed memory effects and injection completion.

## Scope

Supported build modes are `rtl`, `crb`, `crb_cmsk` and `crb_cdif_feec`.
Use `crb_cdif_feec` for checkpoint restart, masking and Dhash fault-effect
equivalence checks. `prepare_campaign.py` and the shared FIVP launchers can
create checkpoint references and run these experiments. `crb_mls` and ISS
migration remain unsupported; ETISS does not execute the workload.

Checkpoints capture both RTL replicas, RAM, response replay queues and the
instruction/data bridges at one settled falling edge. Accepted transactions
retain their response and remaining delay, so restoring a pending store does
not issue it again. The [checkpoint guide](checkpoint-orchestration.md#uquintus)
describes the format and validation limits.

CMSK compares RTL state, all RAM and normalized bridge state against a reference
checkpoint. Dhash stores their differences using the shared server protocol;
diff retention remains enabled by default. An equivalence hit refers to an
earlier experiment's outcome, not a newly completed execution. Preserve the
reference, Dhash database and HDF5 experiment results together. Keep databases
separate for each workload, binary, RTL model and platform configuration.

Peripheral state is not serialized: checkpoint creation rejects a reference
after a non-RAM transaction, and an injected run falls back to RTL completion
after such an access. This avoids declaring equivalent executions with
unrecorded I/O effects. Startup reset and annotated RAM response delays are
covered; reset during a suspended blocking target call is not supported.

Register snapshots read real RTL GPRs and implemented CSRs through DPI; they
are observations, not a validated state-restore interface. Pipeline traces
retain the distinction between speculative stage contents and retired/trapping
instructions. After verified injection, the reference RTL core stops while the
faulty core completes. Its final snapshot therefore describes the injection
boundary, not a completed fault-free run; compare final outcomes against a
separately recorded reference run. The dormant ISS fields are marked invalid. Changing the RTL,
wrapper or model-generation toolchain requires regeneration of target maps and
reference results.

Enabling SACC changes the generated RTL model and fault targets. Regenerate
the target dictionary and reference results for that build; do not reuse
results from the former RV32I-only configuration or the other SACC setting.
