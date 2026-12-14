# Checkpoint orchestration

CV32E40P is the established checkpoint implementation, with substantial prior
checkpoint use. CV32E40S checkpoint and differential execution have not previously
been exercised in that way; its implementation remains experimental. Interface
and native recovery regressions exercise specific fixtures and restore points;
they do not establish equivalent maturity or general checkpoint coverage.

P and S share the checkpoint restore lifecycle and payload codec. S adds its
protected OBI sideband signals in a versioned record; P retains its original
format. Their checkpoint creation loops retain their existing edge timing.
Checkpoint selection, warmup and fault injection are unchanged. CVA6 checkpoint
support is not implemented.

Uquintus uses the shared lifecycle with its own versioned bus-state format,
described [below](#uquintus).

## Creation timing

Both cores enable tracing, require entry at simulation time zero, enter
`rtl_ref_active` and wait for reset deassertion if reset is already asserted.
They subsequently differ:

| Operation | CV32E40P | CV32E40S |
| --- | --- | --- |
| Cycle progression | Increment a counter initialized from runtime time after each falling edge | Read runtime cycle at each rising edge; skip cycle zero and reject repeated cycle IDs |
| RTL snapshot | Reference model at falling edge | Faulty model at rising edge |
| Memory snapshot | Immediately after RTL snapshot | Immediately after RTL snapshot |
| Interface snapshot | Wait for the following rising edge, then capture faulty interface | Capture faulty interface in the same rising-edge callback |
| `pc.bin` record | After checkpoint handling | Before checkpoint handling |
| Extra records | System hashes, optional dynamic hash and Dhash transaction | None |

P's PC trace has an additional distinction: outside the configured checkpoint
range it waits for a rising edge before recording; inside that range, a cycle
without a selected checkpoint is recorded at the falling edge. This means sparse
checkpoint intervals can contain PC timestamps from both edges. P's optional
`EOS_DIFF` path can write a final checkpoint and leave the loop before writing its
PC record. These behaviors remain unchanged; unifying them would be a timing
change requiring separate validation and compatibility consideration.

No extra settling delta is added around model serialization or interface capture.
The edge callback's existing ordering relative to forwarded RTL clocks remains
part of the checkpoint semantics.

## Restore timing and policy

Restore enters `fast_forward_checkpoint`, which holds the RTL clocks while the
simulation advances. For a nonzero checkpoint UID it waits for the stored
`time_ps` as a duration. The existing code assumes invocation at time zero; it
does not subtract elapsed time. Both tracing enables are then written. UID zero
skips restoration and enters `test_active` directly.

For a nonzero UID the order is: resolve directory, deserialize faulty RTL,
deserialize reference RTL when enabled, restore memory, restore optional dynamic
hash, restore faulty interface, restore reference interface when enabled, compare
models, and enter `test_active`. P conditionally excludes reference restoration
and comparison with `DISABLE_DYNAMIC_COOLDOWN_STAGE`; S always performs them.

Each interface restore writes data, validity, request and address signals, waits
exactly two `SC_ZERO_TIME` delta cycles for request-to-grant feedback, then writes
the saved grants. S restores the associated OBI sidebands with the payload and
restores grant parity alongside the saved grants. It returns without a trailing wait, so those grant writes are
still pending. Faulty and reference interfaces are restored sequentially. P's
reference-only checkpoint restore separately waits two leading delta cycles
before calling the same interface operation. These leading waits remain at its
call site. Restore does not add a reset pulse.

## File compatibility and limits

P's `referenceRTL_if.bin` remains exactly 31 bytes, with native-endian 32-bit
values and no struct padding. Its field order is:

| Offset | Field | Bytes |
| ---: | --- | ---: |
| 0 | Instruction read data | 4 |
| 4 | Instruction grant | 1 |
| 5 | Instruction read valid | 1 |
| 6 | Instruction address | 4 |
| 10 | Data read data | 4 |
| 14 | Data grant | 1 |
| 15 | Data read valid | 1 |
| 16 | Data address | 4 |
| 20 | Data write enable | 1 |
| 21 | Data byte enables | 4 |
| 25 | Data write data | 4 |
| 29 | Instruction request | 1 |
| 30 | Data request | 1 |

S's record is 55 bytes: the four-byte `SOB1` marker, the 31-byte payload above,
then ten bytes each for the instruction and data OBI interfaces. Each sideband
record contains `reqpar`, `gntpar`, `rvalidpar` (one byte each), `achk` (two bytes),
and `memtype`, `prot`, `dbg`, `err`, `rchk` (one byte each). Actual values are saved,
including inconsistent parity; restore does not repair a fault by recomputing it.

S validates the marker and exact record length before restoring model or memory.
Missing, truncated, extended, unknown-version and old 31-byte S records are
rejected; regenerate old S checkpoints. P's on-disk format is unchanged.
These are host-dependent formats, not portable cross-endian formats. The model
file remains Verilator's serialization format, and memory is stored as raw bytes.

Other existing error handling remains unchanged. P checks model-file opening;
S does not perform that explicit check. Memory reads and P interface reads do
not validate complete file lengths. P's dynamic-hash restore checks file opening.
P's Dhash/EOS paths remain core-specific. These checks do not establish that every
malformed checkpoint or optional build configuration has been validated.

## Warmup and validation

Warmup is already common: it advances at most the difference between the fault
and checkpoint UIDs, checking for an armed injector, a generic injection error or
simulation termination before each advance. Both cores advance at falling edges.
Counter exhaustion returns `WARMUP_DONE`; subsequent injection verification
handles failure to inject. That behavior is unchanged.

The interface regression uses real SystemC signals to pin all 31 serialized
bytes, zeroed records, grant feedback, the two settling deltas, absence of a final
wait and P's extra leading deltas. Native regression should compare `pc.bin`, RAM
and interface files, first restored transactions, checkpoint/injection cycles and
final architectural state. Consecutive, sparse and bounded-range checkpoints
exercise the different creation phases; UID-zero boot checks the restore bypass.
S's interface regression additionally checks sideband preservation, grant/parity
feedback and rejection of incompatible records. Native restoration must be
compared with uninterrupted execution, including committed writes; agreement
with the old, incomplete checkpoint implementation is insufficient. These checks
do not establish general S checkpoint or differential-execution coverage.

The [S native regression](../tests/cv32e40s/README.md) restores checkpoints 1–24
against uninterrupted execution at zero and half-cycle memory delay, comparing
architectural state, both data regions, final timing and ordered transactions
within each port. Its negative controls reject the old record format and expose
zeroed OBI sidebands. Longer memory delays can already fail in uninterrupted
execution; suspended bridge transaction/delay state is not serialized. The
sideband fix does not establish recovery for arbitrary in-flight TLM operations.

## Uquintus

### End-of-simulation comparison

With `EOS_DIFF` and `SYS_DIFF`, Uquintus additionally saves a dedicated `cro/eos`
image during `FIVPCore::final()`, before architectural and memory epilogues. This
is distinct from the last numeric checkpoint, whose capture precedes finalization.
A faulty terminal run loads this image into the reference replica only and
compares it with the current faulty RTL, RAM and memory bridge state. Clean and
faulty completion cycles may differ. The global clock does not advance, faulty
RAM is not restored, and the ordinary checkpoint restore still requires matching
time and cycle. Bridge latency is compared as remaining delay rather than an
absolute timestamp.

Each direct terminal capture writes one compound HDF5 `eos` record, including
when both difference counts are zero. All fields are unsigned 64-bit integers:
`version`, `kind`, `status`, `phase`, `final_cc`, `reference_cc`, `final_pc`,
`reference_pc`, `reference_id`, `rtl_diff_count`, and `system_diff_count`.
Version and phase are 1. Kind is 1 for a saved clean reference and 2 for a
comparison. Status is 1 for complete evidence, 2 for unsupported peripheral
state, 3 for no marked EOS reference, and 4 for comparison failure. Status 4 also
marks the run as erroneous. Existing checkpoint sets lacking an EOS marker remain
usable, but cannot establish terminal masking. CMSK/Dhash early terminations
inherit another outcome and do not claim to have reached or compared EOS.

The last-written `cro/eos/eos.meta` consists of six little-endian 64-bit words:
magic `0x31534f4555514946`, version, phase, clean completion cycle, clean PC and a
nonzero reference ID. The same ID is recorded in the clean HDF5 capture and each
comparison. Analysis must bind these records to its accepted reference and
checkpoint provenance; the ID is not a content hash. Existing EOS directories
are never overwritten. Marker size, version and phase, checkpoint platform,
reference cycle, reference PC and Verilator model compatibility are checked.

RTL differences cover the instrumented RTL state, including hardware counters;
no timing-counter normalization is applied. System differences cover all RAM
and the serialized bridge state. Peripheral accesses prevent a complete claim
because peripheral serialization is unavailable. Output equality alone is not
evidence of masking: correct output with residual state is latent, and clean
terminal state can then be distinguished by whether completion time changed.

Uquintus supports checkpoint restart (`crb`), masking (`crb_cmsk`) and
checkpoint differential equivalence (`crb_cdif_feec`). Its dormant ISS does not
drive execution: the adapter runs the shared boot, warmup, injection and
convergence lifecycle from a SystemC thread. ISS migration remains unsupported.

Creation records both RTL replicas, all RAM, response replay queues and both
memory bridges on a falling edge after five settling deltas. The bridge state
distinguishes idle, delayed response and response-valid phases. A transaction
has already reached its target before entering either response phase, so
restore preserves its response and remaining delay without repeating the
access. Capturing a still-suspended blocking target call is rejected.

`checkpoint.meta` and `referenceRTL_if.bin` use a versioned little-endian
64-bit-word format. Metadata records RAM base/size, simulation time/cycle,
boot address, RAM access delay and clock period. Restore rejects mismatched
platforms and malformed interface records. The model files use Verilator's
serialization format; generate new checkpoints after changing the model or
its build configuration. RAM remains a raw byte image.

CMSK requires equal RTL state, RAM and normalized bridge state at the same
checkpoint boundary. Dhash hashes the corresponding differences with the
checkpoint cycle and uses the shared server protocol and retained diff
database. Reference generation seeds the database with zero differences.
Convergence never resumes the ISS.

Peripheral state is not serialized. A reference cannot create further
checkpoints after a non-RAM access, and an injected run with such an access
falls back to ordinary RTL completion. This restriction prevents equivalence
reuse from hiding external effects. Use separate checkpoint and Dhash
databases for each workload, model and platform configuration.

The [native regression](../tests/uquintus/README.md#checkpoint-and-equivalence-regression)
compares uninterrupted and restored runs, including final architectural state,
RAM and ordered committed stores. It also exercises masking and reuse of a
prior injected outcome through Dhash. These bounded fixtures do not establish
general peripheral checkpointing or correctness for every fault target.

## Adjacent-checkpoint verification (Uquintus)

`scripts/verify_checkpoints.py` checks a declared set of restart checkpoints
without injecting faults. It runs independent native probes in parallel:

1. Restore and immediately reserialize every selected nonzero checkpoint.
2. Run cold boot to the first selected checkpoint, then each selected checkpoint
   to its successor, comparing at the settled falling-edge phase.
3. Run the final selected checkpoint to normal EOS and compare at the clean
   EOS finalization phase.

Every comparison is byte-for-byte over both Verilator model images, full RAM,
both memory bridges, the pending response replay queues, timing/platform metadata,
and saved system/dynamic hashes when present. SHA-256 binds inputs and retained
captures for reproducibility; it does not replace the state comparison. Both RTL
replicas remain active as in reference generation. There is no injected dummy
fault, cooldown, or Dhash query, and no per-probe scan of the per-cycle PC log.
The intermediate stop flag is `CHECKPOINT_SEGMENT_CAPTURED` (`0x400`), not a
masked, fault-injected or terminal-program outcome. Intermediate probes do not
publish an EOS comparison record.

Example, using an accepted reference and its original platform/configuration:

```sh
python scripts/verify_checkpoints.py \
  --binary build/uquintus-crb_cdif_feec/fivp-uquintus \
  --cro reference/cro --elf program.elf \
  --vp inputs/vp.ini --etiss inputs/etiss-base.ini --pf inputs/plugins.ini \
  --checkpoints 0 10000 20000 30000 \
  --output verification-chain --jobs auto --timeout 13000
```

Supply the actual restart cycles used by the campaign; do not remove a rejected
checkpoint to obtain a pass. A failure, unsupported peripheral access, missing
record, early termination or timeout rejects the entire set. In particular,
a numeric image captured after a termination condition has fired is not
necessarily restartable: runtime-monitor state is not serialized. Such an image
must not be assumed valid simply because its RTL/RAM round trip matches. If it
is included in the declared restart set, the EOS anchor must pass too. The
separate `cro/eos` image is the terminal comparison target, not a restart point.

The native `--checkpoint_segment <cycle>` mode is used internally by the script;
on the supported 64-bit Linux host, the maximum unsigned-long value selects the
EOS anchor. It requires CHECKPOINT boot, NONE convergence, `--force_rtl`, no
reference generation, no fault XML, and no Dhash server. Other core adapters
reject this option. New binaries are required; do not replace the executable
under a running or provenance-bound campaign.

`verification.json` reports completed/total probes and a final all-or-nothing
certificate, including its declared checkpoint domain. Any failed link leaves
`certified_checkpoints` empty. The terminal anchor is scheduled first, but the
remaining checks can execute concurrently. A pass establishes the backward
chain only after all probes pass. This reduces simulated work from overlapping
suffixes to approximately one full execution, plus zero-cycle round trips.
Process startup, restoring/serializing images and exact comparison remain costs.
SystemC time fast-forward still processes clock events with RTL held; the linear
work statement counts executed RTL cycles, not all host scheduler events.
Passed captures are retained (roughly two additional checkpoint sets) so a resume
can recheck their bytes before reuse; input/model/configuration changes require
a new output directory. Failed attempts retain their logs and captures.
Only simulator exit code 1 accompanied by the HDF5 `errno = 11` lock-refusal
diagnostic is retried, at most three times with 0.25, 0.5 and 1 second delays.
Every attempt retains a separate capture, and the final record lists earlier
lock failures. A retry must pass the same marker and full-payload comparisons.
`--jobs auto` uses the available CPU affinity, falling back to logical CPU count;
explicit positive job counts remain available. Ctrl-C cancels native process
groups. The per-probe wall timeout includes setup, all attempts, retry delays
and validation; retries never reset its deadline. No result finishing after the
deadline is accepted. Synchronous filesystem operations may delay reporting a
timeout or cancellation until they return. This wall timeout is separate from
simulated runtime limits.

The proof obligation is conditional: the serialized representation must include
all continuation-relevant state, and execution must be deterministic with fixed
future inputs. Comparing serialized bytes does not prove completeness of that
representation. Unsupported peripheral activity is rejected because peripheral
state is not serialized. This verifies selected fault-free continuations, not
fault delivery, Dhash correctness, every possible workload, or transient external
effects. The same absence of externally visible effects between boundaries must
be assumed, or those effects must be checked through a separate trace oracle.

Native regression:

```sh
python tests/uquintus/checkpoint_chain.py \
  --binary build/uquintus-crb_cdif_feec/fivp-uquintus \
  --clang clang-18 --output build/checkpoint-chain-regression
```

It covers clean continuations and resumability at zero and half-cycle RAM delay,
plus rejection of truncated bridge state, a corrupted EOS memory image and
a restart at the fixture's already-triggered termination boundary.
Run it separately for SACC-off and SACC-on builds. The fixture executes ordinary
RV32IM instructions; SACC-on validates the changed core model, not SACC instruction
coverage. Python unit tests additionally check domain validation and exact
payload mismatch rejection, HDF5 retry handling, the shared timeout budget and
cancellation: `python tests/test_verify_checkpoints.py`.
