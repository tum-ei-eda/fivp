# Contributing to FIVP

FIVP combines RTL simulation, instruction-set simulation and fault injection to study processor behavior. Contributions should preserve fault-free execution and make the contracts between runtime states, core adapters, memory transactions and campaign results explicit. State the fault model and assumptions when describing coverage or acceleration results.

## Design and coding conventions

Start with the [README](../README.md), the [test guide](../tests/README.md), and the interfaces and implementation for the behavior being changed. Update configuration examples, interface comments and relevant regression cases when changing a runtime mode, core interface or result format. Identify proposals and unsupported configurations explicitly.

The source layout separates shared behavior from core integration:

- [include/common](../include/common/) and [src/common](../src/common/) contain the runtime, fault injection, TLM plugins, checkpoint support and result handling.
- Core-specific directories under [include](../include/) and [src](../src/) provide adapters, refinement maps and execution behavior. [vrtl](../vrtl/) contains RTL wrappers and model-generation configuration.
- [ini](../ini/) holds runtime configurations. [scripts](../scripts/) provides HDF5 campaign preparation, execution, analysis and plotting.
- [tests](../tests/) contains shared regressions and core-specific fixtures. [cmake](../cmake/) and [lib](../lib/) hold dependency discovery and integration. Keep shared-library patches in [lib/patches](../lib/patches/) and core RTL patches with their integration under `vrtl/<core>/`.

Use the configured C++ standard, currently C++17, and follow [.clang-format](../.clang-format). Keep Python and CMake changes consistent with surrounding code. Register new sources and tests in the relevant CMake files. Preserve upstream ownership of imported RTL and dependency sources; record required dependency changes as reproducible patches or updated pins.

Keep register and address widths, TLM response handling, reset ordering, clock synchronization and checkpoint contents explicit. Architectural state comparisons must identify valid observations. Changes to HDF5 fields, event flags or hashes need corresponding producer, reader and compatibility updates; document when reference results must be regenerated.

## Development and validation

Follow the [setup instructions](../README.md#setup) for the pinned dependencies, patches and tool environment. FIVP uses Bender for dependency sources and CMake with a host C++ compiler, Verilator, vrtlmod, ETISS, SystemC, Boost and HDF5. Conan is not used. Follow the [dependency guide](dependencies.md) when changing pins or patches; commit the affected scope's `Bender.yml` and `Bender.lock` together and keep Bender checkouts clean. Keep the SystemC C++ standard, ETISS compile definitions and Python/Boost.Python versions consistent with the linked libraries.

After setting up dependencies, configure and test a CV32E40P RTL build from the repository root:

```sh
# Set dependency paths in config.mk as described in the setup guide.
make test VP=cv32e40p MODE=rtl BUILD_TYPE=RelWithDebInfo JOBS=2
```

Choose parallelism to fit available memory. Use separate build directories for different cores, compile-time modes and RTL extension settings, and rerun CMake after changing source lists or the repository layout. The Makefile reconfigures automatically before each build. The TCP regression uses a fixed localhost port and temporary filename; run it serially across build directories as described in the test guide.

The public build profiles are `rtl`, `crb`, `crb_cmsk`, `crb_mls`, and `crb_cdif_feec`, as defined in the [build configuration guide](build-configurations.md). CV32E40P can build all five; the guide records the current MLS runtime limitation. CV32E40S supports `rtl` and `crb`; CVA6 supports `rtl`; Uquintus supports all except `crb_mls`. Keep profile defaults, core validation, campaign arguments and documentation consistent when changing these contracts. New experimental combinations need an explicit scope and validation before becoming public profiles.

Uquintus uses RV32IM with Zicsr, the Dadda MAC multiplier, iterative division
with unroll factor 8, and XIF disabled. Its optional native SACC extension is
controlled by `FIVP_UQUINTUS_SACC`, default `OFF`, independently of `MODE=rtl`.
The SACC-off and SACC-on builds use the same staged, patched RTL source from
the pinned dependency; keep the Bender checkout clean. Pass the setting with
`CMAKE_ARGS='-DFIVP_UQUINTUS_SACC=OFF'` or
`CMAKE_ARGS='-DFIVP_UQUINTUS_SACC=ON'` and separate `BUILD_DIR` values, as shown
in the [Uquintus guide](uquintus.md#build-and-run). Regenerate model-dependent
targets and reference data for each setting, and validate both settings when
changing their shared integration. The multiplier's internal MAC control has
no architectural instruction encoding.

Build-time `MODE` selects compiled features and default runtime startup/convergence settings. Runtime `--mode RTL` selects the injection level; standalone `--mode ISS` is unavailable. Explicit runtime arguments support diagnostics, but `--converge NONE` does not disable the compiled cooldown stages. Use `--force_rtl` to bypass those stages when validating unaccelerated continuation. Reference generation explicitly selects `--boot CHECKPOINT --converge NONE`; experiment runs inherit profile defaults unless stored campaign `fargs` override them.

For Python campaign tools, use a virtual environment and [scripts/requirements.txt](../scripts/requirements.txt). The focused reporting regression needs Python 3.9 or newer, h5py, NumPy, Click and tqdm and runs separately from CTest:

```sh
python3 tests/test_tlm_reporting.py
python3 tests/test_simulate_hdf5.py
```

The [test guide](../tests/README.md) also covers campaign setup, comparison,
resume and consolidation regressions. Run the complete Python suite with
`make test-python` (or select an interpreter with `PYTHON=/path/to/python`).

Use the Python interpreter from the configured environment. The [CVA6 native fixtures](../tests/cva6/README.md) additionally require a matching generated model API and a Clang/LLD toolchain supporting RV64. The [Uquintus fixtures](../tests/uquintus/README.md) target RV32IM with Zicsr and cover the selected native SACC setting. Both runners prepare inputs by default; use `--execute` to run and check the simulator. Earlier RV32I-only results are historical and do not validate the current Uquintus configuration.

Run checks appropriate to the changed behavior. Use small programs with independent expected architectural state and committed effects. Cover reset, termination, memory accesses and faults where the contract requires them; checkpoint or switching changes also need the relevant accelerated execution path. Verify that an injection actually occurred, and distinguish application outcomes, incomplete injection, timeouts and simulator failures. Shared tests and fault-free fixtures alone do not establish fault coverage.

Record the FIVP and dependency revisions, configuration, commands, seeds where applicable, and observed outcomes. For performance or campaign comparisons, use matched workloads, inputs, targets and stopping conditions. Report simulation throughput separately from simulated execution cycles and include campaign population and classification rules. Keep generated models, executables, traces, HDF5 databases and reports under an ignored `build/` directory; include concise results and reproduction commands in the contribution.

## Documentation

Keep user-facing setup and usage in the [README](../README.md), contribution guidance in `docs/`, and test prerequisites and commands alongside the fixtures in `tests/`. Documentation-only changes need link, path and formatting checks. Validate changed commands where the required tools are available and state any untested prerequisites.

## Issues and merge requests

Use the project's [GitLab repository](https://gitlab.lrz.de/de-tum-ei-eda-esl/fault_injection/fivp) for issues and merge requests. For a bug report, include expected and observed behavior, source and tool revisions, the core, build options, runtime configuration and exact command. Provide a small ELF or source reproducer, relevant diagnostics and the fault target, trigger and seed when applicable. Distinguish an incorrect simulated result from a host crash or a campaign-reporting error.

Keep each commit focused on one logical change. A merge request should explain the motivation, resulting behavior, validation and material limitations. Link related issues and document architecture or interface decisions where they are defined. Preserve upstream notices when importing code; see [LICENSE](../LICENSE) for the repository's license text.

## Commit messages

Use an emoji prefix, a brief lower-case subject ending in a colon, a blank line, then three or four lines summarizing the motivation/cause, change and effect:

```text
<emoji> <brief>:

<details>
```

Start the first detail sentence in lower case as a continuation of the subject's colon. Capitalize subsequent sentences normally. Preserve conventional casing for identifiers and acronyms such as `SystemC`, `TLM`, `ETISS`, `RTL` and `RV64`. Hard line breaks are allowed. The details are optional for sufficiently small and clear commits.

| Prefix | Type |
| --- | --- |
| 🐛 | Bug fix |
| 🔥 | Hotfix |
| 💡 | Feature |
| 📝 | Documentation |
| ⚙️ | CI and build automation |

For example:

```text
🐛 finish pending injections when execution stops:

an unwritten fault target left verification waiting for more clocks.
Stop waiting when the runtime reports completion.
Report incomplete injection without claiming a successful fault.
```
