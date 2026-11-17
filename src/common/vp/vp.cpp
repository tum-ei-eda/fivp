// SPDX-License-Identifier: Apache-2.0
// Copyright 2023 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// \file vp.cpp
/// \date 2023-11-21
////////////////////////////////////////////////////////////////////////////////////////////////////

#include "vp/vp.hpp"

FIVPDefaultConfig::FIVPDefaultConfig(void)
{
    // Bus (CPU bus)
    set("bus.masters", 1);
    set("bus.slaves", 5); // optional ROM adds one slave in VP construction
    set("bus.type", 2);
    // CPU ~ unused for now
    // Ariane SoC (Pulp TB): no custom interrupts | IRQ lines like MIP accordingly
    // -------------------------------------------------------------
    // [ 11 : 10 :  9 :  8 |  7 :  6 :  5 :  4 |  3 :  2 :  1 :  0 ]
    // [MEIP:----:SEIP:UEIP|MTIP:----:STIP:UTIP|MSIP:----:SSIP:USIP]
    // [  External (PLIC)  |   Timer (Clint)   | Int.-proc (Clint) ]
    // -------------------------------------------------------------
    set("vp.freq_ps", 10000); // 100 MHz: full clock period in picoseconds

    set("cpu.name", "cpu");
    set("cpu.boot_addr", uint64_t{ 0x80000080 });
    set("cpu1.name", "cpu_etiss");
    set("cpu2.name", fivp::util::concat("cpu_", PP_TO_STR(FIVP_NAME)));               // "cpu_cv32e40p");
    set("cpu3.name", fivp::util::concat("cpu_", PP_TO_STR(FIVP_NAME), "_reference")); //, "cpu_cv32e40p_reference");
    set("cpu.irqs", 12); // only RISC-V defined interrupt lines, no custom platform feed!
    // CLINT
    set("clint.start", 0x02000000);
    set("clint.size", 0x000C0000);
    set("clint.irqs", 2);
    set("clint.regs", 5);
    // UART
    set("uart.start", 0x10000000);
    set("uart.size", 0x00001000);
    set("uart.irqs", 1);
    set("uart.regs", 12);
    // PLIC
    set("plic.start", 0x0C000000);
    set("plic.size", 0x03FFFFFF);
    set("plic.irqs", 1);
    set("plic.regs", 15);
    // TIMER
    set("timer.start", 0x18000000);
    set("timer.size", 0x00001000);
    set("timer.irqs", 4);
    set("timer.regs", 12);
    set("rom.name", "ROM");
    set("rom.start", uint64_t{ 0x00010000 });
    set("rom.size", size_t{ 0x01FE0000 });
    set("rom.delay_ps", 0);
    set("dram.name", "DRAM");
    set("dram.delay_ps", 0);
    set("rom.enabled", false);
    set("dram.start", uint64_t{ 0x80000000 });
    set("dram.size", size_t{ 0x00100000 }); // 1 MiB for every core
    // External UART device
    set("term.name", "uart_device");
    set("term.mode", "std"); // {file, fifo, std}
    set("term.scan_period_ns", 1000);
    set("term.out_fpath", ".uartdevice_out\0");
    set("term.in_fpath", ".uartdevice_in\0");
}
