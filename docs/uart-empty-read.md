# UART empty receive reads

FIVP applies `lib/patches/vpvper-uart.patch` to a staged VPV-Peripherals dependency;
the Bender checkout remains unmodified. Reconfigure/rebuild to apply the patch.

A receive-register read with LSR data-ready clear returns the last received byte,
initially zero, without calling the external terminal. This is the chosen empty-read
behavior for this platform; it is not a guarantee for every physical UART.
With data-ready set, the existing backend receive protocol consumes a byte and
updates availability. Transmit and divisor-latch accesses retain their behavior.
Availability notifications are one-byte payloads and are read as such.
A backend failure while claiming data-ready remains an actual model error.

The peripheral does not distinguish instruction fetch from an ordinary read.
A 32-bit fetch into its receive register therefore completes through the same
TLM path, allowing the CPU to process the returned value instead of aborting
SystemC. This does not claim a particular firmware outcome for a corrupted fetch.

Run `ctest --test-dir <build> -R uart_empty_read --output-on-failure` after building
the `uart_empty_read` target. The test exercises startup empty reads with a backend
that rejects reads, input availability and byte consumption, retained-byte reads,
32-bit accesses, transmit behavior, and divisor-latch isolation.

Existing simulator/campaign hashes remain historical. Build separately and replay
failed experiments with new provenance; do not replace a bound campaign binary.
Server experiment 85966 has not yet been replayed against this fix.
