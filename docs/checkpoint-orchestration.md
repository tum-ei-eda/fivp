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
