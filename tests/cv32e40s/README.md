# CV32E40S checkpoint regression

`checkpoint.py` builds a small RV32I/Zicsr store/load/branch fixture and checks fresh
checkpoints against an independent uninterrupted `--boot NONE` execution. It
requires a CV32E40S RTL build (`SYS_DIFF=OFF`), Clang/LLD with RV32 support, and
Python with h5py and NumPy. The linked ETISS installation must provide RV32IMACFD
and TCCJIT for the existing checkpoint boot path.
The fixture uses the shared 100 MHz, ROM-free SoC layout: one MiB of RAM at
`0x80000000`, with entry point `0x80000080`.
It initializes `mtvec` to a 128-byte-aligned trap vector in RAM. An unexpected
trap reaches an illegal instruction there; a nested exception raises the core's
security alert instead of trying to fetch from an unmapped low address.

```sh
python3 tests/cv32e40s/checkpoint.py \
  --binary build/cv32e40s/fivp-cv32e40s \
  --output build/checkpoint-s-zero --execute
python3 tests/cv32e40s/checkpoint.py \
  --binary build/cv32e40s/fivp-cv32e40s \
  --output build/checkpoint-s-halfcycle --memory-delay-ps 5000 --execute
```

Output directories must be new. Without `--execute`, the runner prepares the ELF
and configuration only. Every simulator child has a six-second wall limit,
three-second CPU limit, four-MiB per-file limit, and disabled core dumps. Commands,
source/binary/ELF hashes, results and logs stay in the output directory.

The runner requires checkpoints 13–35 and restores each from the same newly built
model. It checks independent expected register values, final architectural
register state, RAM hashes, final cycle and PC against uninterrupted execution.
It compares every remaining instruction and data transaction, including stores,
in order within each port, with identical cycle, address, data and metadata.
The fixture/linker reserve RAM addresses below `0x80000800` for instructions and
addresses at or above `0x80000800` for data. This permits port separation despite TLM records
having no port identifier; only interleaving between the two ports is ignored.
Transactions are neither sorted nor deduplicated. Checkpoint 27 exercises a
store boundary, and checkpoint 28 exercises its loadback.

The window starts after startup because the external SystemC reset generator's
state is not included in a checkpoint. Its fixed reset release at 110 ns
coincides with cycle 11 at 100 MHz. Restoring that transition was observed to
finish one cycle early; this regression does not validate
restoration across startup reset. Every checkpoint in the execution window
retains exact cycle and transaction comparisons.

Two negative controls ensure the checks reject bad snapshots: a legacy 31-byte
S interface record must fail cleanly with the incompatibility diagnostic; a
correctly sized record whose OBI sidebands are zeroed must produce a
security alert and fail application completion. The shared CTest
`fivp::common::checkpoint_interface_s` additionally checks exact sideband
preservation, grant/parity settling, and malformed/truncated/extended records.
P's existing 31-byte format is unaffected.

This is a no-mutation checkpoint continuity test. A dummy fault target supplies
the existing checkpoint runtime's required fault configuration; it does not
establish injection efficacy. The last checkpoint precedes the terminating
store so the dummy trigger can complete before program termination. No old
model snapshots or internal hashes are reused.

The clock period is 10,000 ps; the half-cycle case therefore uses a 5,000 ps
memory delay. A sub-cycle response need not change integer cycle totals. The
runner requires uninterrupted execution to pass before validating any restored
checkpoints. Arbitrary delayed or
in-flight TLM transactions are outside this regression: the bridge's suspended
transaction/delay state is not part of the checkpoint format. The OBI sideband
fix does not change bridge scheduling or checkpoint timing.
