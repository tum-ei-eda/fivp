// Copyright 2018 ETH Zurich and University of Bologna.
// Copyright and related rights are licensed under the Solderpad Hardware
// License, Version 0.51 (the "License"); you may not use this file except in
// compliance with the License.  You may obtain a copy of the License at
// http://solderpad.org/licenses/SHL-0.51. Unless required by applicable law
// or agreed to in writing, software, hardware and materials distributed under
// this License is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR
// CONDITIONS OF ANY KIND, either express or implied. See the License for the
// specific language governing permissions and limitations under the License.

// Wrapper for a cv32e40s, containing cv32e40s and RVFI
// Contributors: Davide Schiavone <davide@openhwgroup.org>
//               Halfdan Bechmann <halfdan.behcmann@silabs.com>

`include "cv32e40s_wrapper.vh"
`include "cv32e40s_core_log.sv"
`include "cv32e40s_dbg_helper.sv"

parameter cv32e40s_pkg::pma_cfg_t PMA_EXE = '{
    word_addr_low: 0,
    word_addr_high: 34'h00080000,
    main: 1'b1,
    bufferable: 1'b0,
    cacheable: 1'b0,
    integrity: 1'b1
};

module cv32e40s_wrapper
    import cv32e40s_pkg::*;
    #(parameter LIB = 0,
      parameter rv32_e RV32 = RV32I,
      parameter b_ext_e B_EXT = B_NONE,
      parameter m_ext_e M_EXT = M,
      parameter int PMP_GRANULARITY = 0,
      parameter int PMP_NUM_REGIONS = 0,
      parameter pmpncfg_t PMP_PMPNCFG_RV[PMP_NUM_REGIONS - 1 : 0] = '{ default: PMPNCFG_DEFAULT },
      parameter [31 : 0] PMP_PMPADDR_RV[PMP_NUM_REGIONS - 1 : 0] = '{ default: 32'h0 },
      parameter mseccfg_t PMP_MSECCFG_RV = MSECCFG_DEFAULT,
      parameter bit SMCLIC = 0,
      parameter int SMCLIC_ID_WIDTH = 5,
      parameter int DBG_NUM_TRIGGERS = 1,
      parameter int PMA_NUM_REGIONS = 0,
      parameter pma_cfg_t PMA_CFG[PMA_NUM_REGIONS - 1 : 0] = '{ default: PMA_R_DEFAULT }
      //  parameter int          PMA_NUM_REGIONS              = 1,
      //  parameter pma_cfg_t    PMA_CFG[PMA_NUM_REGIONS-1:0] = '{PMA_EXE}
    )
    (
        // Clock and Reset
        input logic clk_i,
        input logic rst_ni,

        input logic scan_cg_en_i,
        // Enable all clock gates for testing

        // Core ID, Cluster ID, debug mode halt address and boot address are considered more or less static
        input logic [31 : 0] boot_addr_i,
        input logic [31 : 0] mtvec_addr_i,
        input logic [31 : 0] dm_halt_addr_i,
        input logic [31 : 0] mhartid_i,
        input logic [3 : 0] mimpid_patch_i,
        input logic [31 : 0] dm_exception_addr_i,

        // Instruction memory interface
        output logic instr_req_o,
        output logic instr_reqpar_o,
        input logic instr_gnt_i,
        input logic instr_gntpar_i,
        input logic instr_rvalid_i,
        input logic instr_rvalidpar_i,
        output logic [31 : 0] instr_addr_o,
        output logic [11 : 0] instr_achk_o,
        output logic [1 : 0] instr_memtype_o,
        output logic [2 : 0] instr_prot_o,
        output logic instr_dbg_o,
        input logic [31 : 0] instr_rdata_i,
        input logic [4 : 0] instr_rchk_i,
        input logic instr_err_i,

        // Data memory interface
        output logic data_req_o,
        output logic data_reqpar_o,
        input logic data_gnt_i,
        input logic data_gntpar_i,
        input logic data_rvalid_i,
        input logic data_rvalidpar_i,
        output logic data_we_o,
        output logic [3 : 0] data_be_o,
        output logic [31 : 0] data_addr_o,
        output logic [11 : 0] data_achk_o,
        output logic [1 : 0] data_memtype_o,
        output logic [2 : 0] data_prot_o,
        output logic data_dbg_o,
        output logic [31 : 0] data_wdata_o,
        input logic [31 : 0] data_rdata_i,
        input logic [4 : 0] data_rchk_i,
        input logic data_err_i,

        // Cycle Count
        output logic [63 : 0] mcycle_o,

        // Interrupt inputs
        input logic [31 : 0] irq_i,
        // CLINT interrupts + CLINT extension interrupts

        // CLIC Interface
        input logic clic_irq_i,
        input logic [SMCLIC_ID_WIDTH - 1 : 0] clic_irq_id_i,
        input logic [7 : 0] clic_irq_level_i,
        input logic [1 : 0] clic_irq_priv_i,
        input logic clic_irq_shv_i,

        // Fencei flush handshake
        output logic fencei_flush_req_o,
        input logic fencei_flush_ack_i,

        // Security Alerts
        output logic alert_minor_o,
        output logic alert_major_o,

        // Debug Interface
        input logic debug_req_i,
        output logic debug_havereset_o,
        output logic debug_running_o,
        output logic debug_halted_o,

        // CPU Control Signals
        input logic fetch_enable_i,
        output logic core_sleep_o);

    // instantiate the core
    cv32e40s_core #(.LIB(LIB),
                    .RV32(RV32),
                    .B_EXT(B_EXT),
                    .M_EXT(M_EXT),
                    .PMP_GRANULARITY(PMP_GRANULARITY),
                    .PMP_NUM_REGIONS(PMP_NUM_REGIONS),
                    .PMP_PMPNCFG_RV(PMP_PMPNCFG_RV),
                    .PMP_PMPADDR_RV(PMP_PMPADDR_RV),
                    .PMP_MSECCFG_RV(PMP_MSECCFG_RV),
                    .SMCLIC(SMCLIC),
                    .SMCLIC_ID_WIDTH(SMCLIC_ID_WIDTH),
                    .DBG_NUM_TRIGGERS(DBG_NUM_TRIGGERS),
                    .PMA_NUM_REGIONS(PMA_NUM_REGIONS),
                    .PMA_CFG(PMA_CFG))
        core_i(.*);
endmodule
