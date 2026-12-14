# Build configurations

FIVP exposes five build profiles corresponding to the configurations evaluated in Johannes Geier et al., [“Rapid Fault Injection Simulation by Hash-Based Differential Fault Effect Equivalence Checks,” DATE 2025](https://doi.org/10.23919/DATE64628.2025.10993266). The names describe complete experiment configurations, including startup and continuation after injection.

These profiles align the current implementation with the paper's methods. They do not reconstruct its exact historical binaries, dependencies or commands. The published experiments used CV32E40P; support for other cores is listed separately below.

## Profiles and core support

Select a profile with `make MODE=NAME` (or `-DMODE=NAME` when configuring CMake directly). Runtime defaults are compiled into the executable; `--help` shows the resulting defaults.

| `MODE` | Paper configuration | Acceleration features | Default `--boot` | Default `--converge` |
| --- | --- | --- | --- | --- |
| `rtl` | RTL baseline | Execute from reset and continue at RTL. | `NONE` | `NONE` |
| `crb` | CRB | Restore a reference checkpoint before injection; continue at RTL. | `CHECKPOINT` | `NONE` |
| `crb_cmsk` | CMSK | CRB plus masking checks against reference checkpoints. | `CHECKPOINT` | `TEST_MASK` |
| `crb_mls` | MLS | CRB plus a live tracking core for masking and conditional RTL-to-ISS switch-up. | `CHECKPOINT` | `TEST_SWITCHUP` |
| `crb_cdif_feec` | CDIF+FEEC | CRB plus checkpoint differentials, hash-based equivalence checks and differential history (retained by default). | `CHECKPOINT` | `TEST_MASK` |

| Core (`VP`) | Supported profiles |
| --- | --- |
| `cv32e40p` | All five build profiles; see the MLS runtime limitation below. |
| `cv32e40s` | `rtl`, `crb`. Checkpoint restore is supported; checkpoint masking and system differentials are unavailable. |
| `cva6` | `rtl`. Checkpoint and ISS migration profiles are unavailable. |
| `uquintus` | `rtl`, `crb`, `crb_cmsk`, `crb_cdif_feec`. RV32IM/Zicsr with the Dadda MAC multiplier, optional native SACC and XIF/Zfinx disabled. MLS/ISS migration is unavailable. See the [checkpoint and equivalence scope](uquintus.md#scope). |

Unsupported core/profile combinations fail during CMake configuration. Runtime `--mode RTL` selects the fault-injection execution level; it is distinct from the build-time `MODE`. MLS starts from an RTL checkpoint and switches to ISS only after injection when the remaining fault state can be represented architecturally. Standalone `--mode ISS` is unavailable.

Validation currently covers compilation of all five CV32E40P profiles and bounded native execution of RTL, CRB, CMSK and CDIF+FEEC. MLS reaches switch-up, but pinned ETISS (`7e232a74`) exposes only the general-purpose registers and instruction pointer through its virtual register interface. Transferring `mstatus` fails at the legacy `CSR768` lookup; the documented ETISS patch does not add CSR access. MLS remains selectable for compatibility work, but successful RTL-to-ISS completion is not yet validated with this toolchain. Add the required CSR interface and rerun native switching checks before using MLS campaign results; omitting CSR transfer would lose architectural state.

CMSK compares with the fault-free reference. CDIF+FEEC additionally records and looks up signatures from faulty experiments, allowing one experiment to reuse another's outcome. Both profiles need a hash server seeded by the reference run; campaign preparation and execution manage this when `--enable_dhash` is selected.

Profiles also fix the associated feature settings. System differentials (`SYS_DIFF`) are enabled for `crb_cmsk` and `crb_cdif_feec`, and disabled for the other profiles. CDIF+FEEC retains differential history by default; dynamic system hashing and serialized-state hashing are disabled. Choose a profile rather than combining independent feature switches.

## Checkpoint-diff retention

`FIVP_STORE_MRO` defaults to `ON`. Configure a fresh build for any supported core with
`-DFIVP_STORE_MRO=OFF` to disable retaining checkpoint-difference payloads in
worker memory and MRO datasets. For example, with dependency paths supplied
through `config.mk`:

```sh
make VP=uquintus MODE=crb_cdif_feec BUILD_DIR=build/uquintus-feec-nomro \
  CMAKE_ARGS='-DFIVP_STORE_MRO=OFF -DFIVP_UQUINTUS_SACC=OFF' JOBS=4
```

This option leaves the profile's checkpoint restoration, reference hash seeds,
Dhash cache updates and equivalence matching enabled. Reference CROs, EOS
comparison and terminal experiment captures remain available. Transient RTL
and system difference vectors are still computed for masking and hashing;
they are released after use instead of being copied into a growing retained
history. Omitting that history removes its allocations and HDF5 writes, but
no simulator speedup is guaranteed. Worker result files and the Dhash cache
still grow with their normal records. Existing `--mro` paths may still be
required by the campaign interface even though no diff payloads are written.

The option applies to every supported target. It is independent of the legacy `NOSTORE_DATABASE_OF_DIFFS` macro, which retains the
last row when flushing and still accumulates earlier rows in memory. That
legacy override remains rejected by the profile resolver. Record the new
storage setting with each campaign and regenerate references for a newly
built simulator. Raw checkpoint-diff forensic history is unavailable when
storage is disabled. Dhash match records and native terminal captures use
separate output paths. The legacy `run_campaign.py --eos_diff` consolidation
reads its last-difference evidence from MRO datasets; with retention off that
evidence is absent, not a clean-state result. Uquintus's native `eos` record
remains available independently. Analyses for other cores must handle missing
MRO evidence explicitly when distinguishing masked and latent outcomes.

The current CMSK/CDIF+FEEC profiles use Dhash and do not read retained raw
MRO payloads for matching. Older raw-MRO lookup paths can still read existing
objects, but storage off prevents creating new ones and may reduce their
opportunities for reuse.

## Configure and run

Follow the [dependency setup](../README.md#setup), then give each core/profile its own build directory. For example:

```sh
# Dependency paths come from config.mk; command-line settings override them.
make VP=cv32e40p MODE=crb_cdif_feec JOBS=2
build/cv32e40p-crb_cdif_feec/fivp-cv32e40p --help
```

Build the workload ELF from source and use matching VP, ETISS and plugin INIs. Choose injection bounds within the workload and a checkpoint interval. The paper used 10,000-cycle intervals and one round of each of `aha-mont64`, `huffbench`, `picojpeg` and `wikisort`.

The following template prepares and runs a CDIF+FEEC campaign. Replace the angle-bracket values with paths and cycle bounds for the workload:

```sh
python3 scripts/prepare_campaign.py \
  --fivp_exe build/cv32e40p-crb_cdif_feec/fivp-cv32e40p \
  --out build/campaigns/crb_cdif_feec \
  --elf <workload.elf> --ini <workload-ini-directory> \
  -scc <first-injection-cycle> -ecc <last-injection-cycle> -N 10000 \
  -cro_scc 0 -cro_ecc <last-reference-cycle> -cro_int 10000 \
  --enable_dhash
mpirun --use-hwthread-cpus python3 scripts/run_campaign.py \
  build/campaigns/crb_cdif_feec/campaign.hdf5
python3 scripts/analyze_campaign.py build/campaigns/crb_cdif_feec/campaign.hdf5
```

Select the corresponding executable and output directory for another profile. Name the campaign's immediate parent directory after its profile, as above, so the analysis tools label it correctly. Include `--enable_dhash` for `crb_cmsk` and `crb_cdif_feec`; omit it for `rtl`, `crb` and `crb_mls`. The checkpoint campaign tools apply to CV32E40P, CV32E40S and Uquintus within their supported profiles. CVA6 uses the [direct-RTL fixtures](../tests/cva6/README.md). Validate the selected Uquintus configuration using its [native fixtures](../tests/uquintus/README.md) before preparing workload references.

Reference generation explicitly uses `--boot CHECKPOINT --converge NONE`, including when preparing a campaign for an RTL baseline executable. Experiment commands inherit the executable's profile defaults, so baseline experiments still start with `--boot NONE`. Existing campaign `fargs`, supplied through `--fivp_add_args`, can explicitly override runtime arguments for diagnostics. Inspect those stored arguments when reusing a campaign with another executable.

The compiled cooldown stages remain active even if a diagnostic invocation selects `--converge NONE`. Use `--force_rtl` to bypass them. Such overrides change the experiment configuration and should be recorded with its results.

For a comparison, use the same fault configurations, workload inputs and termination criteria across profiles; independently sampled campaigns do not provide a paired comparison. Record source and dependency revisions, core, profile, runtime overrides, checkpoint interval and campaign population. Regenerate model-dependent checkpoints, target dictionaries and reference data after changing the toolchain. See the [campaign guide](../scripts/README.md) for copying, replaying and analyzing campaigns, and the [toolchain migration guide](verilator-v5.md) for reference compatibility.

## Migration from earlier mode names

Retired names are rejected during CMake configuration. Use the following replacements in fresh build directories:

| Earlier name | Current profile |
| --- | --- |
| `rtl` | `rtl` |
| `crb` | `crb` |
| `smsk` | `crb_cmsk` |
| `tmsk_tiss` | `crb_mls` |
| `smsk_sdif` | `crb_cdif_feec` |

The historical campaign label `crb_dif_dod_doh` denotes the paper's CDIF+FEEC configuration; select `crb_cdif_feec` for a new build. It was not a CMake mode. Existing result labels can be retained when analyzing historical data.

`tmsk`, `tmsk_smsk`, `tmsk_tiss_smsk_sdif`, `smsk_siss`, `tmsk_tiss_tdif`, `tmsk_tiss_tdif_smsk_siss_sdif`, `shash_cmsk_ciss` and `hash_cmsk_cdif_ciss` have no equivalent among the five evaluated configurations and remain rejected. Serialized-state hashing labels such as `serial_smsk_sdif` also do not identify a supported profile.

Migrating a name does not make old references or campaign arguments compatible with a new executable. Regenerate references with the selected profile and inspect stored runtime overrides before running the campaign.

Existing cache entries for former feature switches are accepted only when they match the selected profile. A conflicting entry fails configuration and names the setting to remove, for example `cmake -U SYS_DIFF -S . -B build/cv32e40p-crb_cdif_feec`. A fresh build directory avoids carrying obsolete overrides into another profile.
