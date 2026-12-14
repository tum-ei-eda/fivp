# FIVP tests

Shared C++ runtime and data-handling regressions live directly in `tests/` and
are registered by [CMakeLists.txt](CMakeLists.txt). Core-specific native fixtures
live in subdirectories, including [cva6/](cva6/README.md) and [uquintus/](uquintus/README.md).

The Make entry-point regression checks job-count precedence, dry runs and actual
parallel execution in a small CMake fixture. It needs Python, GNU Make and CMake;
Ninja is also tested when installed. It does not build simulator dependencies:

```sh
python3 tests/test_make_entry.py
```

Run the build profile resolver regression without configuring dependencies:

```sh
cmake -P tests/test_build_modes.cmake
```

It is also registered as `fivp::common::build_modes` in configured CTest builds.

The resolver test also checks that `FIVP_STORE_MRO=OFF` leaves every supported
core/profile's definitions intact apart from the writer gate, and defaults to on.
A separate unit regression compiles the actual storage-disabled `write_mro`
and `write_diff` bodies with minimal types, then checks repeated nonempty inputs without retained
allocations or file I/O. It requires a C++17 compiler, but no simulator
libraries or generated RTL:

```sh
python3 tests/test_mro_storage.py
```

It is included in `make test-python`. These checks do not replace native
integration validation for a newly built simulator.

The dependency regression needs CMake, Git, a POSIX shell and Make or Ninja;
it creates local Git fixtures and a fake Bender command, without downloading
or compiling dependencies:

```sh
cmake -P tests/test_dependencies.cmake
```

It checks shared and per-core dependency resolution, scope isolation, recursive
source validation, isolated exports and patching, reconfiguration, retired source overrides
and failure handling. It is registered as
`fivp::common::dependencies` in CTest. Real Bender checkout and simulator builds
are separate integration checks.

For source-fallback ETISS builds, `fivp::common::etiss_plugins` checks startup
loading of every configured architecture/JIT library and creation of the registered
architectures and JITs. Its build uses the same `etiss-sc` dependency as FIVP;
it does not request plugin targets directly. No RTL simulation is needed:

```sh
cmake --build build --target etiss_plugins --parallel 2
ctest --test-dir build -R '::etiss_plugins$' --output-on-failure
```

The opt-in [ETISS instruction and trap regression](etiss/README.md) checks the
unmodified RV32 model's floating-point and atomic instructions, illegal
instruction handling, and breakpoint traps. It uses the real ETISS JIT and
requires Clang/LLD with RISC-V support. It can run independently of an RTL build.

The RTL source importer regression uses real Bender (>= 0.32.1), CMake and Git
with small local source manifests; it does not download or compile a core:

```sh
cmake -P tests/test_rtl_sources.cmake
```

It checks source ordering, target selection, filters, macro handling, failure
diagnostics and isolated manifest patching. CTest registers it as
`fivp::common::rtl_sources`.

After configuring dependencies as described in the [project README](../README.md),
run from the repository root:

```sh
make test VP=cv32e40p MODE=rtl
make test-python
```

The Makefile uses `build/<VP>-<MODE>` by default. Set `BUILD_DIR` to reuse a
configured directory, also passing its `VP`, `MODE` and `BUILD_TYPE` so the
Make defaults do not replace them. Use `PYTHON` to select the campaign-tools environment. The
direct CMake/CTest examples below use `build` as a placeholder for that directory. After upgrading from
the former `test/` layout, rerun CMake before building or running CTest.
The shared suite currently contains 41 cases, plus the plugin startup check
when ETISS is built from source. Its TCP test binds localhost port
26262 and uses `/tmp/dhash_asio.h5`; run it serially across build directories.

The `runtime_arguments` and `runtime_arguments_ndebug` regressions exercise
FIVP's command-line and response-file parser with assertions enabled and disabled.
They cover quoting and escapes, layered files, command-line precedence,
duplicate options, boolean overrides, and rejection of unknown options,
abbreviated long names, positional arguments and raw backend arguments.
They use temporary argument files and do not run a generated RTL model:

```sh
cmake --build build --target runtime_arguments runtime_arguments_ndebug --parallel 2
ctest --test-dir build -R '::runtime_arguments(_ndebug)?$' --output-on-failure
```

They are registered as `fivp::common::runtime_arguments` and
`fivp::common::runtime_arguments_ndebug`. See the
[runtime argument guide](../docs/runtime-arguments.md) for the supported syntax.

The `fivp::common::frontend_arguments` regression runs the built simulator with
valid help requests and invalid CLI/file inputs. It checks normal exit status,
diagnostics and absence of configuration/output side effects before backend
initialization. Run it after building the selected simulator:

```sh
ctest --test-dir build -R '::frontend_arguments$' --output-on-failure
```

The `direct_rtl` regression checks the shared startup lifecycle's event and flag
ordering, injection failures, cancelled waits and backend completion cleanup.
It uses controlled runtime/injector observations in SystemC and does not require
a generated RTL model.

The three `runtime_monitor_<core>` regressions compile the production shared
runtime monitor and each core adapter, independent of the configured `VP`.
They drive `SignalCapture` directly and require no generated RTL model. They
check configuration and legacy breakpoints, exit priority, cycle limits, state
reset and retention, logging, CV32 decode observations, CV32E40S alerts, and
CVA6 commit validity, slot ordering and 64-bit PCs. The standalone targets use
the configured SystemC, ETISS headers and Boost libraries:

```sh
cmake --build build --target runtime_monitor_cv32e40p runtime_monitor_cv32e40s runtime_monitor_cva6 --parallel 2
ctest --test-dir build -R runtime_monitor --output-on-failure
```

The two `rtltrace_<core>` regressions check CV32E40P and CV32E40S CSV bytes,
HDF5 field names, types, offsets and payloads, signal masks, reset and security
flags, inclusive/reversed/overlapping cycle ranges, and tracing with no ranges.
A bounded SystemC run checks initial sampling, event sensitivity and HDF5
virtual dispatch. The tests use real trace adapters, signal capture, proxy-fabric
timestamps and HDF5 writes, with a parked runtime state. They require the configured
HDF5 libraries and generated target-dictionary header, but no generated RTL model:

```sh
cmake --build build --target rtltrace_cv32e40p rtltrace_cv32e40s --parallel 2
ctest --test-dir build -R rtltrace --output-on-failure
```

The `isscpu_cv32e40p` and `isscpu_cv32e40s` cases exercise the shared ISS adapter
through real ETISS callbacks and controlled TLM targets, including reset gating,
failed reads/writes, debug DMI policies and dormant direct-RTL startup. They need
the configured ETISS-SC library and its installed `RV32IMACFD` architecture plugin.
The three `register_map_<core>` cases check each core's actual register maps with
controlled capture/DPI endpoints, including names, widths and module isolation.
The `payload` case checks request matching and response replay. These six cases
require no generated RTL model:

```sh
cmake --build build --target isscpu register_map_cv32e40p register_map_cv32e40s register_map_cva6 payload --parallel 2
ctest --test-dir build -R 'isscpu_|register_map_|::payload$' --output-on-failure
```

The `checkpoint_restore` and `checkpoint_interface` regressions exercise boot
ordering, path selection, UID-zero startup, failure propagation, exact interface
bytes and the two delta cycles before restoring grant signals. They use real
SystemC scheduling and controlled backend callbacks, without a generated RTL
model. The [checkpoint notes](../docs/checkpoint-orchestration.md) describe the
retained timing and bounded native recovery checks for both P and S. The S checks
validate restoration of checkpoints 1–24 in those fixtures; they do not establish
broader checkpoint coverage or differential support.

```sh
cmake --build build --target checkpoint_restore checkpoint_interface --parallel 2
ctest --test-dir build -R '::checkpoint_(restore|interface)$' --output-on-failure
```

The Python reporting regression runs separately and requires Python 3.9 or newer,
`h5py`, NumPy, Click and tqdm. It checks local, worker-linked and consolidated
HDF5 data, path-independent outcome classification and archive discovery.
With Matplotlib installed, it also checks timing histogram output:

```sh
python3 tests/test_tlm_reporting.py
```

The simulator-invocation regression uses a small HDF5-producing executable to
check reference, checkpoint, experiment and replay calls. It checks native result
handling and argument forwarding, including `--args-file` paths with spaces.
Response files are deliberately not opened by the fake executable: file parsing
and precedence belong to FIVP's C++ parser tests. The forwarding test also checks
that reference/checkpoint invocations retain explicit `CHECKPOINT/NONE` arguments.
It requires Python with `h5py` and NumPy:

```sh
python3 tests/test_simulate_hdf5.py
```

Campaign setup, comparison and scheduling have separate Python regressions:

```sh
python3 tests/test_campaign_setup.py
python3 tests/test_campaign_comparison.py
python3 tests/test_run_campaign.py
```

They exercise real HDF5 files with small fixtures: unique sampling and invalid
counts, isolated copies and failed references, metadata round trips, complete
memory/trace comparisons, match chains, resume identity checks, reruns and
consolidation of missing or variable-length observations. Setup and scheduling
tests substitute the generated target module, simulator and MPI communication;
they do not validate native core behavior. Subprocess tests also cover large
diagnostic output, timeout cleanup and launch failures. The runner tests do not
require a working MPI runtime. A fake monotonic clock and MPI requests also
cover the coordinator inactivity watchdog: startup rendezvous and send stalls,
missing job/stop acknowledgements, a stalled worker while peers progress, healthy
job draining, lifecycle diagnostics, CLI validation and disabled compatibility.
These watchdog tests do not launch fault injection or read live campaign data.

Run all Python regressions together with:

```sh
MPLBACKEND=Agg python3 -m unittest discover -s tests -p 'test_*.py'
```

For Uquintus native execution and deterministic bit-flip validation, follow the
[Uquintus fixture instructions](uquintus/README.md).

For CVA6 native execution, follow the [fixture instructions](cva6/README.md).
The runner requires a matching simulator/model API, Clang/LLD with RV64 support
and `h5py`. It prepares inputs by default; `--execute` also runs the simulator
and checks results. Keep generated executables, traces and reports under `build/`.

Select checks according to the changed behavior. Passing shared tests does not
establish native core correctness, and passing a fixture does not establish
fault coverage. Record the configuration, commands and observed outcomes.
