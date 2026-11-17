# ETISS instruction and trap regression

This test runs the real RV32IMACFD model through TCCJIT. Eight independent guest
programs check single and double precision addition, compressed floating-point
loads/stores, atomic addition, and the traps for reserved `0x8002`, C.EBREAK, and
EBREAK. Arithmetic and memory results are compared with literal expected values.
Trap tests check both `mcause` and the faulting `mepc`.

Every program completes by writing a dedicated host mailbox. A model that exits
early on an instruction therefore fails the completion check. A callback bound
and subprocess timeout prevent a guest loop from hanging the test.

Clang must support RV32IMAFDC and LLD must be available. Python 3.8 or newer is
required. To test an installed ETISS package:

```sh
cmake -S tests/etiss -B build/etiss-regression -DETISS_PREFIX=/path/to/etiss
cmake --build build/etiss-regression --parallel 2
ctest --test-dir build/etiss-regression --output-on-failure
```

The directory can also be added to a parent CMake project after it defines
`ETISS::etiss`. In that case the executable uses that target and depends on the
`RV32IMACFD` and `TCCJIT` targets when they exist. The regression is opt-in; it
does not require the full RTL build. Logs, ELF fixtures, individual observations,
and aggregate `results.json` are written under the test build's `results/`.

To rerun with an existing harness or select GCCJIT:

```sh
python3 tests/etiss/run.py --binary build/etiss-regression/fivp_etiss_regression \
    --output build/etiss-results --jit GCCJIT
```

These tests validate the pinned model's instruction behavior. They do not prove
that its complete ISA matches every RTL core or validate FIVP checkpoint and
ISS/RTL handover behavior.
