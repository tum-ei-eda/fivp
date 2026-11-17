# HDF5 campaign tools

These tools prepare, run and inspect FIVP HDF5 campaigns. Install
[requirements.txt](requirements.txt) in a Python virtual environment and use
that environment's interpreter for every command. See the repository
[README](../README.md#script-based-usage) for setup and campaign preparation,
including the supported core and runtime combinations.

Keep campaign databases, checkpoints and reports under an ignored `build/`
directory. Preparation, copying and execution require the configured FIVP
executable and its generated target dictionary module. MPI execution additionally
requires an MPI runtime compatible with `mpi4py`.

## Entry points

Run these commands from the repository root. Each Python entry point supports
`--help`.

| Tool | Purpose |
| --- | --- |
| `prepare_campaign.py` | Create experiment configurations, reference data and checkpoints. |
| `copy_campaign.py` | Copy a campaign's experiments into a new output directory, optionally changing its configuration. |
| `run_campaign.py` | Execute experiments through MPI; optionally resume or consolidate results. |
| `analyze_campaign.py` | Summarize simulation outcomes; add `--plot` for timing histograms. |
| `checkmatch_campaign.py` | Compare matching RTL/dynamic campaigns or replay explicitly selected experiments. |
| `clear_campaign_hdf5_state.sh` | Clear stale HDF5 status flags after a crashed run, before resuming it. |

```sh
python3 scripts/prepare_campaign.py --help
python3 scripts/copy_campaign.py --copy_from build/campaign/campaign.hdf5 --out build/campaign-copy
mpirun --use-hwthread-cpus python3 scripts/run_campaign.py --consolidate build/campaign/campaign.hdf5
python3 scripts/analyze_campaign.py build/campaign/campaign.hdf5
```

Preparation samples unique bit/cycle pairs from an inclusive start/end cycle
range. A negative experiment count selects the complete range; a requested count
larger than the available fault space is rejected. Reference or checkpoint
verification failures return a nonzero exit status. Copying a campaign regenerates
checkpoints under the destination's `cro/` directory and leaves source checkpoints
untouched.

`run_campaign.py --resume` reuses completed worker results whose experiment IDs
and target/bit/cycle paths match the campaign. `--no-resume` reruns the experiments
and replaces their previous result and mask-reference groups. Failed experiment,
checkpoint and replay runs retain the command, stdout, stderr and temporary artifacts in the campaign
output directory; the command preserves shell quoting for paths with spaces.

Use `--inactivity-timeout SECONDS` to bound each worker's MPI coordination
silence independently. The native default is `0` (disabled); the value must be
finite and nonnegative. For example, this permits at most 15 minutes without a
worker's startup acknowledgement, job acknowledgement or next job request:

```sh
mpirun --use-hwthread-cpus python3 scripts/run_campaign.py \
  --inactivity-timeout 900 --consolidate build/campaign/campaign.hdf5
```

Other workers' progress does not reset a stalled worker's timer. A worker sends
its next request after finishing its assigned batch (currently one experiment),
so a long-running simulation without a request can trigger the watchdog even
while consuming CPU. The limit is independent of the simulator's cycle limit
and the campaign's total runtime. Rank zero polls nonblocking startup messages,
job requests, acknowledgements and stop sends/acknowledgements, sleeping at
most 0.1 seconds between idle polls. This bounds coordinator protocol waits; it cannot interrupt
rank zero blocked inside HDF5/filesystem work or a blocked MPI implementation.

Enabled launches atomically replace `CAMPAIGN_DIR/watchdog.json` with a new
`run_id`, `started_utc`, `timeout_seconds` and `status: running`. Normal coordinator
completion records `completed`; another caught coordinator exception records
`interrupted`. A timeout records `failed`, `reason: mpi_inactivity`, the stalled
`rank`, `phase`, `assigned_experiment_ids`, `elapsed_seconds` and `finished_utc`,
then raises through the MPI abort path. The record describes campaign execution,
not an experiment's simulated outcome. The watchdog does not inspect or change
live worker HDF5 data, mark an unfinished experiment complete, or resume it
automatically. Existing completed worker results remain available for recovery.
An externally killed rank zero may leave a `running` record; disabled launches
leave any previous record untouched. Check the run ID and process exit status
when interpreting the file.

After a crashed campaign, inspect which files would be cleared, then clear them
and resume unfinished experiments:

```sh
scripts/clear_campaign_hdf5_state.sh --dry-run build/campaign/campaign.hdf5
scripts/clear_campaign_hdf5_state.sh build/campaign/campaign.hdf5
mpirun --use-hwthread-cpus python3 scripts/run_campaign.py --resume build/campaign/campaign.hdf5
```

## Comparison and replay

`check` reads three campaigns containing the same experiment configurations:
`SET_DIR/rtl/campaign.hdf5`, `SET_DIR/crrtl/campaign.hdf5` and
`SET_DIR/dyn/campaign.hdf5`. It compares their recorded results and exits with a
nonzero status when they do not match.

```sh
python3 scripts/checkmatch_campaign.py check build/comparison
```

`replay` runs the selected zero-based experiment numbers using the executable,
INI files and checkpoint paths stored in the campaign. It writes copied INI
files and results under `CAMPAIGN_DIR/replay/`. Results are stored in
`replay/r.h5` under `EX_NNN/LABEL`; replaying the same experiment and label
replaces that result group. The label defaults to `replay`.

```sh
python3 scripts/checkmatch_campaign.py replay build/campaign 3 7 --label inspection
```

## Shared modules

- `hdf_types.py`: HDF5 schemas, field readers and simulation outcome helpers.
- `simulate.py`: Simulator invocation with native HDF5 output, plus Dhash server
  port selection and process lifecycle management shared by preparation, copying
  and execution.
- `td.py`: Access to the generated fault target dictionary.
- `plot_hist.py`: Histogram helpers, also exported by `analyze_campaign` for notebooks.

The NumPy JSON encoder belongs to `analyze_campaign.py`, its sole consumer.

Simulation results and traces are written directly by FIVP to the requested
HDF5 file and group, including replay results. CSV/raw-trace conversion and the
legacy Python data collectors have been removed. Regenerate old CSV-only
datasets with the current simulator before using these tools.

## External workload reference launchers

`simulate.run_prepared_reference()` accepts a workload-owned response file and
a fresh per-case working directory. It creates `reference.h5/run`, invokes FIVP
with the existing argument parser, retains the command/log, and bounds the
simulator process group with a wall-time limit. Passing `dhash_server` starts and
reaps the shared Dhash service with a private `dhash.h5` database. Independent
calls may run concurrently when every directory is distinct.

This API neither generates faults nor validates workload outputs. The caller
prepares RTL/reference configuration and checks the native HDF5 observations.
CompaSPEc uses it for bounded parallel Embench reference generation. Existing
campaign preparation, MPI execution and replay keep using this module's
`run_reference`, `run_checkpoint`, `run_simulate` and `run_replay` APIs.
`run_reference(..., checkpoints=False)` explicitly supports direct RTL references
without requiring checkpoint-capable adapters; checkpoint generation remains
its default.

## Timing plots and reporting

The default analyzer command summarizes completion reasons without requiring
plotting packages. Completion reasons and application outcomes are classified
separately; a TLM stop alone does not establish a correct application result.

Install the optional reporting dependencies in the same virtual environment:

```sh
python3 -m pip install -r scripts/requirements-reporting.txt
```

`--plot` reads timing data from the campaign and writes `hist.png` to the selected
output directory. It also displays the figure; use `MPLBACKEND=Agg` without a
graphical display. Quote combined arguments: `;` overlays campaign files within
one plot, `|` separates rows, and `@` separates columns.

```sh
mkdir -p build/reports
MPLBACKEND=Agg python3 scripts/analyze_campaign.py \
  build/campaign/campaign.hdf5 --plot --out build/reports
MPLBACKEND=Agg python3 scripts/analyze_campaign.py \
  'build/rtl/campaign.hdf5;build/crrtl/campaign.hdf5' --plot --out build/reports
```

The Python APIs `analyze_campaign` and `analyze_campaign_workers` expose timing
analysis and output classification. `analyze_missing` accepts an explicit mapping
of mode to benchmark to campaign-path list and updates a result cache. These
functions analyze existing HDF5 results; they do not launch simulations.

Output classification compares the first recorded TLM value with the reference.
It does not check every output or infer application-specific oracles from
directory names. The former ML directory-name rules have been removed; regenerate
analysis caches that used them. A matching value alone does not establish
whole-application correctness.

Summary and timing analysis prefer accessible `pDAT` results, falling back to
consolidated `RES` datasets. The historical `analyze_campaign_workers` study API
uses the consolidated snapshot when present. After resuming a campaign, refresh
consolidation with `run_campaign.py --resume --consolidate` before using that API
so its snapshot includes the resumed results.

New consolidated snapshots record per-experiment TLM lengths and presence flags
for optional timing/hash data. The analyzer uses these to distinguish missing
observations from valid zero values. Older snapshots remain readable, but lack
that distinction; reconsolidate their worker results to obtain it. Missing match
metadata remains unclassified. Long match chains are followed without recursion,
and cyclic chains are rejected.

## Analysis notebook

[analyze_campaign.ipynb](analyze_campaign.ipynb) provides a portable starting point
for completion counts, simulation timing statistics and a timing histogram. It
supports local, externally linked worker and consolidated HDF5 results. Install
the reporting dependencies above and Jupyter in the same environment:

```sh
python3 -m pip install notebook
python3 -m notebook scripts/analyze_campaign.ipynb
```

Select that environment's Python kernel. Set `CAMPAIGN` and `OUTPUT_DIR` in the
configuration cell, then run the cells in order. Relative paths are resolved from
the repository root; absolute paths are also accepted. The notebook locates its
helpers from either the repository root or `scripts/`. It reads campaign data
without modifying it and writes `hist.png` to `OUTPUT_DIR` when timings exist.

Keep generated reports under `build/` and clear cell outputs and execution counts
before committing notebook edits. The notebook does not require LaTeX, Tk or
study-specific datasets.

## Archive analysis

The optional `run_json` helper discovers campaigns under
`CAMPAIGN_ROOT/BENCHMARK/**/MODE/campaign.hdf5`. The first directory below the
explicit root names the benchmark; the immediate parent of `campaign.hdf5`
names the mode. Intermediate directories, benchmark names and mode names are
unrestricted. Files without both benchmark and mode directories are skipped.
For example, from the repository root:

```sh
mkdir -p build/reports
PYTHONPATH=scripts python3 - <<'PY'
from analyze_campaign import run_json

run_json(
    out_json_file='build/reports/results.json',
    campaign_root='build/campaigns',
    n_workers=4,
)
PY
```

Pass a different `in_json_file` to extend an existing cache. Use `analyze_missing`
for other directory layouts.

## Validation

Run the focused reporting and HDF5 invocation regressions from the repository
root using the base dependencies. With Matplotlib installed, the reporting
regression also checks histogram output.

```sh
python3 tests/test_tlm_reporting.py
python3 tests/test_simulate_hdf5.py
python3 tests/test_campaign_comparison.py
python3 tests/test_campaign_setup.py
python3 tests/test_run_campaign.py
```

## Retired scripts

The earlier `run.py` and `run_MAcorr.py` runners used a removed simulation API.
Use `prepare_campaign.py` and `run_campaign.py` for campaigns, and the explicit
`checkmatch_campaign.py replay` command for selected experiments.

`get_gpr_experiments.py` contained fixed paths to two historical experiments.
The benchmark and ML wrappers (`prepare_benchmark.sh`, `prepare_fivp_bench.sh`,
`prep_mlbench_campaigns.sh`, `prep_mlbench_fivp.sh`, `run_benchmark_mode.sh`,
`run_benchmark_mode_nostore.sh`, `run_mlbench.sh`, `store_mlbench.sh`) depended on
local SDK variables and dated host storage paths. Use the entry points above
with explicit paths and keep benchmark-specific build and archive automation
with its experiment configuration.
