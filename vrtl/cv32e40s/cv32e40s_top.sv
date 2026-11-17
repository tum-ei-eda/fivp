// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file ri5cy_top.sv
/// @date 2021-10-26
/// @brief RI5CY top-level module with traced signals
/// for more convenient verilator interface
////////////////////////////////////////////////////////////////////////////////////////////////////
`ifdef VRTLFI
import "DPI-C" function void vrtlfi_pf_signalreport
    (string uid,
     longint value);
`endif

    module cv32e40s
        import cv32e40s_pkg::*;
        #(parameter INSTR_RDATA_WIDTH = 32,
          parameter ADDR_WIDTH = 32,
          // parameter BOOT_ADDR = 'h80,
          parameter PULP_XPULP = 0,
          parameter PULP_CLUSTER = 0,
          parameter PULP_ZFINX = 0,
          parameter NUM_MHPMCOUNTERS = 1,
          parameter DM_HALTADDRESS = 32'h1A110800)
        (
            // Clock and Reset
            input logic clk_i,
            input logic rst_ni,

            // Instruction Memory Interface
            output logic instr_req_o,
            /*Request ready, must stay high until instr_gnt_i is high for one cycle */
            output logic instr_reqpar_o,
            input logic instr_gnt_i,
            /*The other side accepted the request. instr_addr_o may change in the next cycle */
            input logic instr_gntpar_i,
            input logic instr_rvalid_i,
            /*instr_rdata_is holds valid data when instr_rvalid_i is high. This signal will be high for exactly one
               cycle per request. */
            input logic instr_rvalidpar_i,
            output logic [31 : 0] instr_addr_o,
            /*Address */
            output logic [11 : 0] instr_achk_o,
            output logic [1 : 0] instr_memtype_o,
            output logic [2 : 0] instr_prot_o,
            output logic instr_dbg_o,
            input logic [31 : 0] instr_rdata_i,
            /*Data read from memory */
            input logic [4 : 0] instr_rchk_i,
            input logic instr_err_i,

            // Data Memory Interface
            output logic data_req_o,
            /*Request ready, must stay high until data_gnt_i is high for one cycle */
            output logic data_reqpar_o,
            input logic data_gnt_i,
            /*The other side accepted the request. data_addr_o may change in the next cycle */
            input logic data_gntpar_i,
            input logic data_rvalid_i,
            /*data_rdata_i holds valid data when data_rvalid_i is high. This signal will be high for exactly one cycle
               per request. */
            input logic data_rvalidpar_i,
            output logic data_we_o,
            /*Write Enable, high for writes, low for reads. Sent together with data_req_o */
            output logic [3 : 0] data_be_o,
            /*Byte Enable. Is set for the bytes to write/read, sent together with data_req_o */
            output logic [31 : 0] data_addr_o,
            /*Address */
            output logic [11 : 0] data_achk_o,
            output logic [1 : 0] data_memtype_o,
            output logic [2 : 0] data_prot_o,
            output logic data_dbg_o,
            output logic [31 : 0] data_wdata_o,
            /*Data to be written to memory, sent together with data_req_o */
            input logic [31 : 0] data_rdata_i,
            /*Data read from memory */
            input logic [4 : 0] data_rchk_i,
            input logic data_err_i,

            // Interrupt inputs
            input logic irq_software_i,
            input logic irq_timer_i,
            input logic irq_external_i,
            input logic [15 : 0] irq_fast_i,

            // CPU Control Signals
            input logic [ADDR_WIDTH - 1 : 0] boot_addr_i,
            input logic [ADDR_WIDTH - 1 : 0] hart_id_i,
            input logic fetch_enable_i,
            input logic scan_cg_en_i,
            output logic alert_minor,
            output logic alert_major,

            // Signalreport enabling
            input logic pipeline_logging_en_i,
            input logic switch_and_tandem_en_i);

        logic irq_ack_o;
        logic [4 : 0] irq_id_o;

        logic debug_req_i;
        assign debug_req_i = 1'b0;

        logic core_sleep_o;

        logic fencei_flush_ack;
        logic fencei_flush_req;

        logic [63 : 0] mcycle;

        // instantiate the core
        cv32e40s_wrapper #(
            //        .PULP_XPULP (PULP_XPULP),
            //        .PULP_CLUSTER (PULP_CLUSTER),
            //        .FPU (FPU),
            //        .PULP_ZFINX (PULP_ZFINX),
            //        .NUM_MHPMCOUNTERS(NUM_MHPMCOUNTERS)
            )
            wrapper_i(.clk_i(clk_i),
                      .rst_ni(rst_ni),

                      //.pulp_clock_en_i (1'b1),
                      .scan_cg_en_i(scan_cg_en_i),
                      //(1'b0),

                      .boot_addr_i(boot_addr_i),
                      .mtvec_addr_i(32'h0),
                      .dm_halt_addr_i(DM_HALTADDRESS),
                      .mhartid_i(hart_id_i),
                      .mimpid_patch_i(4'b0),
                      // ?
                      .dm_exception_addr_i(32'h0),

                      .instr_addr_o(instr_addr_o),
                      .instr_achk_o(instr_achk_o),
                      .instr_memtype_o(instr_memtype_o),
                      .instr_prot_o(instr_prot_o),
                      .instr_dbg_o(instr_dbg_o),
                      .instr_req_o(instr_req_o),
                      .instr_reqpar_o(instr_reqpar_o),
                      .instr_rdata_i(instr_rdata_i),
                      .instr_gnt_i(instr_gnt_i),
                      .instr_gntpar_i(instr_gntpar_i),
                      .instr_rvalid_i(instr_rvalid_i),
                      .instr_rvalidpar_i(instr_rvalidpar_i),
                      .instr_rchk_i(instr_rchk_i),
                      .instr_err_i(instr_err_i),

                      .data_req_o(data_req_o),
                      .data_reqpar_o(data_reqpar_o),
                      .data_gnt_i(data_gnt_i),
                      .data_gntpar_i(data_gntpar_i),
                      .data_rvalid_i(data_rvalid_i),
                      .data_rvalidpar_i(data_rvalidpar_i),
                      .data_we_o(data_we_o),
                      .data_be_o(data_be_o),
                      .data_addr_o(data_addr_o),
                      .data_achk_o(data_achk_o),
                      .data_memtype_o(data_memtype_o),
                      .data_prot_o(data_prot_o),
                      .data_dbg_o(data_dbg_o),
                      .data_wdata_o(data_wdata_o),
                      .data_rdata_i(data_rdata_i),
                      .data_rchk_i(data_rchk_i),
                      .data_err_i(data_err_i),

                      .mcycle_o(mcycle),

                      .irq_i({ irq_fast_i, 4'b0, irq_external_i, 3'b0, irq_timer_i, 3'b0, irq_software_i, 3'b0 }),
                      //.irq_ack_o(irq_ack_o),
                      //.irq_id_o (irq_id_o),

                      .clic_irq_i(),
                      .clic_irq_id_i(),
                      .clic_irq_level_i(),
                      .clic_irq_priv_i(),
                      .clic_irq_shv_i(),

                      .fencei_flush_req_o(fencei_flush_req),
                      .fencei_flush_ack_i(1'b1),

                      .alert_minor_o(alert_minor),
                      .alert_major_o(alert_major),

                      .debug_req_i(debug_req_i),
                      .debug_havereset_o(),
                      .debug_running_o(),
                      .debug_halted_o(),

                      .fetch_enable_i(fetch_enable_i),
                      .core_sleep_o(core_sleep_o));

`ifdef VRTLFI
        string module_hierarchy =
                   $sformatf("%m"); /* needed for naming of the signals - should be "vrtl_core_X.cv32e40s" */

        always_ff @(posedge clk_i or negedge rst_ni)
        begin
            if (~rst_ni)
            begin
                vrtlfi_pf_signalreport($sformatf("%m.reset"), 1); /* global reset */
            end
            else
            begin
                /* general signals of interest */
                vrtlfi_pf_signalreport($sformatf("%m.reset"), 0); /* global reset */
                /* riscv privilege level */
                vrtlfi_pf_signalreport($sformatf("%m.priv_lvl"), wrapper_i.core_i.priv_lvl);
                vrtlfi_pf_signalreport($sformatf("%m.fence"),
                                       wrapper_i.core_i.id_stage_i.decoder_i.i_decoder_i.decoder_ctrl_o
                                           .sys_fencei_insn); /* riscv fence instr decoded */
                vrtlfi_pf_signalreport(
                    $sformatf("%m.alert_major"),
                    wrapper_i.core_i.alert_major_o); /* major security alert, e.g., RF ecc check fail */
                vrtlfi_pf_signalreport(
                    $sformatf("%m.alert_minor"),
                    wrapper_i.core_i.alert_minor_o); /* minor security alert, e.g., lfsr lookup or ISA exceptions */
                                                     /* A: Prefetch */
                vrtlfi_pf_signalreport($sformatf("%m.instr_req_o"), wrapper_i.core_i.instr_req_o);
                vrtlfi_pf_signalreport($sformatf("%m.instr_addr_o"), wrapper_i.core_i.instr_addr_o);
                vrtlfi_pf_signalreport($sformatf("%m.instr_gnt_i"), wrapper_i.core_i.instr_gnt_i);
                vrtlfi_pf_signalreport($sformatf("%m.instr_rvalid_i"), wrapper_i.core_i.instr_rvalid_i);
                vrtlfi_pf_signalreport($sformatf("%m.instr_rdata_i"), wrapper_i.core_i.instr_rdata_i);
                vrtlfi_pf_signalreport($sformatf("%m.instr_err_i"), wrapper_i.core_i.instr_err_i);
                /* B: Controller */
                vrtlfi_pf_signalreport($sformatf("%m.exc_irq"), wrapper_i.core_i.controller_i.irq_req_ctrl_i);
                // vrtlfi_pf_signalreport($sformatf("%m.exc_pmp"), wrapper_i.core_i.id_stage_i.controller_i.data_err_q);
                // vrtlfi_pf_signalreport($sformatf("%m.exc_fetch"),
                // wrapper_i.core_i.id_stage_i.controller_i.is_fetch_failed_i);
                // vrtlfi_pf_signalreport($sformatf("%m.exc_ill_instr"),
                // wrapper_i.core_i.id_stage_i.controller_i.illegal_insn_q);
                // vrtlfi_pf_signalreport($sformatf("%m.exc_ebreak"),
                // wrapper_i.core_i.id_stage_i.controller_i.ebrk_insn_i);
                // vrtlfi_pf_signalreport($sformatf("%m.exc_ecall"),
                // wrapper_i.core_i.id_stage_i.controller_i.ecall_insn_i);
                // vrtlfi_pf_signalreport($sformatf("%m.exc_cause"),
                // wrapper_i.core_i.id_stage_i.controller_i.exc_cause_o);
                /* 1: IF */
                vrtlfi_pf_signalreport($sformatf("%m.if.pc"), wrapper_i.core_i.if_stage_i.pc_if_o);
                vrtlfi_pf_signalreport($sformatf("%m.if.idata"),
                                       wrapper_i.core_i.if_stage_i.if_id_pipe_o.instr.bus_resp.rdata);
                vrtlfi_pf_signalreport($sformatf("%m.if.ready"), wrapper_i.core_i.if_stage_i.if_ready);
                vrtlfi_pf_signalreport($sformatf("%m.if.valid"), wrapper_i.core_i.if_stage_i.if_id_pipe_o.instr_valid);
                vrtlfi_pf_signalreport($sformatf("%m.if.is_compressed"),
                                       wrapper_i.core_i.if_stage_i.if_id_pipe_o.instr_meta.compressed);
                // vrtlfi_pf_signalreport($sformatf("%m.if.hwlp_jump"), wrapper_i.core_i.if_stage_i.hwlp_jump_i);
                /* 2: DECODE */
                vrtlfi_pf_signalreport($sformatf("%m.id.pc"), wrapper_i.core_i.id_stage_i.id_ex_pipe_o.pc);
                vrtlfi_pf_signalreport($sformatf("%m.id.idata"),
                                       wrapper_i.core_i.id_stage_i.id_ex_pipe_o.instr.bus_resp.rdata);
                vrtlfi_pf_signalreport($sformatf("%m.id.ready"), wrapper_i.core_i.id_stage_i.id_ready_o);
                vrtlfi_pf_signalreport($sformatf("%m.id.valid"), wrapper_i.core_i.id_stage_i.id_valid_o);
                vrtlfi_pf_signalreport($sformatf("%m.id.is_compressed"),
                                       wrapper_i.core_i.id_stage_i.id_ex_pipe_o.instr_meta.compressed);
                /* 3: EXECUTE */
                vrtlfi_pf_signalreport($sformatf("%m.ex.ready"), wrapper_i.core_i.ex_ready);
                vrtlfi_pf_signalreport($sformatf("%m.ex.valid"), wrapper_i.core_i.ex_valid);
                // vrtlfi_pf_signalreport($sformatf("%m.ex.pc"), wrapper_i.core_i.pc_ex);
                /* 4: WRITEBACK */
                vrtlfi_pf_signalreport($sformatf("%m.wb.ready"), wrapper_i.core_i.wb_stage_i.wb_ready_o);
                vrtlfi_pf_signalreport($sformatf("%m.wb.valid"), wrapper_i.core_i.wb_stage_i.wb_valid_o);
            end
        end
`endif

        /*******************
         * DPI-C Functions *
         *******************/
        function void sv_write_GPR
            (int id,
             longint unsigned data);
            $display("UNEXPEDTED: sv_write_GPR: id = 0x%0h, data = 0x%0h \n", id, data);
            return; // not implmented do not use.
        endfunction
        export "DPI-C" function sv_write_GPR;

            function longint
                unsigned sv_read_GPR(int id);
                return wrapper_i.core_i.register_file_wrapper_i.register_file_i.mem[id];
            endfunction
            export "DPI-C" function sv_read_GPR;

                function void sv_write_CSR
                    (int id,
                     longint unsigned data);
                    $display("UNEXPEDTED: sv_write_CSR: id = 0x%0h, data = 0x%0h \n", id, data);
                    return;
                endfunction
                export "DPI-C" function sv_write_CSR;

                    function longint
                        unsigned sv_read_CSR(int id);
                        unique case (id)
                        CSR_MSTATUS /*12'h300*/:
                            return wrapper_i.core_i.cs_registers_i.mstatus_q;
                        CSR_MISA /*12'h301*/:
                            return wrapper_i.core_i.cs_registers_i.MISA_VALUE; // not implemented as CSR
                        CSR_MIE /*12'h304*/:
                            return wrapper_i.core_i.cs_registers_i.mie_q;
                        CSR_MTVEC /*12'h305*/: begin
                            return wrapper_i.core_i.cs_registers_i.mtvec_q;
                        end
                        CSR_MCOUNTEREN /*12'h306*/:
                            return wrapper_i.core_i.cs_registers_i.mcounteren_rdata;
                        CSR_MTVT /*12'h307*/:
                            return wrapper_i.core_i.cs_registers_i.mtvt_q;
                        CSR_MSTATEEN0:
                            return wrapper_i.core_i.cs_registers_i.mstateen0_q;
                        CSR_MSTATEEN1:
                            return 0; // not implemented
                        CSR_MSTATEEN2:
                            return 0; // not implemented
                        CSR_MSTATEEN3:
                            return 0; // not implemented
                        CSR_MSTATUSH:
                            return 0; // not implemented
                        CSR_MSTATEEN0H:
                            return 0; // not implemented
                        CSR_MSTATEEN1H:
                            return 0; // not implemented
                        CSR_MSTATEEN2H:
                            return 0; // not implemented
                        CSR_MSTATEEN3H:
                            return 0; // not implemented
                        CSR_MCOUNTINHIBIT /*12'h320*/:
                            return wrapper_i.core_i.cs_registers_i.mcountinhibit_q;
                        CSR_MHPMEVENT3 /*12'h323*/:
                            return wrapper_i.core_i.cs_registers_i.mhpmevent_q[3];
                        CSR_MHPMEVENT4 /*12'h324*/:
                            return wrapper_i.core_i.cs_registers_i.mhpmevent_q[4];
                        CSR_MHPMEVENT5 /*12'h325*/:
                            return wrapper_i.core_i.cs_registers_i.mhpmevent_q[5];
                        CSR_MHPMEVENT6 /*12'h326*/:
                            return wrapper_i.core_i.cs_registers_i.mhpmevent_q[6];
                        12'h327:
                            return wrapper_i.core_i.cs_registers_i.mhpmevent_q[7];
                        12'h328:
                            return wrapper_i.core_i.cs_registers_i.mhpmevent_q[8];
                        12'h329:
                            return wrapper_i.core_i.cs_registers_i.mhpmevent_q[9];
                        12'h32a:
                            return wrapper_i.core_i.cs_registers_i.mhpmevent_q[10];
                        12'h32b:
                            return wrapper_i.core_i.cs_registers_i.mhpmevent_q[11];
                        12'h32c:
                            return wrapper_i.core_i.cs_registers_i.mhpmevent_q[12];
                        12'h32d:
                            return wrapper_i.core_i.cs_registers_i.mhpmevent_q[13];
                        12'h32e:
                            return wrapper_i.core_i.cs_registers_i.mhpmevent_q[14];
                        12'h32f:
                            return wrapper_i.core_i.cs_registers_i.mhpmevent_q[15];
                        12'h330:
                            return wrapper_i.core_i.cs_registers_i.mhpmevent_q[16];
                        12'h331:
                            return wrapper_i.core_i.cs_registers_i.mhpmevent_q[17];
                        12'h332:
                            return wrapper_i.core_i.cs_registers_i.mhpmevent_q[18];
                        12'h333:
                            return wrapper_i.core_i.cs_registers_i.mhpmevent_q[19];
                        12'h334:
                            return wrapper_i.core_i.cs_registers_i.mhpmevent_q[20];
                        12'h335:
                            return wrapper_i.core_i.cs_registers_i.mhpmevent_q[21];
                        12'h336:
                            return wrapper_i.core_i.cs_registers_i.mhpmevent_q[22];
                        12'h337:
                            return wrapper_i.core_i.cs_registers_i.mhpmevent_q[23];
                        12'h338:
                            return wrapper_i.core_i.cs_registers_i.mhpmevent_q[24];
                        12'h339:
                            return wrapper_i.core_i.cs_registers_i.mhpmevent_q[25];
                        12'h33a:
                            return wrapper_i.core_i.cs_registers_i.mhpmevent_q[26];
                        12'h33b:
                            return wrapper_i.core_i.cs_registers_i.mhpmevent_q[27];
                        12'h33c:
                            return wrapper_i.core_i.cs_registers_i.mhpmevent_q[28];
                        12'h33d:
                            return wrapper_i.core_i.cs_registers_i.mhpmevent_q[29];
                        12'h33e:
                            return wrapper_i.core_i.cs_registers_i.mhpmevent_q[30];
                        12'h33f:
                            return wrapper_i.core_i.cs_registers_i.mhpmevent_q[31];
                        CSR_MSCRATCH /*12'h340*/:
                            return wrapper_i.core_i.cs_registers_i.mscratch_q;
                        CSR_MEPC /*12'h341*/:
                            return wrapper_i.core_i.cs_registers_i.mepc_q;
                        CSR_MCAUSE /*12'h342*/:
                            return wrapper_i.core_i.cs_registers_i.mcause_q;
                        CSR_MTVAL /*12'h343*/:
                            return 0; // not implemented
                        CSR_MIP /*12'h344*/:
                            return wrapper_i.core_i.cs_registers_i.mip_i;
                        CSR_MNXTI /*12'h345*/:
                            return 1; // no idea to be honest...
                        CSR_MINTSTATUS /*12'h346*/:
                            return wrapper_i.core_i.cs_registers_i.mintstatus_q;
                        CSR_MINTTHRESH /*12'h347*/:
                            return wrapper_i.core_i.cs_registers_i.mintthresh_q;
                        CSR_MSCRATCHCSW /*12'h348*/:
                            return wrapper_i.core_i.cs_registers_i.mscratchcsw_q;
                        CSR_MSCRATCHCSWL /*12'h349*/:
                            return wrapper_i.core_i.cs_registers_i.mscratchcswl_q;
                        CSR_MCLICBASE /*12'h34A*/:
                            return wrapper_i.core_i.cs_registers_i.mclicbase_q;

                        CSR_PMPCFG0, CSR_PMPCFG1, CSR_PMPCFG2, CSR_PMPCFG3, CSR_PMPCFG4, CSR_PMPCFG5, CSR_PMPCFG6,
                            CSR_PMPCFG7, CSR_PMPCFG8, CSR_PMPCFG9, CSR_PMPCFG10, CSR_PMPCFG11, CSR_PMPCFG12,
                            CSR_PMPCFG13, CSR_PMPCFG14, CSR_PMPCFG15: begin
                            return{ wrapper_i.core_i.cs_registers_i.pmpncfg_q[6'(id[3 : 0] * 4 + 3)],
                                    wrapper_i.core_i.cs_registers_i.pmpncfg_q[6'(id[3 : 0] * 4 + 2)],
                                    wrapper_i.core_i.cs_registers_i.pmpncfg_q[6'(id[3 : 0] * 4 + 1)],
                                    wrapper_i.core_i.cs_registers_i.pmpncfg_q[6'(id[3 : 0] * 4 + 0)] };
                        end

                        CSR_PMPADDR16, CSR_PMPADDR17, CSR_PMPADDR18, CSR_PMPADDR19, CSR_PMPADDR20, CSR_PMPADDR21,
                            CSR_PMPADDR22, CSR_PMPADDR23, CSR_PMPADDR24, CSR_PMPADDR25, CSR_PMPADDR26, CSR_PMPADDR27,
                            CSR_PMPADDR28, CSR_PMPADDR29, CSR_PMPADDR30, CSR_PMPADDR31: begin
                            return wrapper_i.core_i.cs_registers_i.pmp_addr_q[6'(16 * 1 + id[3 : 0])];
                        end

                        CSR_PMPADDR32, CSR_PMPADDR33, CSR_PMPADDR34, CSR_PMPADDR35, CSR_PMPADDR36, CSR_PMPADDR37,
                            CSR_PMPADDR38, CSR_PMPADDR39, CSR_PMPADDR40, CSR_PMPADDR41, CSR_PMPADDR42, CSR_PMPADDR43,
                            CSR_PMPADDR44, CSR_PMPADDR45, CSR_PMPADDR46, CSR_PMPADDR47: begin
                            return wrapper_i.core_i.cs_registers_i.pmp_addr_q[6'(16 * 2 + id[3 : 0])];
                        end

                        CSR_MENVCFG:
                            return 0; // not implemented
                        CSR_MENVCFGH:
                            return 0; // not implemented
                        CSR_MSECCFG:
                            return wrapper_i.core_i.cs_registers_i.pmp_mseccfg_q;
                        CSR_MSECCFGH:
                            return 0; // not implemented

                        CSR_TSELECT:
                            return wrapper_i.core_i.cs_registers_i.tselect_q;
                        CSR_TDATA1:
                            return wrapper_i.core_i.cs_registers_i.tdata1_q;
                        CSR_TDATA2:
                            return wrapper_i.core_i.cs_registers_i.tdata2_q;
                        CSR_TDATA3:
                            return 0; // not implmented
                        CSR_TINFO:
                            return wrapper_i.core_i.cs_registers_i.tinfo_q;
                        CSR_TCONTROL:
                            return 0; // not implmented

                        CSR_DCSR:
                            return wrapper_i.core_i.cs_registers_i.dcsr_q;
                        CSR_DPC:
                            return wrapper_i.core_i.cs_registers_i.dpc_q;
                        CSR_DSCRATCH0:
                            return wrapper_i.core_i.cs_registers_i.dscratch0_q;
                        CSR_DSCRATCH1:
                            return wrapper_i.core_i.cs_registers_i.dscratch1_q;

                        CSR_MCYCLE /*12'hb00*/:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[0];
                        CSR_MINSTRET /*12'hb02*/:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[2];
                        12'hb03:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[3];
                        12'hb04:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[4];
                        12'hb05:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[5];
                        12'hb06:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[6];
                        12'hb07:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[7];
                        12'hb08:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[8];
                        12'hb09:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[9];
                        12'hb0a:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[10];
                        12'hb0b:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[11];
                        12'hb0c:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[12];
                        12'hb0d:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[13];
                        12'hb0e:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[14];
                        12'hb0f:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[15];
                        12'hb10:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[16];
                        12'hb11:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[17];
                        12'hb12:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[18];
                        12'hb13:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[19];
                        12'hb14:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[20];
                        12'hb15:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[21];
                        12'hb16:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[22];
                        12'hb17:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[23];
                        12'hb18:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[24];
                        12'hb19:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[25];
                        12'hb1a:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[26];
                        12'hb1b:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[27];
                        12'hb1c:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[28];
                        12'hb1d:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[29];
                        12'hb1e:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[30];
                        12'hb1f:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[31];
                        CSR_MCYCLEH /*12'hb80*/:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[32];
                        CSR_MINSTRETH /*12'hb82*/:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[34];
                        12'hb83:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[35];
                        12'hb84:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[36];
                        12'hb85:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[37];
                        12'hb86:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[38];
                        12'hb87:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[39];
                        12'hb88:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[40];
                        12'hb89:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[41];
                        12'hb8a:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[42];
                        12'hb8b:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[43];
                        12'hb8c:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[44];
                        12'hb8d:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[45];
                        12'hb8e:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[46];
                        12'hb8f:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[47];
                        12'hb90:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[48];
                        12'hb91:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[49];
                        12'hb92:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[50];
                        12'hb93:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[51];
                        12'hb94:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[52];
                        12'hb95:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[53];
                        12'hb96:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[54];
                        12'hb97:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[55];
                        12'hb98:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[56];
                        12'hb99:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[57];
                        12'hb9a:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[58];
                        12'hb9b:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[59];
                        12'hb9c:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[60];
                        12'hb9d:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[61];
                        12'hb9e:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[62];
                        12'hb9f:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[63];

                        CSR_MVENDORID:
                            return{ MVENDORID_BANK, MVENDORID_OFFSET };
                        CSR_MARCHID:
                            return MARCHID;
                        CSR_MIMPID:
                            return wrapper_i.core_i.cs_registers_i.mimpid_rdata;
                        CSR_MHARTID:
                            return hart_id_i;
                        CSR_MCONFIGPTR:
                            return 0; // not implemented
                        endcase
                    endfunction
                    export "DPI-C" function sv_read_CSR;

                        function void sv_write_PC
                            (longint unsigned address);
                            wrapper_i.core_i.id_stage_i.id_ex_pipe_o.pc = address;
                        endfunction
                        export "DPI-C" function sv_write_PC;

                            function longint
                                unsigned sv_read_PC();
                                return wrapper_i.core_i.id_stage_i.id_ex_pipe_o.pc;
                                // return wrapper_i.core_i.if_stage_i.pc_id_o;
                            endfunction
                            export "DPI-C" function sv_read_PC;
                            endmodule
