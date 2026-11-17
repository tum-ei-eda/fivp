# Project architecture

FIVP separates the processor integration from a common SystemC virtual platform.
Selecting `VP=cv32e40p`, `cv32e40s`, `cva6` or `uquintus` changes the RTL wrapper,
bus adapter, architectural observation and supported runtime modes. The selected
integration uses the same SoC construction code and peripheral models.

## Repository structure

```mermaid
flowchart TD
    project["FIVP repository"]
    project --> build["Makefile, CMakeLists.txt, cmake/ and lib/<br/>Build, dependency discovery and integration"]
    build --> dependencies["Bender.yml / Bender.lock<br/>Shared runtime and per-core RTL sources"]
    project --> common["include/common/ and src/common/<br/>SoC, runtime, injection, tracing and result handling"]
    project --> adapters["include/&lt;core&gt;/ and src/&lt;core&gt;/<br/>Core adapters and architectural state"]
    adapters --> rtl["vrtl/&lt;core&gt;/<br/>RTL wrapper, source lists and model generation"]
    project --> config["ini/<br/>Platform, ETISS and plugin configurations"]
    project --> tools["scripts/<br/>HDF5 campaign preparation, execution and analysis"]
    project --> tests["tests/<br/>Shared regressions and native core fixtures"]
    project --> docs["docs/<br/>Setup, architecture and development guides"]
```

[Bender](dependencies.md) supplies pinned source dependencies. CMake and
Verilator generate a model from the selected core's source list, and vrtlmod
adds the injection interface and target dictionary. Shared C++ code implements
runtime control and platform behavior; core-specific code handles the RTL
signals, bus protocol, register mapping and pipeline observations.

## Shared SystemC SoC

The common [`FISoC` implementation](../include/common/vp/soc_impl.hpp) creates one
TLM bus with RAM, an optional boot ROM, UART, timer, CLINT and PLIC. The
[`FIVP` platform](../include/common/vp/vp_impl.hpp) supplies clock/reset,
configuration and the external UART device. RAM placement, peripheral address
ranges and memory delays come from the `--vp` INI file; sharing implementations
does not require identical address maps for custom experiments.

The shared defaults in [`FIVPDefaultConfig`](../src/common/vp/vp.cpp) and all
supplied core profiles use:

| Setting | Value |
| --- | --- |
| RAM base | `0x80000000` |
| RAM size | 1 MiB (`0x100000` bytes) |
| Boot ROM | Disabled |
| Default entry point | `0x80000080` |
| Simulated clock | 100 MHz (`vp.freq_ps=10000`, the full period in ps) |
| Additional RAM access delay | 0 ps |

Core `vp.ini` files inherit these values. The `riscv-tests` variants change
only the entry point to `0x80000000`; ETISS follows the configured VP entry
unless an explicit `vp.entry_point` overrides it. UART terminal options remain
independent of the shared memory and clock settings. Custom `--vp` files can
still override the platform values. ELF loadable segments must fit entirely
within the configured RAM or an explicitly enabled ROM.

```mermaid
flowchart TB
    subgraph platform["SystemC virtual platform"]
        clock["Clock and reset"]
        terminal["External UART device"]
        subgraph soc["Shared SoC"]
            subgraph cpu["Selected CPU integration"]
                faulty["Faulty RTL model"]
                reference["Reference RTL model"]
                iss["ETISS CPU<br/>Execution only in supported modes"]
                mux["CPU / transaction multiplexer<br/>RTL bus bridges and reference handling"]
                faulty --> mux
                reference --> mux
                iss --> mux
            end
            trace["Optional TLM trace plugin"]
            bus["Single TLM bus"]
            ram["RAM"]
            rom["Boot ROM<br/>Disabled by default"]
            uart["UART"]
            timer["Timer"]
            clint["CLINT"]
            plic["PLIC"]
            mux -->|"Instruction and data transactions"| trace
            trace --> bus
            bus --> ram
            bus -.-> rom
            bus --> uart
            bus --> timer
            bus --> clint
            bus --> plic
            uart -.->|"IRQ"| plic
            timer -.->|"IRQs"| plic
            clint -.->|"Software and timer IRQs"| mux
            plic -.->|"External IRQ"| mux
        end
        clock -.-> cpu
        terminal <--> uart
    end
```

The trace plugin is bypassed when tracing is disabled. The diagram's CPU
backends are execution and comparison roles within one selected integration,
not separate SoCs or independent masters duplicating peripheral side effects.
The transaction multiplexer controls which requests reach the shared bus and
how reference accesses are handled.

UART and timer interrupt sources feed the PLIC. The PLIC supplies the machine
external interrupt; the CLINT supplies machine software and timer interrupts.
Each core adapter connects the supported interrupt inputs to its RTL model.

ETISS also provides platform infrastructure. Its presence does not imply that
every core supports ISS execution or switching: CVA6 and Uquintus use
RTL execution with a dormant ISS object. Uquintus drives the shared checkpoint
lifecycle from a SystemC thread without starting ETISS execution. Checkpoint, convergence and
mixed-level support depend on the core and [build profile](build-configurations.md).

## Runtime and results

The common runtime coordinates startup, fault injection, completion and result
collection. Plugins observe TLM transactions, architectural state and pipeline
events. HDF5 stores the results consumed by the [campaign tools](../scripts/README.md).
Core-specific state and pipeline mappings remain in the adapters; shared
peripherals and memory transactions use the common platform implementation.

Use the [runtime argument guide](runtime-arguments.md) for `--vp`, `--etiss`,
`--pf` and response files. See the [Uquintus guide](uquintus.md) for that core's
configuration and limitations, and the [test guide](../tests/README.md) for
reproducible validation commands.
