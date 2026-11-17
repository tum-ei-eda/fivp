# Verilator 5 toolchain

FIVP uses Verilator 5.054 with vrtlmod commit
`c78e43cee2990105306f9bfeaad14ce709a332d8`. This is the Verilator 5 target
[documented by vrtlmod](https://github.com/tum-ei-eda/vrtlmod/blob/c78e43cee2990105306f9bfeaad14ce709a332d8/README.adoc).
The Verilator tag resolves to `bbb60a403932a9f695cb6ff001ceb73de6ad9234`.
The vrtlmod version string remains 0.10.2; it does not identify this revision.

## Build and select the tools

Build and install Verilator from the `v5.054` tag using its upstream instructions.
Build vrtlmod from the revision above, with its submodules initialized, LLVM/Clang
18, C++17, the selected SystemC installation and that same Verilator installation.
Use CMake 3.19 or newer. Keep the source revisions in the build manifest.

Configure FIVP in a new build directory, passing both installations explicitly:

```sh
cmake -S . -B build/cv32e40p-v5 \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_STANDARD=17 \
  -DVP=cv32e40p -DMODE=rtl \
  -DVERILATOR_ROOT=/path/to/verilator-5.054/install \
  -DVRTLMOD_ROOT=/path/to/vrtlmod-c78e43c/install \
  -DETISS_PREFIX=/path/to/etiss/install \
  -DSYSTEMC_HOME=/path/to/systemc/install
cmake --build build/cv32e40p-v5 --parallel 2
ctest --test-dir build/cv32e40p-v5 --output-on-failure -j1
```

The explicit roots take precedence over environment variables. Verilator's
executable, CMake package and runtime headers must come from the same installation.
The generated model supplies its runtime source list, including the Verilator 5
thread runtime. FIVP passes model C++ sources and headers to vrtlmod, excluding
Verilator build metadata.

## Regenerate campaign artifacts

Regenerate models and target dictionaries before preparing new campaigns. Review
whitelist names against the new generated inventory: optimization can rename or
split a target. Generate fresh reference runs, masks, memory/runtime-state hashes
and checkpoints with the new executable. Existing checkpoint files serialize the
old generated C++ model and are not interchangeable with the new one.

Compare observable architectural state, committed memory effects and termination
against the old toolchain. Match faults by the physical state and bit being
injected, rather than assuming the old target ID is still meaningful. Validate
checkpoint creation and restoration using the same new executable. CV32E40P
remains the established checkpoint implementation. CV32E40S checkpoints remain
[experimental](checkpoint-orchestration.md), and its system-difference mode is
unsupported as described in the main README.

## Target-word width

The selected vrtlmod revision already includes the scalar-width and packed-array
index corrections from upstream commit `2795a94`. FIVP's old
`vrtlmod-targetdictionary-width.patch` is no longer needed and must not be applied
to this version. Earlier affected generators used signed 32-bit shift literals:
a requested RV64 MSCRATCH bit 40 flip could alter bit 8 instead.

Run the independent regression against a freshly generated target dictionary and
the matching Verilator include directory:

```sh
c++ -std=c++17 -O1 -fsanitize=undefined -fno-sanitize-recover=undefined \
  -I"$MODEL_API_DIR" -I"$VERILATOR_INCLUDE_DIR" \
  tests/cva6/target_bits.cpp -o build/target_bits
build/target_bits
```

This checks 992 scalar and array bit positions, readback and high assignment masks.
The [CVA6 native runner](../tests/cva6/README.md) additionally checks an actual
MSCRATCH bit 40 injection, application readback and committed RAM. Keep its model
API and target-dictionary hashes with the results.

## Validation and current limits

The pinned toolchain passes the upstream C++ counter injection and SystemC
injection/differential fixtures. CV32E40S passes five direct-RTL cases covering
ordinary and reference execution and a register-bit injection. Its generated
Python target inventory and differential comparison/restore checks also pass.
The architectural-target resolver preserves legacy names and checks every
expected primary CSR bit when Verilator splits a hardened register.

CV32E40P refreshes its signal-capture scope before reporting. A serialized cached
`%m` string otherwise retains the reference instance's name when its checkpoint
is restored into the faulty instance, mislabelling GPR observations. A two-instance
save/restore regression reproduces that failure and verifies the scope refresh,
including reports inside the register loop. All eleven CV32E40P native and
checkpoint cases pass with this fix, as do its differential and Python-inventory
checks.

CV32E40S checkpoints now preserve the OBI parity, checksum, protection and error
signals together with their payloads. Omitting these signals manufactured a
checksum error and security alert after restoring cycle 16. The fix preserves
checkpoint timing and uses a versioned 55-byte `SOB1` interface record. Regenerate
old S checkpoints: their incomplete 31-byte interface records are rejected before
restoring the model or memory. P's interface format is unchanged. S checkpoint
support remains experimental beyond the validated fixtures; see the
[checkpoint contract](checkpoint-orchestration.md).

CVA6 passes seven native regression cases, including an actual MSCRATCH bit 40
injection and explicit error exits for unreached triggers. Strict comparison with the historical generated model
still differs: that model uses older commit-slot exception reporting and stops
earlier. These cycle and final-PC differences do not measure Verilator 5
performance; regenerate timing and state-hash references from the current model.
The pre-injection timeout case exercises shutdown with pending AXI signal
updates. Finalization now retains RTL modules until stopped-kernel destruction,
while releasing the ISS before ETISS shutdown. An unreached injection reports a
normal simulation-error exit instead of crashing or claiming successful injection.
An 18-point timeout sweep also checks that behavior across different AXI phases.
