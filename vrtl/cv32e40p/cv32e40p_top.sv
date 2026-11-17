// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file cv32e40p_top.sv
/// @date 2021-10-26
/// @brief cv32e40p top-level module with traced signals
/// for more convenient verilator interface
////////////////////////////////////////////////////////////////////////////////////////////////////
`ifdef VRTLFI
import "DPI-C" function void vrtlfi_pf_signalreport
    (string uid,
     longint value);
    import cv32e40p_pkg::*;
`endif

    module cv32e40p_top
        #(parameter INSTR_RDATA_WIDTH = 32,
          parameter ADDR_WIDTH = 32,
          // parameter BOOT_ADDR = 'h80,
          parameter PULP_XPULP = 0,
          parameter PULP_CLUSTER = 0,
          parameter FPU = 0,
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
            input logic instr_gnt_i,
            /*The other side accepted the request. instr_addr_o may change in the next cycle */
            input logic instr_rvalid_i,
            /*instr_rdata_is holds valid data when instr_rvalid_i is high. This signal will be high for exactly one
               cycle per request. */
            output logic [ADDR_WIDTH - 1 : 0] instr_addr_o,
            /*Address */
            input logic [INSTR_RDATA_WIDTH - 1 : 0] instr_rdata_i,
            /*Data read from memory */

            // Data Memory Interface
            output logic data_req_o,
            /*Request ready, must stay high until data_gnt_i is high for one cycle */
            input logic data_gnt_i,
            /*The other side accepted the request. data_addr_o may change in the next cycle */
            input logic data_rvalid_i,
            /*data_rdata_i holds valid data when data_rvalid_i is high. This signal will be high for exactly one cycle
               per request. */
            output logic [ADDR_WIDTH - 1 : 0] data_addr_o,
            /*Address */
            output logic data_we_o,
            /*Write Enable, high for writes, low for reads. Sent together with data_req_o */
            output logic [3 : 0] data_be_o,
            /*Byte Enable. Is set for the bytes to write/read, sent together with data_req_o */
            input logic [31 : 0] data_rdata_i,
            /*Data read from memory */
            output logic [31 : 0] data_wdata_o,
            /*Data to be written to memory, sent together with data_req_o */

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

            // Signalreport enabling
            input logic pipeline_logging_en_i,
            input logic switch_and_tandem_en_i);

        import cv32e40p_apu_core_pkg::*;

        logic irq_ack_o;
        logic [4 : 0] irq_id_o;

        logic debug_req_i;
        assign debug_req_i = 1'b0;

        logic core_sleep_o;

        // APU Core to FP Wrapper
        logic apu_req;
        logic [APU_NARGS_CPU - 1 : 0][31 : 0] apu_operands;
        logic [APU_WOP_CPU - 1 : 0] apu_op;
        logic [APU_NDSFLAGS_CPU - 1 : 0] apu_flags;

        // APU FP Wrapper to Core
        logic apu_gnt;
        logic apu_rvalid;
        logic [31 : 0] apu_rdata;
        logic [APU_NUSFLAGS_CPU - 1 : 0] apu_rflags;

        // instantiate the core
        cv32e40p_wrapper #(.PULP_XPULP(PULP_XPULP),
                           .PULP_CLUSTER(PULP_CLUSTER),
                           .FPU(FPU),
                           .PULP_ZFINX(PULP_ZFINX),
                           .NUM_MHPMCOUNTERS(NUM_MHPMCOUNTERS))
            wrapper_i(.clk_i(clk_i),
                      .rst_ni(rst_ni),

                      .pulp_clock_en_i(1'b1),
                      .scan_cg_en_i(scan_cg_en_i),
                      //(1'b0),

                      .boot_addr_i(boot_addr_i),
                      .mtvec_addr_i(32'h0),
                      .dm_halt_addr_i(DM_HALTADDRESS),
                      .hart_id_i(hart_id_i),
                      .dm_exception_addr_i(32'h0),

                      .instr_addr_o(instr_addr_o),
                      .instr_req_o(instr_req_o),
                      .instr_rdata_i(instr_rdata_i),
                      .instr_gnt_i(instr_gnt_i),
                      .instr_rvalid_i(instr_rvalid_i),

                      .data_addr_o(data_addr_o),
                      .data_wdata_o(data_wdata_o),
                      .data_we_o(data_we_o),
                      .data_req_o(data_req_o),
                      .data_be_o(data_be_o),
                      .data_rdata_i(data_rdata_i),
                      .data_gnt_i(data_gnt_i),
                      .data_rvalid_i(data_rvalid_i),

                      .apu_req_o(apu_req),
                      .apu_gnt_i(apu_gnt),
                      .apu_operands_o(apu_operands),
                      .apu_op_o(apu_op),
                      .apu_flags_o(apu_flags),
                      .apu_rvalid_i(apu_rvalid),
                      .apu_result_i(apu_rdata),
                      .apu_flags_i(apu_rflags),

                      .irq_i({ irq_fast_i, 4'b0, irq_external_i, 3'b0, irq_timer_i, 3'b0, irq_software_i, 3'b0 }),
                      .irq_ack_o(irq_ack_o),
                      .irq_id_o(irq_id_o),

                      .debug_req_i(debug_req_i),
                      .debug_havereset_o(),
                      .debug_running_o(),
                      .debug_halted_o(),

                      .fetch_enable_i(fetch_enable_i),
                      .core_sleep_o(core_sleep_o));
        generate
            if (FPU)
            begin
                cv32e40p_fp_wrapper fp_wrapper_i(.clk_i(clk_i),
                                                 .rst_ni(rst_ni),
                                                 .apu_req_i(apu_req),
                                                 .apu_gnt_o(apu_gnt),
                                                 .apu_operands_i(apu_operands),
                                                 .apu_op_i(apu_op),
                                                 .apu_flags_i(apu_flags),
                                                 .apu_rvalid_o(apu_rvalid),
                                                 .apu_rdata_o(apu_rdata),
                                                 .apu_rflags_o(apu_rflags));
            end
            else
            begin
                assign apu_gnt = '0;
                assign apu_operands = '0;
                assign apu_op = '0;
                assign apu_flags = '0;
                assign apu_rvalid = '0;
                assign apu_rdata = '0;
                assign apu_rflags = '0;
            end
        endgenerate

`ifdef VRTLFI
        string module_hierarchy;

        always_ff @(posedge clk_i or negedge rst_ni)
        begin
            // A checkpoint can originate from another model instance. Refresh
            // the capture scope before reporting, including inside the GPR loop.
            module_hierarchy = $sformatf("%m");
            if (~rst_ni)
            begin
                vrtlfi_pf_signalreport($sformatf("%m.reset"), 1); /* global reset */
            end
            else
            begin
                /* needed for ebreak*/
                vrtlfi_pf_signalreport($sformatf("%m.id.pc"), wrapper_i.core_i.id_stage_i.pc_id_i);
                vrtlfi_pf_signalreport($sformatf("%m.id.idata"), wrapper_i.core_i.id_stage_i.instr);

                if (pipeline_logging_en_i || switch_and_tandem_en_i)
                begin
                    vrtlfi_pf_signalreport($sformatf("%m.id.valid"), wrapper_i.core_i.id_stage_i.id_valid_o);
                    vrtlfi_pf_signalreport($sformatf("%m.ex.ready"), wrapper_i.core_i.ex_ready);
                    vrtlfi_pf_signalreport($sformatf("%m.if.pc"), wrapper_i.core_i.if_stage_i.pc_if_o);
                end

                if (pipeline_logging_en_i)
                begin
                    /* general signals of interest */
                    vrtlfi_pf_signalreport($sformatf("%m.reset"), 0); /* global reset */
                    vrtlfi_pf_signalreport($sformatf("%m.priv_lvl"),
                                           wrapper_i.core_i.current_priv_lvl); /* riscv privilege level */
                                                                               /* A: Prefetch */
                    vrtlfi_pf_signalreport($sformatf("%m.instr_req_o"), wrapper_i.core_i.if_stage_i.instr_req_o);
                    vrtlfi_pf_signalreport($sformatf("%m.instr_addr_o"), wrapper_i.core_i.if_stage_i.instr_addr_o);
                    vrtlfi_pf_signalreport($sformatf("%m.instr_gnt_i"), wrapper_i.core_i.if_stage_i.instr_gnt_i);
                    vrtlfi_pf_signalreport($sformatf("%m.instr_rvalid_i"), wrapper_i.core_i.if_stage_i.instr_rvalid_i);
                    vrtlfi_pf_signalreport($sformatf("%m.instr_rdata_i"), wrapper_i.core_i.if_stage_i.instr_rdata_i);
                    /* B: Controller */
                    vrtlfi_pf_signalreport($sformatf("%m.exc_irq"),
                                           wrapper_i.core_i.id_stage_i.controller_i.irq_req_ctrl_i);
                    vrtlfi_pf_signalreport($sformatf("%m.exc_pmp"),
                                           wrapper_i.core_i.id_stage_i.controller_i.data_err_q);
                    vrtlfi_pf_signalreport($sformatf("%m.exc_fetch"),
                                           wrapper_i.core_i.id_stage_i.controller_i.is_fetch_failed_i);
                    vrtlfi_pf_signalreport($sformatf("%m.exc_ill_instr"),
                                           wrapper_i.core_i.id_stage_i.controller_i.illegal_insn_q);
                    vrtlfi_pf_signalreport($sformatf("%m.exc_ebreak"),
                                           wrapper_i.core_i.id_stage_i.controller_i.ebrk_insn_i);
                    vrtlfi_pf_signalreport($sformatf("%m.exc_ecall"),
                                           wrapper_i.core_i.id_stage_i.controller_i.ecall_insn_i);
                    vrtlfi_pf_signalreport($sformatf("%m.exc_cause"),
                                           wrapper_i.core_i.id_stage_i.controller_i.exc_cause_o);
                    /* 1: IF */
                    vrtlfi_pf_signalreport($sformatf("%m.if.idata"), wrapper_i.core_i.if_stage_i.instr_rdata_i);
                    vrtlfi_pf_signalreport($sformatf("%m.if.ready"), wrapper_i.core_i.if_stage_i.if_ready);
                    vrtlfi_pf_signalreport($sformatf("%m.if.valid"), wrapper_i.core_i.if_stage_i.if_valid);
                    vrtlfi_pf_signalreport($sformatf("%m.if.is_compressed"),
                                           wrapper_i.core_i.if_stage_i.is_compressed_id_o);
                    vrtlfi_pf_signalreport($sformatf("%m.if.hwlp_jump"), wrapper_i.core_i.if_stage_i.hwlp_jump_i);
                    /* 2: DECODE */
                    vrtlfi_pf_signalreport($sformatf("%m.id.ready"), wrapper_i.core_i.id_stage_i.id_ready_o);
                    vrtlfi_pf_signalreport($sformatf("%m.id.is_compressed"),
                                           wrapper_i.core_i.id_stage_i.is_compressed_i);
                    vrtlfi_pf_signalreport($sformatf("%m.id.is_decoding"), wrapper_i.core_i.id_stage_i.is_decoding_o);
                    vrtlfi_pf_signalreport($sformatf("%m.id.is_illegal"), wrapper_i.core_i.id_stage_i.illegal_insn_dec);
                    /* 3: EXECUTE */
                    vrtlfi_pf_signalreport($sformatf("%m.ex.valid"), wrapper_i.core_i.ex_valid);
                    vrtlfi_pf_signalreport($sformatf("%m.ex.pc"), wrapper_i.core_i.pc_ex);
                    /* 4: WRITEBACK */
                    vrtlfi_pf_signalreport($sformatf("%m.wb.ready"), wrapper_i.core_i.id_stage_i.wb_ready_i);
                    vrtlfi_pf_signalreport($sformatf("%m.wb.valid"), wrapper_i.core_i.regfile_we_wb);
                end

                if (switch_and_tandem_en_i)
                begin
                    /* FORWARDING */
                    vrtlfi_pf_signalreport($sformatf("%m.alu.fw.we"), wrapper_i.core_i.id_stage_i.regfile_alu_we_fw_i);
                    vrtlfi_pf_signalreport($sformatf("%m.alu.fw.addr"),
                                           wrapper_i.core_i.id_stage_i.regfile_alu_waddr_fw_i);
                    vrtlfi_pf_signalreport($sformatf("%m.alu.fw.data"),
                                           wrapper_i.core_i.id_stage_i.regfile_alu_wdata_fw_i);
                    vrtlfi_pf_signalreport($sformatf("%m.wb.we"), wrapper_i.core_i.id_stage_i.regfile_we_wb_i);
                    vrtlfi_pf_signalreport($sformatf("%m.wb.addr"), wrapper_i.core_i.id_stage_i.regfile_waddr_wb_i);
                    vrtlfi_pf_signalreport($sformatf("%m.wb.data"), wrapper_i.core_i.id_stage_i.regfile_wdata_wb_i);

                    vrtlfi_pf_signalreport($sformatf("%m.lsu.busy"), wrapper_i.core_i.lsu_busy);
                    vrtlfi_pf_signalreport($sformatf("%m.lsu.we_ex"), wrapper_i.core_i.data_we_ex);
                    vrtlfi_pf_signalreport($sformatf("%m.id.halt_id"), wrapper_i.core_i.id_stage_i.halt_id);

                    /* GENERAL PURPOSE REGISTERS */
                    for (int i = 0; i < 32; i++)
                        vrtlfi_pf_signalreport($sformatf("%s.X%.1d", module_hierarchy, i),
                                               wrapper_i.core_i.id_stage_i.register_file_i.mem[i]);

                    /* CONTROL AND STATUS REGISTERS */
                    // Machine trap setup
                    /* 0x300 */ vrtlfi_pf_signalreport($sformatf("%m.csr.mstatus"),
                                                       wrapper_i.core_i.cs_registers_i.mstatus_q);
                    /* 0x301 */ /* csr.misa - not implemented - read only */
                    /* 0x304 */ vrtlfi_pf_signalreport($sformatf("%m.csr.mie"), wrapper_i.core_i.cs_registers_i.mie_q);
                    /* 0x305 */ vrtlfi_pf_signalreport($sformatf("%m.csr.mtvec"),
                                                       wrapper_i.core_i.cs_registers_i.mtvec_q);

                    // // Performance counters
                    // /* 0x306 */ /* csr.mcounteren - not implemented - not available if PULP_SECURE = 0 */
                    // /* 0x320 */ vrtlfi_pf_signalreport($sformatf("%m.csr.mcountinhibit"),
                    // wrapper_i.core_i.cs_registers_i.mcountinhibit_q);
                    // /* 0x323 */ for (int i = 3; i < 32; i++)
                    // /* 0x33f */     vrtlfi_pf_signalreport($sformatf("%s.csr.mhpmevent%.1d", module_hierarchy, i),
                    // wrapper_i.core_i.cs_registers_i.mhpmevent_q[i]);

                    // Machine trap handling
                    /* 0x340 */ vrtlfi_pf_signalreport($sformatf("%m.csr.mscratch"),
                                                       wrapper_i.core_i.cs_registers_i.mscratch_q);
                    /* 0x341 */ vrtlfi_pf_signalreport($sformatf("%m.csr.mepc"),
                                                       wrapper_i.core_i.cs_registers_i.mepc_q);
                    /* 0x342 */ vrtlfi_pf_signalreport($sformatf("%m.csr.mcause"),
                                                       wrapper_i.core_i.cs_registers_i.mcause_q);
                    /* 0x343 */ /* csr.mtval - not implemented - writes are ignored; reads return 0 */
                    /* 0x344 */ vrtlfi_pf_signalreport(
                        $sformatf("%m.csr.mip"),
                        wrapper_i.core_i.id_stage_i.int_controller_i.irq_q); // see int_controller.sv line 70

                    // // Registers for debug mode
                    // /* 0x7b0 */ vrtlfi_pf_signalreport($sformatf("%m.csr.dcsr"),
                    // wrapper_i.core_i.cs_registers_i.dcsr_q);
                    // /* 0x7b1 */ vrtlfi_pf_signalreport($sformatf("%m.csr.depc"),
                    // wrapper_i.core_i.cs_registers_i.depc_q);
                    // /* 0x7b2 */ vrtlfi_pf_signalreport($sformatf("%m.csr.dscratch0"),
                    // wrapper_i.core_i.cs_registers_i.dscratch0_q);
                    // /* 0x7b3 */ vrtlfi_pf_signalreport($sformatf("%m.csr.dscratch1"),
                    // wrapper_i.core_i.cs_registers_i.dscratch1_q);

                    // // Hardware Performance Monitor
                    // /* 0xb00 */ for (int i = 0; i < 32; i++)
                    // /* 0xb1f */     vrtlfi_pf_signalreport($sformatf("%s.csr.mhpmcounter%.1d", module_hierarchy, i),
                    // wrapper_i.core_i.cs_registers_i.mhpmcounter_q[i]);
                    // /* 0xb80 */ for (int i = 0; i < 32; i++)
                    // /* 0xb9f */     vrtlfi_pf_signalreport($sformatf("%s.csr.mhpmcounter%.1dH", module_hierarchy, i),
                    // wrapper_i.core_i.cs_registers_i.mhpmcounter_q[32+i]);

                    // // Machine information
                    // /* 0xf14 */ vrtlfi_pf_signalreport($sformatf("%m.csr.mhartid"),   hart_id_i);
                end
            end
        end
`endif

        /*******************
         * DPI-C Functions *
         *******************/
        function void sv_write_GPR
            (int id,
             longint unsigned data);
            wrapper_i.core_i.id_stage_i.register_file_i.mem[id] = data;
        endfunction
        export "DPI-C" function sv_write_GPR;

            function longint
                unsigned sv_read_GPR(int id);
                return wrapper_i.core_i.id_stage_i.register_file_i.mem[id];
            endfunction
            export "DPI-C" function sv_read_GPR;

                function void sv_write_CSR
                    (int id,
                     longint unsigned data);
                    //$display("WriteCSR: id = 0x%0h, data = 0x%0h \n", id, data);
                    unique case (id)
                    12'h300:
                        wrapper_i.core_i.cs_registers_i.mstatus_q = '{
                            data[0], data[3], data[4], data[7], cv32e40p_pkg::PrivLvl_t'(data[12 : 11]), data[17]
                        }; // packed struct assignment mprv=0, mpp, mpie, upie, mie, uie
                    12'h301:
                        ; // not implemented
                    12'h304:
                        wrapper_i.core_i.cs_registers_i.mie_q = { 20'b0, data[11 : 0] };
                    12'h305: begin
                        wrapper_i.core_i.cs_registers_i.mtvec_q = data >> 8;
                        wrapper_i.core_i.cs_registers_i.mtvec_mode_q =
                            data[0]; // use direct mode (data[0] = 0) or not vectored mode (data[0] = 1, default)
                    end
                    12'h306:
                        ; // not implemented
                    12'h320:
                        wrapper_i.core_i.cs_registers_i.mcountinhibit_q = data;
                    12'h323:
                        wrapper_i.core_i.cs_registers_i.mhpmevent_q[3] = data;
                    12'h324:
                        wrapper_i.core_i.cs_registers_i.mhpmevent_q[4] = data;
                    12'h325:
                        wrapper_i.core_i.cs_registers_i.mhpmevent_q[5] = data;
                    12'h326:
                        wrapper_i.core_i.cs_registers_i.mhpmevent_q[6] = data;
                    12'h327:
                        wrapper_i.core_i.cs_registers_i.mhpmevent_q[7] = data;
                    12'h328:
                        wrapper_i.core_i.cs_registers_i.mhpmevent_q[8] = data;
                    12'h329:
                        wrapper_i.core_i.cs_registers_i.mhpmevent_q[9] = data;
                    12'h32a:
                        wrapper_i.core_i.cs_registers_i.mhpmevent_q[10] = data;
                    12'h32b:
                        wrapper_i.core_i.cs_registers_i.mhpmevent_q[11] = data;
                    12'h32c:
                        wrapper_i.core_i.cs_registers_i.mhpmevent_q[12] = data;
                    12'h32d:
                        wrapper_i.core_i.cs_registers_i.mhpmevent_q[13] = data;
                    12'h32e:
                        wrapper_i.core_i.cs_registers_i.mhpmevent_q[14] = data;
                    12'h32f:
                        wrapper_i.core_i.cs_registers_i.mhpmevent_q[15] = data;
                    12'h330:
                        wrapper_i.core_i.cs_registers_i.mhpmevent_q[16] = data;
                    12'h331:
                        wrapper_i.core_i.cs_registers_i.mhpmevent_q[17] = data;
                    12'h332:
                        wrapper_i.core_i.cs_registers_i.mhpmevent_q[18] = data;
                    12'h333:
                        wrapper_i.core_i.cs_registers_i.mhpmevent_q[19] = data;
                    12'h334:
                        wrapper_i.core_i.cs_registers_i.mhpmevent_q[20] = data;
                    12'h335:
                        wrapper_i.core_i.cs_registers_i.mhpmevent_q[21] = data;
                    12'h336:
                        wrapper_i.core_i.cs_registers_i.mhpmevent_q[22] = data;
                    12'h337:
                        wrapper_i.core_i.cs_registers_i.mhpmevent_q[23] = data;
                    12'h338:
                        wrapper_i.core_i.cs_registers_i.mhpmevent_q[24] = data;
                    12'h339:
                        wrapper_i.core_i.cs_registers_i.mhpmevent_q[25] = data;
                    12'h33a:
                        wrapper_i.core_i.cs_registers_i.mhpmevent_q[26] = data;
                    12'h33b:
                        wrapper_i.core_i.cs_registers_i.mhpmevent_q[27] = data;
                    12'h33c:
                        wrapper_i.core_i.cs_registers_i.mhpmevent_q[28] = data;
                    12'h33d:
                        wrapper_i.core_i.cs_registers_i.mhpmevent_q[29] = data;
                    12'h33e:
                        wrapper_i.core_i.cs_registers_i.mhpmevent_q[30] = data;
                    12'h33f:
                        wrapper_i.core_i.cs_registers_i.mhpmevent_q[31] = data;
                    12'h340:
                        wrapper_i.core_i.cs_registers_i.mscratch_q = data;
                    12'h341:
                        wrapper_i.core_i.cs_registers_i.mepc_q = data;
                    12'h342:
                        wrapper_i.core_i.cs_registers_i.mcause_q = { 26'b0, data[31], data[4 : 0] };
                    12'h343:
                        ; // not implemented
                    12'h344:
                        wrapper_i.core_i.id_stage_i.int_controller_i.irq_q = data;
                    12'hb00:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[0] = data;
                    12'hb02:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[2] = data;
                    12'hb03:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[3] = data;
                    12'hb04:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[4] = data;
                    12'hb05:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[5] = data;
                    12'hb06:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[6] = data;
                    12'hb07:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[7] = data;
                    12'hb08:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[8] = data;
                    12'hb09:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[9] = data;
                    12'hb0a:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[10] = data;
                    12'hb0b:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[11] = data;
                    12'hb0c:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[12] = data;
                    12'hb0d:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[13] = data;
                    12'hb0e:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[14] = data;
                    12'hb0f:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[15] = data;
                    12'hb10:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[16] = data;
                    12'hb11:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[17] = data;
                    12'hb12:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[18] = data;
                    12'hb13:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[19] = data;
                    12'hb14:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[20] = data;
                    12'hb15:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[21] = data;
                    12'hb16:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[22] = data;
                    12'hb17:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[23] = data;
                    12'hb18:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[24] = data;
                    12'hb19:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[25] = data;
                    12'hb1a:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[26] = data;
                    12'hb1b:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[27] = data;
                    12'hb1c:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[28] = data;
                    12'hb1d:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[29] = data;
                    12'hb1e:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[30] = data;
                    12'hb1f:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[31] = data;
                    12'hb80:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[32] = data;
                    12'hb82:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[34] = data;
                    12'hb83:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[35] = data;
                    12'hb84:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[36] = data;
                    12'hb85:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[37] = data;
                    12'hb86:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[38] = data;
                    12'hb87:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[39] = data;
                    12'hb88:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[40] = data;
                    12'hb89:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[41] = data;
                    12'hb8a:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[42] = data;
                    12'hb8b:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[43] = data;
                    12'hb8c:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[44] = data;
                    12'hb8d:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[45] = data;
                    12'hb8e:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[46] = data;
                    12'hb8f:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[47] = data;
                    12'hb90:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[48] = data;
                    12'hb91:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[49] = data;
                    12'hb92:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[50] = data;
                    12'hb93:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[51] = data;
                    12'hb94:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[52] = data;
                    12'hb95:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[53] = data;
                    12'hb96:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[54] = data;
                    12'hb97:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[55] = data;
                    12'hb98:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[56] = data;
                    12'hb99:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[57] = data;
                    12'hb9a:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[58] = data;
                    12'hb9b:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[59] = data;
                    12'hb9c:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[60] = data;
                    12'hb9d:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[61] = data;
                    12'hb9e:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[62] = data;
                    12'hb9f:
                        wrapper_i.core_i.cs_registers_i.mhpmcounter_q[63] = data;
                    12'hf14:
                        ; // mhartid is read-only and supplied by the external hart_id_i port.
                    endcase
                endfunction
                export "DPI-C" function sv_write_CSR;

                    function longint
                        unsigned sv_read_CSR(int id);
                        unique case (id)
                        12'h300:
                            return wrapper_i.core_i.cs_registers_i.mstatus_q;
                        12'h301:
                            return 0; // not implemented
                        12'h304:
                            return wrapper_i.core_i.cs_registers_i.mie_q;
                        12'h305: begin
                            return (wrapper_i.core_i.cs_registers_i.mtvec_q << 8) |
                                   wrapper_i.core_i.cs_registers_i.mtvec_mode_q;
                        end
                        12'h306:
                            return 0; // not implemented
                        12'h320:
                            return wrapper_i.core_i.cs_registers_i.mcountinhibit_q;
                        12'h323:
                            return wrapper_i.core_i.cs_registers_i.mhpmevent_q[3];
                        12'h324:
                            return wrapper_i.core_i.cs_registers_i.mhpmevent_q[4];
                        12'h325:
                            return wrapper_i.core_i.cs_registers_i.mhpmevent_q[5];
                        12'h326:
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
                        12'h340:
                            return wrapper_i.core_i.cs_registers_i.mscratch_q;
                        12'h341:
                            return wrapper_i.core_i.cs_registers_i.mepc_q;
                        12'h342:
                            return wrapper_i.core_i.cs_registers_i.mcause_q;
                        12'h343:
                            return 0; // not implemented
                        12'h344:
                            return wrapper_i.core_i.id_stage_i.int_controller_i.irq_q;
                        12'hb00:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[0];
                        12'hb02:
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
                        12'hb80:
                            return wrapper_i.core_i.cs_registers_i.mhpmcounter_q[32];
                        12'hb82:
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
                        12'hf14:
                            return hart_id_i;
                        endcase
                    endfunction
                    export "DPI-C" function sv_read_CSR;

                        function void sv_write_PC
                            (longint unsigned address);
                            wrapper_i.core_i.if_stage_i.pc_id_o = address;
                        endfunction
                        export "DPI-C" function sv_write_PC;

                            function longint
                                unsigned sv_read_PC();
                                return wrapper_i.core_i.id_stage_i.pc_id_i;
                                // return wrapper_i.core_i.if_stage_i.pc_id_o;
                            endfunction
                            export "DPI-C" function sv_read_PC;

                                function void sv_set_id_invalid
                                    ();
                                    wrapper_i.core_i.id_valid = 0;
                                endfunction
                                export "DPI-C" function sv_set_id_invalid;

                                    function void sv_set_ex_invalid
                                        ();
                                        wrapper_i.core_i.ex_valid = 0;
                                    endfunction
                                    export "DPI-C" function sv_set_ex_invalid;

                                    endmodule // cv32e40p_top
