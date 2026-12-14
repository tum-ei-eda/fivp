# Fault Injection Virtual Prototype (fivp)

> **TL;DR:** FIVP runs RISC-V software on processor RTL in a shared SystemC
> system-on-chip model and injects faults with vrtlmod. Select a supported core,
> prepare fault-injection campaigns, and analyze their HDF5 results. Use it to
> study how hardware faults affect program execution and evaluate software or
> hardware fault-tolerance techniques.

Core adapters connect CV32E40P, CV32E40S, CVA6 or Uquintus to the same memory,
bus and peripheral implementations. Supported cores and build profiles can
accelerate campaigns with checkpointing and fault-effect equivalence checks;
see the [build configuration guide](docs/build-configurations.md).

```mermaid
flowchart LR
    inputs["ELF workloads and runtime configuration"] --> runtime["FIVP runtime"]
    campaigns["Campaign tools"] --> runtime
    subgraph soc["Shared SystemC SoC"]
        core["Selected core adapter<br/>CV32E40P / CV32E40S / CVA6 / Uquintus"]
        mux["CPU and transaction multiplexing"]
        bus["TLM bus"]
        memory["RAM and optional boot ROM"]
        peripherals["UART, timer, CLINT and PLIC"]
        core --> mux --> bus
        bus --> memory
        bus --> peripherals
    end
    runtime --> core
    injection["vrtlmod fault injection"] --> core
    runtime --> results["HDF5 results and traces"]
    results --> analysis["Analysis tools and notebook"]
```

Each build selects one core integration. Its faulty and reference RTL models
use the shared transaction layer; the platform is not duplicated for each RTL
model. Memory maps and delays remain configurable per platform. See the
[architecture guide](docs/architecture.md) for the repository layout, CPU
backends and shared SoC connections.

## Setup

### Dependencies

- GNU Make (recommended entry point), CMake >= 3.24 and a C++17 compiler
- Git and [Bender >= 0.32.1](https://github.com/pulp-platform/bender) (tested with 0.32.1)
- [Verilator 5.054](https://github.com/verilator/verilator/tree/v5.054)
- [vrtlmod at `c78e43c`](https://github.com/tum-ei-eda/vrtlmod/tree/c78e43cee2990105306f9bfeaad14ce709a332d8), built against the same Verilator installation; see the [toolchain setup and migration guide](docs/verilator-v5.md)
- [etiss](https://github.com/tum-ei-eda/etiss), using the Bender pin described below
- Boost >= 1.76, including Boost.Python matching the selected Python development library (Python >= 3.8)
- SystemC 2.3.3 built with C++17 and position-independent code
- HDF5 with its C, C++, high-level and tools static libraries and CMake package

Bender manages runtime and RTL source dependencies; CMake discovers installed libraries and builds the simulator. Shared dependencies use the root manifest, and each core has an independent manifest under `vrtl/<core>/`. Conan is not used. The versions above identify the selected model-generation toolchain; vrtlmod still reports version 0.10.2, so record its source revision too.


### Quick start

After installing the prerequisites, copy the local configuration template and
set your SystemC, Verilator and vrtlmod paths in `config.mk`:

```sh
cp config.mk.example config.mk
# Edit config.mk for your installed dependencies.
make
```

Plain `make` configures and builds CV32E40P with the `rtl` profile, Release
optimization and two build jobs. The executable is
`build/cv32e40p-rtl/fivp-cv32e40p`. Use `make -j4` or `make JOBS=4` to select
four build jobs. An explicit `JOBS` setting (command line, `config.mk` or
environment) takes precedence over `-jN`; without either, the limit is two.
Bare `make -j` also retains the two-job limit. Choose the count to fit available
memory; configuration, RTL generation and final linking can have serial phases.
`config.mk` is ignored by Git; command-line assignments override its settings.
Existing environment values also supply settings that the file leaves unset.

For builds using TCC/GCC JIT, set `ENABLE_JIT_LLVM = OFF` in `config.mk` when
LLVM/Clang development packages are unavailable or incomplete. Make forwards
this setting separately, so unrelated command-line `CMAKE_ARGS` do not discard
it. An unset setting preserves the existing CMake cache or ETISS's upstream
default. Set `ENABLE_JIT_LLVM=ON` to opt in with complete LLVM/Clang development
libraries. TCC/GCC JIT settings remain unchanged. This option affects the ETISS
source fallback; it does not rebuild or alter an installed ETISS package.
For direct CMake use, pass `-DENABLE_JIT_LLVM=OFF` to disable the optional JIT.

```sh
make help
make VP=uquintus MODE=rtl JOBS=2
make test VP=uquintus MODE=rtl
build/uquintus-rtl/fivp-uquintus --help
```

The default directory is `build/<VP>-<MODE>`, keeping core/profile builds
separate. `make` reconfigures before building so changed settings take effect;
CMake performs the incremental build. Use a fresh `BUILD_DIR` when changing the
model-generation toolchain. Select supported combinations from the
[build configuration guide](docs/build-configurations.md).

| Command or setting | Purpose |
| --- | --- |
| `make configure` | Configure without compiling. |
| `make deps` | Fetch shared and selected-core Bender sources ahead of time; configuration also fetches them on demand. |
| `make test` | Build, then run CTest serially with failure output. Requires `BUILD_TESTING=ON`, the default. |
| `make test-python` | Run Python regressions without configuring or building a simulator. Uses `.venv/bin/python` when present, otherwise `python3`; override with `PYTHON`. Install [scripts/requirements.txt](scripts/requirements.txt) first. |
| `make clean` | Invoke the selected build directory's clean target. Retains configuration, dependency sources and campaign results. |
| `BUILD_TYPE=RelWithDebInfo` | Choose Release (default), RelWithDebInfo or Debug. |
| `BUILD_DIR=path` | Override the build directory. For an existing CMake build, also pass its `VP`, `MODE` and `BUILD_TYPE`; Make defaults replace these cached settings. |
| `ENABLE_JIT_LLVM=OFF` | Disable the optional ETISS LLVM JIT when building ETISS from source. When unset, preserve the cache or upstream default. |
| `CMAKE_ARGS='...'` | Supply additional CMake arguments, using shell quoting. |
| `CTEST_ARGS='-R runtime_arguments'` | Select tests or supply additional CTest options. |

For example, a nonstandard package location can be saved in `config.mk`:

```make
SYSTEMC_HOME = /path/to/systemc/install
VERILATOR_ROOT = /path/to/verilator/install
VRTLMOD_ROOT = /path/to/vrtlmod/install
CMAKE_PREFIX_PATH = /path/to/boost/install;/path/to/hdf5/install
```

Path settings do not need surrounding quotes, even when they contain spaces.
`CMAKE_ARGS` is a shell argument list, so quote paths within it when necessary:

```sh
make CMAKE_ARGS='-DPYTHON_LIBRARY="/path with spaces/libpython3.11.so" -DPYTHON_INCLUDE_DIR=/path/to/python/include'
```

`CMAKE_ARGS` is appended after the named settings, so an explicit
`-DENABLE_JIT_LLVM=ON` there also overrides `ENABLE_JIT_LLVM=OFF` in `config.mk`.

The Makefile forwards `SYSTEMC_HOME`, `ETISS_PREFIX`, `VERILATOR_ROOT`,
`VRTLMOD_ROOT`, `CMAKE_PREFIX_PATH`, `BOOST_ROOT` and `hdf5_DIR` when set. Tool
commands can be overridden with `CMAKE`, `CTEST` and `BENDER`. These settings do
not install the external prerequisites.

### Dependencies and direct CMake use

[Bender.yml](Bender.yml) and [Bender.lock](Bender.lock) pin ETISS, ETISS-SC,
SystemC-Components and VPV-Peripherals. Each `vrtl/<core>/Bender.yml` and
`Bender.lock` pins that core's RTL dependencies, including AXI–TLM for CVA6.
Separate graphs preserve the incompatible FPnew versions used by CV32E40P and
Uquintus. CMake imports RTL lists from Bender, using upstream manifests or file
lists with the compatibility adjustments described in the
[dependency guide](docs/dependencies.md#rtl-dependency-scopes).
CMake exports ETISS and ETISS-SC to copies under the build directory, applying
the ETISS-SC integration patch and leaving Bender's checkouts clean. ETISS uses
the unmodified pinned source. No manual patching or root `git submodule update`
is needed. If using an installed ETISS, build it from the pinned source described
in the [dependency guide](docs/dependencies.md#building-an-installed-etiss).
Omitting `ETISS_PREFIX` allows the source fallback; an installed package
can also be discovered through `ETISS_HOME` or CMake's package paths.

Set `VERILATOR_ROOT` to a built Verilator source tree or its installation prefix.
Explicit CMake values for `VERILATOR_ROOT` and `VRTLMOD_ROOT` take precedence over
their environment values. SystemC must use C++17, static libraries and
position-independent code. See the [toolchain guide](docs/verilator-v5.md) for
compatible builds.

<details>
<summary>Building SystemC 2.3.3</summary>

```sh
cmake -S /path/to/systemc-2.3.3 -B build/systemc \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_STANDARD=17 \
  -DCMAKE_INSTALL_PREFIX=/path/to/systemc/install \
  -DCMAKE_POSITION_INDEPENDENT_CODE=ON -DBUILD_SHARED_LIBS=OFF
cmake --build build/systemc --parallel 2
cmake --install build/systemc
```

Set `SYSTEMC_HOME` to the chosen install prefix in `config.mk`.

</details>

The Makefile wraps CMake; direct use remains available:

```sh
cmake -S . -B build/cv32e40p-rtl \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_STANDARD=17 \
  -DVP=cv32e40p -DMODE=rtl -DBUILD_TESTING=ON \
  -DETISS_PREFIX=/path/to/etiss/install \
  -DSYSTEMC_HOME=/path/to/systemc/install
cmake --build build/cv32e40p-rtl --parallel 2
ctest --test-dir build/cv32e40p-rtl --output-on-failure -j1
```

CMake requires `VP` and `MODE`. Use
`-DFIVP_BENDER_EXECUTABLE=/path/to/bender` if Bender is not on `PATH`.
FIVP enables `ETISS_ENABLE_SYNCTIME_EXCEPTIONS=ON` when building ETISS from
source: the pinned ETISS-SC integration requires exception-returning `syncTime`
callbacks. An explicit or cached `OFF` setting is rejected during configuration;
reconfigure with `CMAKE_ARGS='-DETISS_ENABLE_SYNCTIME_EXCEPTIONS=ON'`, retaining
any other options you need. Installed ETISS packages must also be built with
this option enabled and export their matching ABI definitions.
Keep the selected Python development library and Boost.Python versions matched.

## Usage

The five build profiles follow the configurations evaluated in DATE 2025: RTL baseline, checkpoint restore boot (CRB), CRB with checkpoint masking (CMSK), CRB with mixed-level simulation (MLS), and CRB with checkpoint differentials and fault-effect equivalence checks (CDIF+FEEC). CV32E40P can build all five, CV32E40S supports `rtl` and `crb`, CVA6 supports `rtl`, and Uquintus supports all except MLS. MLS native validation currently encounters an ETISS CSR-interface incompatibility during switch-up. See the [build configuration guide](docs/build-configurations.md) for this limitation, the profile table, campaign setup and migration from retired mode names.

Each executable supplies its profile's default `--boot` and `--converge` values. Runtime `--mode RTL` selects the injection level and is distinct from build-time `MODE`; standalone `--mode ISS` is unavailable. Explicit runtime arguments remain available for diagnostics. In particular, `--converge NONE` does not disable compiled cooldown stages; use `--force_rtl` when a diagnostic run must bypass them.

Save reusable runtime options in a response file and pass `--args-file run.args`. Explicit command-line options override file values, so one invocation can change a saved setting:

```sh
build/cv32e40p-rtl/fivp-cv32e40p --args-file run.args --out build/diagnostic-run
```

See the [runtime argument guide](docs/runtime-arguments.md) for a complete file example, quoting, multiple-file precedence and campaign integration.

Command-line and file arguments must use declared FIVP option names or aliases. Unknown options, abbreviated long names, positional arguments and raw backend arguments are rejected. Supply ETISS configuration through `--etiss`, platform configuration through `--vp`, and plugin configuration through `--pf`.

The ISS starts at `cpu.boot_addr` from the VP configuration unless the ETISS configuration explicitly sets `vp.entry_point`. Keep the entry point consistent with the intended reset program; checkpoint switching uses the configured RTL boot address.

All cores use a 100 MHz simulated clock and 1 MiB RAM at `0x80000000`–`0x800fffff`, with boot ROM disabled. The default entry point is `0x80000080`, retaining a `0x80` offset within RAM. The supplied core INIs inherit these [shared platform defaults](docs/architecture.md#shared-systemc-soc); the ETISS INIs let the ISS follow the configured VP boot address. The `vp-riscv-tests.ini` variants select entry `0x80000000` for those programs while retaining the common memory and clock settings.

Build workload ELFs from source and pass them with `--elfs`; prebuilt workloads are not bundled. Link loadable segments inside the configured RAM and match the entry point, then keep generated executables under `build/`. The [CVA6](tests/cva6/README.md) and [Uquintus](tests/uquintus/README.md) runners build matching fixtures. Relink workloads and regenerate references, memory hashes and checkpoints made for the previous layouts.

### Result compatibility

Changing Verilator or vrtlmod requires regenerating models, injection target dictionaries and campaign references. Target IDs, whitelist names, state hashes and serialized RTL checkpoints can change even when architectural behavior is unchanged. Do not restore old model checkpoints into a newly generated model; see the [migration guide](docs/verilator-v5.md).

Memory hashes now cover every byte in the requested inclusive `start:end` interval, including a one-byte interval. They use debug reads at the actual bus addresses, so they remain available when termination ranges disable DMI. The corrected addressing, last-byte handling and byte-wise hash accumulation change the resulting hashes: regenerate reference results and campaign baselines instead of comparing new runs against old stored hashes.

Architectural traces carry `abstr_valid`, and final results carry `final_pc_iss_valid`. A dormant ISS in direct RTL mode is not an observed architectural reference; consumers should honor these validity fields.

The scripts in `scripts/` prepare reference data and campaign databases. Experiment runs use the executable's profile defaults; reference generation explicitly selects checkpoint boot with convergence disabled. CMSK and CDIF+FEEC campaigns require `--enable_dhash` during preparation.

CVA6 uses the modern runtime for direct RTL execution, reference comparison, fault injection and tracing. Its architectural state is 64-bit, including floating-point registers. Select `--boot NONE --converge NONE`; ISS fast-forward, checkpoint construction/restore, mask-based convergence and RTL-to-ISS migration are explicitly rejected by this port. These acceleration modes require additional transport/cache-state or convergence validation.
```
cd fivp
build/{VP}-{MODE}/fivp-{VP} [--help] --vp ini/{VP}/vp.ini --etiss ini/{VP}/etiss.ini --elfs <path/to/elf/file> --pf ini/{VP}/vrtl.ini --mode RTL [--faults ini/{VP}/fi.ini --out <path/to/output/dir>]
```

Uquintus provides direct RTL execution, checkpoint restore, CMSK and CDIF+FEEC for RV32IM/Zicsr,
using the Dadda MAC multiplier and iterative divider. Native SACC is optional;
Zfinx and XIF remain disabled. See the [Uquintus guide](docs/uquintus.md) for the
build options, memory layout, checkpoint scope and native validation. Its
checkpoint profiles use the shared campaign preparation and MPI launchers;
ISS migration remains unavailable.

### Script based usage:

See the [campaign tool guide](scripts/README.md) for supported entry points,
comparison and replay commands, timing plots and the portable analysis notebook.

1. Setup

```
pip install -r scripts/requirements.txt
```

2. Prepare a campaign

```
#help
scripts/prepare_campaign.py --help
#command:
scripts/prepare_campaign.py -scc {eval start clock cycle} -ecc {eval stop clock cycle} -N {experiment population size} --fivp_exe {path/to/fivp/build/executable} --out {out/path/} -cro_scc {checkpoint start cycle} -cro_ecc {checkpoint end cycle} -cro_int {checkpoint interval} --elf {target software ELF} --ini {path to the directory containing FIVP ini files (vrtl.ini, etiss.ini, vp.ini)}
```
This generates a `campaign.hdf5` in the output directory specified by `--out`


3 Run Campaign

```
mpirun --use-hwthread-cpus python scripts/run_campaign.py path/to/campaign.hdf5
```

If a run crashes and leaves HDF5 SWMR flags behind, clear the campaign state and resume only unfinished experiments:

```
scripts/clear_campaign_hdf5_state.sh path/to/campaign.hdf5
mpirun --use-hwthread-cpus python3 scripts/run_campaign.py --resume path/to/campaign.hdf5
```

## Cite us

If you use FIVP in your research, please cite our DATE 2025 paper:

[Johannes Geier, Leonidas Kontopoulos, Daniel Mueller-Gritschneder, and Ulf
Schlichtmann. **Rapid Fault Injection Simulation by Hash-Based Differential Fault
Effect Equivalence Checks.** 2025 Design, Automation & Test in Europe Conference
(DATE), pp. 1–7.](https://doi.org/10.23919/DATE64628.2025.10993266)

<details>
<summary>BibTeX</summary>

```bibtex
@inproceedings{geier2025rapid,
  author = {Geier, Johannes and Kontopoulos, Leonidas and Mueller-Gritschneder, Daniel and Schlichtmann, Ulf},
  title = {Rapid Fault Injection Simulation by Hash-Based Differential Fault Effect Equivalence Checks},
  booktitle = {2025 Design, Automation \& Test in Europe Conference (DATE)},
  publisher = {IEEE},
  year = {2025},
  pages = {1--7},
  doi = {10.23919/DATE64628.2025.10993266}
}
```

</details>

Machine-readable citation metadata is available in [CITATION.cff](CITATION.cff).

## Development

See the [contribution guide](docs/CONTRIBUTING.md) for coding, validation and
commit conventions, and the [test guide](tests/README.md) for shared regressions
and core-specific fixtures.

## Configurable Virtual Prototypes

| CPU      | sourced      | url                                               | comment                     |
|----------|--------------|---------------------------------------------------|-----------------------------|
| CVA6     | OpenHW Group | [GitHub](https://github.com/openhwgroup/cva6)     | prv. "Ariane", rv64gc, MMU  |
| CV32E40P | OpenHW Group | [GitHub](https://github.com/openhwgroup/cv32e40p) | prv. "RI5CY", rv32imac, MPU |
| CV32E40S | OpenHW Group | [GitHub](https://github.com/openhwgroup/cv32e40s) | "secure CV32e40P", rv32imc  |
| Uquintus | Chair of EDA, TUM | [GitHub](https://github.com/JoGei/uquintus) | RV32IM/Zicsr, optional native SACC; [configuration](docs/uquintus.md) |
