// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file cva6.sv
/// @date 2020-09-29
/// @brief Ariane/CVA6 top-level module with resolved AXI-signal components
/// for more convenient verilator interface
////////////////////////////////////////////////////////////////////////////////////////////////////

import "DPI-C" function void vrtlfi_pf_signalreport
    (string uid,
     longint value);

    module cva6
        import ariane_pkg::*;
        #(parameter ariane_pkg::ariane_cfg_t ArianeCfg = ariane_pkg::ArianeDefaultConfig)
        (input logic clk_i,
         input logic rst_ni,
         // Core ID, Cluster ID and boot address are considered more or less static
         input logic [63 : 0] boot_addr_i,
         // reset boot address
         input logic [63 : 0] hart_id_i,
         // hart id in a multicore environment (reflected in a CSR)

         // Interrupt inputs
         // input  logic [1:0]     irq_i,        // level sensitive IR lines, mip & sip (async)
         input logic mip_irq_i,
         input logic sip_irq_i,
         input logic ipi_i,
         // inter-processor interrupts (async)
         // Timer facilities
         input logic time_irq_i,
         // timer interrupt in (async)
         input logic debug_req_i,
         // debug request (async)
         input logic pipeline_logging_en_i,
         input logic switch_and_tandem_en_i,

         // memory side, AXI Master
         // output ariane_axi::req_t             axi_req_o,
         // input  ariane_axi::resp_t            axi_resp_i
         /* Compatibility with xiltlm dummies (AXI3, AXI4 autoconnectors) */
         output ariane_axi::id_t wid,

         // Request/Response structs resolve
         // typedef struct packed {
         // aw_chan_t aw;
         output ariane_axi::id_t awid,
         output ariane_axi::addr_t awaddr,
         output axi_pkg::len_t awlen,
         output axi_pkg::size_t awsize,
         output axi_pkg::burst_t awburst,
         output logic awlock,
         output axi_pkg::cache_t awcache,
         output axi_pkg::prot_t awprot,
         output axi_pkg::qos_t awqos,
         output axi_pkg::region_t awregion,
         // output axi_pkg::atop_t    awatop,
         output ariane_axi::user_t awuser,
         output logic awvalid,
         // w_chan_t  w,
         output ariane_axi::data_t wdata,
         output ariane_axi::strb_t wstrb,
         output logic wlast,
         output ariane_axi::user_t wuser,
         output logic wvalid,
         output logic bready,
         // ar_chan_t ar,
         output ariane_axi::id_t arid,
         output ariane_axi::addr_t araddr,
         output axi_pkg::len_t arlen,
         output axi_pkg::size_t arsize,
         output axi_pkg::burst_t arburst,
         output logic arlock,
         output axi_pkg::cache_t arcache,
         output axi_pkg::prot_t arprot,
         output axi_pkg::qos_t arqos,
         output axi_pkg::region_t arregion,
         output ariane_axi::user_t aruser,
         output logic arvalid,
         output logic rready,
         //} req_t,

         // typedef struct packed {
         input logic awready,
         input logic arready,
         input logic wready,
         input logic bvalid,
         // b_chan_t  b,
         input ariane_axi::id_t bid,
         input axi_pkg::resp_t bresp,
         input ariane_axi::user_t buser,
         input logic rvalid,
         // r_chan_t  r,
         input ariane_axi::id_t rid,
         input ariane_axi::data_t rdata,
         input axi_pkg::resp_t rresp,
         input logic rlast,
         input ariane_axi::user_t ruser
         //} resp_t;

        );

        ariane_axi::req_t axi_ariane_req;
        ariane_axi::resp_t axi_ariane_resp;

        axi_pkg::atop_t awatop;

        // The atomic adapter is the only path between the core and external AXI.
        // AXI4 has no WID; the compatibility port follows the outgoing write address ID.
        assign wid = awid;

        logic [1 : 0] irq;
        assign irq[0] = mip_irq_i;
        assign irq[1] = sip_irq_i;

        ariane #(.ArianeCfg(ariane_soc::ArianeSocCfg))
            i_ariane(.clk_i(clk_i),
                     .rst_ni(rst_ni),
                     .boot_addr_i(boot_addr_i),
                     // start fetching from ROM
                     .hart_id_i(hart_id_i),
                     .irq_i(irq),
                     .ipi_i(ipi_i),
                     .time_irq_i(time_irq_i),
                     .debug_req_i(debug_req_i),
                     .axi_req_o(axi_ariane_req),
                     .axi_resp_i(axi_ariane_resp));

        axi_riscv_atomics #(.AXI_ADDR_WIDTH(ariane_axi::AddrWidth),
                            //(AXI_ADDR_WIDTH),
                            .AXI_DATA_WIDTH(ariane_axi::DataWidth),
                            //(AXI_DATA_WIDTH),
                            .AXI_ID_WIDTH(ariane_soc::IdWidth),
                            //(AXI_ID_WIDTH),
                            .AXI_USER_WIDTH(ariane_axi::UserWidth),
                            //(AXI_USER_WIDTH),
                            .AXI_MAX_WRITE_TXNS(1),
                            .RISCV_WORD_WIDTH(64))
            i_atomics(.clk_i(clk_i),
                      .rst_ni(rst_ni),
                      .slv_aw_addr_i(axi_ariane_req.aw.addr),
                      .slv_aw_prot_i(axi_ariane_req.aw.prot),
                      .slv_aw_region_i(axi_ariane_req.aw.region),
                      .slv_aw_atop_i(axi_ariane_req.aw.atop),
                      .slv_aw_len_i(axi_ariane_req.aw.len),
                      .slv_aw_size_i(axi_ariane_req.aw.size),
                      .slv_aw_burst_i(axi_ariane_req.aw.burst),
                      .slv_aw_lock_i(axi_ariane_req.aw.lock),
                      .slv_aw_cache_i(axi_ariane_req.aw.cache),
                      .slv_aw_qos_i(axi_ariane_req.aw.qos),
                      .slv_aw_id_i(axi_ariane_req.aw.id),
                      .slv_aw_user_i(axi_ariane_req.aw.user),
                      .slv_aw_ready_o(axi_ariane_resp.aw_ready),
                      .slv_aw_valid_i(axi_ariane_req.aw_valid),
                      .slv_ar_addr_i(axi_ariane_req.ar.addr),
                      .slv_ar_prot_i(axi_ariane_req.ar.prot),
                      .slv_ar_region_i(axi_ariane_req.ar.region),
                      .slv_ar_len_i(axi_ariane_req.ar.len),
                      .slv_ar_size_i(axi_ariane_req.ar.size),
                      .slv_ar_burst_i(axi_ariane_req.ar.burst),
                      .slv_ar_lock_i(axi_ariane_req.ar.lock),
                      .slv_ar_cache_i(axi_ariane_req.ar.cache),
                      .slv_ar_qos_i(axi_ariane_req.ar.qos),
                      .slv_ar_id_i(axi_ariane_req.ar.id),
                      .slv_ar_user_i(axi_ariane_req.ar.user),
                      .slv_ar_ready_o(axi_ariane_resp.ar_ready),
                      .slv_ar_valid_i(axi_ariane_req.ar_valid),
                      .slv_w_data_i(axi_ariane_req.w.data),
                      .slv_w_strb_i(axi_ariane_req.w.strb),
                      .slv_w_user_i(axi_ariane_req.w.user),
                      .slv_w_last_i(axi_ariane_req.w.last),
                      .slv_w_ready_o(axi_ariane_resp.w_ready),
                      .slv_w_valid_i(axi_ariane_req.w_valid),
                      .slv_r_data_o(axi_ariane_resp.r.data),
                      .slv_r_resp_o(axi_ariane_resp.r.resp),
                      .slv_r_last_o(axi_ariane_resp.r.last),
                      .slv_r_id_o(axi_ariane_resp.r.id),
                      .slv_r_user_o(axi_ariane_resp.r.user),
                      .slv_r_ready_i(axi_ariane_req.r_ready),
                      .slv_r_valid_o(axi_ariane_resp.r_valid),
                      .slv_b_resp_o(axi_ariane_resp.b.resp),
                      .slv_b_id_o(axi_ariane_resp.b.id),
                      .slv_b_user_o(axi_ariane_resp.b.user),
                      .slv_b_ready_i(axi_ariane_req.b_ready),
                      .slv_b_valid_o(axi_ariane_resp.b_valid),
                      .mst_aw_addr_o(awaddr),
                      .mst_aw_prot_o(awprot),
                      .mst_aw_region_o(awregion),
                      .mst_aw_atop_o(awatop),
                      .mst_aw_len_o(awlen),
                      .mst_aw_size_o(awsize),
                      .mst_aw_burst_o(awburst),
                      .mst_aw_lock_o(awlock),
                      .mst_aw_cache_o(awcache),
                      .mst_aw_qos_o(awqos),
                      .mst_aw_id_o(awid),
                      .mst_aw_user_o(awuser),
                      .mst_aw_ready_i(awready),
                      .mst_aw_valid_o(awvalid),
                      .mst_ar_addr_o(araddr),
                      .mst_ar_prot_o(arprot),
                      .mst_ar_region_o(arregion),
                      .mst_ar_len_o(arlen),
                      .mst_ar_size_o(arsize),
                      .mst_ar_burst_o(arburst),
                      .mst_ar_lock_o(arlock),
                      .mst_ar_cache_o(arcache),
                      .mst_ar_qos_o(arqos),
                      .mst_ar_id_o(arid),
                      .mst_ar_user_o(aruser),
                      .mst_ar_ready_i(arready),
                      .mst_ar_valid_o(arvalid),
                      .mst_w_data_o(wdata),
                      .mst_w_strb_o(wstrb),
                      .mst_w_user_o(wuser),
                      .mst_w_last_o(wlast),
                      .mst_w_ready_i(wready),
                      .mst_w_valid_o(wvalid),
                      .mst_r_data_i(rdata),
                      .mst_r_resp_i(rresp),
                      .mst_r_last_i(rlast),
                      .mst_r_id_i(rid),
                      .mst_r_user_i(ruser),
                      .mst_r_ready_o(rready),
                      .mst_r_valid_i(rvalid),
                      .mst_b_resp_i(bresp),
                      .mst_b_id_i(bid),
                      .mst_b_user_i(buser),
                      .mst_b_ready_o(bready),
                      .mst_b_valid_i(bvalid));

        // Architectural next PC advances only at retirement, including both commit ports.
        // This is observability state, not the speculative frontend fetch address.
        logic [63 : 0] retire_pc_q;
        int unsigned axi_reads_pending_q, axi_writes_pending_q;
        always_ff @(posedge clk_i or negedge rst_ni)
        begin
            if (!rst_ni)
            begin
                retire_pc_q <= boot_addr_i;
                axi_reads_pending_q <= 0;
                axi_writes_pending_q <= 0;
            end
            else
            begin
                for (int slot = 0; slot < NR_COMMIT_PORTS; slot++)
                begin
                    if (i_ariane.commit_ack[slot] && !i_ariane.commit_instr_id_commit[slot].ex.valid)
                    begin
                        if (i_ariane.commit_instr_id_commit[slot].fu == CTRL_FLOW)
                            retire_pc_q <= i_ariane.commit_instr_id_commit[slot].bp.predict_address;
                        else
                            retire_pc_q <= i_ariane.commit_instr_id_commit[slot].pc +
                                           (i_ariane.commit_instr_id_commit[slot].is_compressed ? 64'd2 : 64'd4);
                    end
                end
                if (i_ariane.eret)
                    retire_pc_q <= i_ariane.epc_commit_pcgen;
                if (i_ariane.ex_commit.valid)
                    retire_pc_q <= i_ariane.trap_vector_base_commit_pcgen;
                if (i_ariane.set_debug_pc)
                    retire_pc_q <= ariane_soc::ArianeSocCfg.DmBaseAddress + dm::HaltAddress;
                case ({ arvalid && arready, rvalid && rready && rlast })
                2'b10:
                    axi_reads_pending_q <= axi_reads_pending_q + 1;
                2'b01:
                    axi_reads_pending_q <= axi_reads_pending_q - 1;
                default:
                    ;
                endcase
                case ({ awvalid && awready, bvalid && bready })
                2'b10:
                    axi_writes_pending_q <= axi_writes_pending_q + 1;
                2'b01:
                    axi_writes_pending_q <= axi_writes_pending_q - 1;
                default:
                    ;
                endcase
            end
        end

        string module_hierarchy;
        initial
            module_hierarchy = $sformatf("%m");
        always @(posedge clk_i or negedge rst_ni)
        begin
            vrtlfi_pf_signalreport($sformatf("%s.reset", module_hierarchy), !rst_ni);
            if (rst_ni && (pipeline_logging_en_i || switch_and_tandem_en_i))
            begin
                vrtlfi_pf_signalreport($sformatf("%s.priv_lvl", module_hierarchy), i_ariane.priv_lvl);
                vrtlfi_pf_signalreport($sformatf("%s.retire.pc", module_hierarchy), retire_pc_q);
                vrtlfi_pf_signalreport($sformatf("%s.fe.pcgen.npc", module_hierarchy), i_ariane.i_frontend.npc_d);
                vrtlfi_pf_signalreport($sformatf("%s.fe.if.instr.valid", module_hierarchy),
                                       i_ariane.i_frontend.instruction_valid);
                vrtlfi_pf_signalreport($sformatf("%s.fe.flush", module_hierarchy), i_ariane.i_frontend.flush_i);
                vrtlfi_pf_signalreport($sformatf("%s.fe.if.icache_vaddr", module_hierarchy),
                                       i_ariane.i_frontend.icache_vaddr_q);
                vrtlfi_pf_signalreport($sformatf("%s.fe.if.icache_data", module_hierarchy),
                                       i_ariane.i_frontend.icache_data_q);
                vrtlfi_pf_signalreport($sformatf("%s.de.ack", module_hierarchy), i_ariane.id_stage_i.issue_instr_ack_i);
                vrtlfi_pf_signalreport($sformatf("%s.de.flush", module_hierarchy), i_ariane.id_stage_i.flush_i);
                vrtlfi_pf_signalreport($sformatf("%s.de.fetch_entry_rdy", module_hierarchy),
                                       i_ariane.id_stage_i.fetch_entry_ready_o);
                vrtlfi_pf_signalreport($sformatf("%s.de.instr.pc", module_hierarchy),
                                       i_ariane.id_stage_i.decoded_instruction.pc);
                vrtlfi_pf_signalreport($sformatf("%s.de.instr.ex.tval", module_hierarchy),
                                       i_ariane.id_stage_i.decoded_instruction.ex.tval);
                vrtlfi_pf_signalreport($sformatf("%s.de.instr.iscompr", module_hierarchy),
                                       i_ariane.id_stage_i.decoded_instruction.is_compressed);
                vrtlfi_pf_signalreport($sformatf("%s.is.scb.ack", module_hierarchy),
                                       i_ariane.issue_stage_i.i_scoreboard.issue_ack_i);
                vrtlfi_pf_signalreport($sformatf("%s.is.flush", module_hierarchy),
                                       i_ariane.flush_unissued_instr_ctrl_id | i_ariane.flush_ctrl_id);
                vrtlfi_pf_signalreport($sformatf("%s.is.scb.instr.pc", module_hierarchy),
                                       i_ariane.issue_stage_i.i_scoreboard.decoded_instr_i.pc);
                vrtlfi_pf_signalreport($sformatf("%s.is.scb.instr.ex.tval", module_hierarchy),
                                       i_ariane.issue_stage_i.i_scoreboard.decoded_instr_i.ex.tval);
                vrtlfi_pf_signalreport($sformatf("%s.is.scb.instr.iscompr", module_hierarchy),
                                       i_ariane.issue_stage_i.i_scoreboard.decoded_instr_i.is_compressed);
                vrtlfi_pf_signalreport($sformatf("%s.drain.scoreboard_empty", module_hierarchy),
                                       i_ariane.issue_stage_i.i_scoreboard.issue_cnt_q == 0);
                vrtlfi_pf_signalreport($sformatf("%s.drain.stores_empty", module_hierarchy),
                                       i_ariane.no_st_pending_commit);
                vrtlfi_pf_signalreport($sformatf("%s.drain.axi_reads", module_hierarchy), axi_reads_pending_q);
                vrtlfi_pf_signalreport($sformatf("%s.drain.axi_writes", module_hierarchy), axi_writes_pending_q);
                vrtlfi_pf_signalreport($sformatf("%s.co[0].ack", module_hierarchy), i_ariane.commit_ack[0]);
                vrtlfi_pf_signalreport($sformatf("%s.co[0].except", module_hierarchy), i_ariane.ex_commit.valid);
                vrtlfi_pf_signalreport($sformatf("%s.co[0].pc", module_hierarchy),
                                       i_ariane.commit_instr_id_commit[0].pc);
                vrtlfi_pf_signalreport($sformatf("%s.co[0].ex.tval", module_hierarchy),
                                       i_ariane.ex_commit.valid ? i_ariane.ex_commit.tval
                                                                : i_ariane.commit_instr_id_commit[0].ex.tval);
                vrtlfi_pf_signalreport($sformatf("%s.co[0].ex.cause", module_hierarchy),
                                       i_ariane.ex_commit.valid ? i_ariane.ex_commit.cause
                                                                : i_ariane.commit_instr_id_commit[0].ex.cause);
                vrtlfi_pf_signalreport($sformatf("%s.co[0].iscompr", module_hierarchy),
                                       i_ariane.commit_instr_id_commit[0].is_compressed);
                vrtlfi_pf_signalreport($sformatf("%s.co[1].ack", module_hierarchy), i_ariane.commit_ack[1]);
                vrtlfi_pf_signalreport($sformatf("%s.co[1].except", module_hierarchy),
                                       1'b0); // traps are taken only through commit port 0
                vrtlfi_pf_signalreport($sformatf("%s.co[1].pc", module_hierarchy),
                                       i_ariane.commit_instr_id_commit[1].pc);
                vrtlfi_pf_signalreport($sformatf("%s.co[1].ex.tval", module_hierarchy),
                                       i_ariane.commit_instr_id_commit[1].ex.tval);
                vrtlfi_pf_signalreport($sformatf("%s.co[1].ex.cause", module_hierarchy),
                                       i_ariane.commit_instr_id_commit[1].ex.cause);
                vrtlfi_pf_signalreport($sformatf("%s.co[1].iscompr", module_hierarchy),
                                       i_ariane.commit_instr_id_commit[1].is_compressed);
                for (int id = 0; id < 32; id++)
                begin
                    vrtlfi_pf_signalreport(
                        $sformatf("%s.X%0d", module_hierarchy, id),
                        id == 0 ? 64'b0 : i_ariane.issue_stage_i.i_issue_read_operands.i_ariane_regfile.mem[id]);
                    vrtlfi_pf_signalreport(
                        $sformatf("%s.F%0d", module_hierarchy, id),
                        i_ariane.issue_stage_i.i_issue_read_operands.float_regfile_gen.i_ariane_fp_regfile.mem[id]);
                end
                vrtlfi_pf_signalreport($sformatf("%s.csr.fflags", module_hierarchy),
                                       i_ariane.csr_regfile_i.fcsr_q.fflags);
                vrtlfi_pf_signalreport($sformatf("%s.csr.frm", module_hierarchy), i_ariane.csr_regfile_i.fcsr_q.frm);
                vrtlfi_pf_signalreport($sformatf("%s.csr.fcsr", module_hierarchy),
                                       i_ariane.csr_regfile_i.fcsr_q[7 : 0]);
                vrtlfi_pf_signalreport($sformatf("%s.csr.sstatus", module_hierarchy),
                                       i_ariane.csr_regfile_i.mstatus_q & ariane_pkg::SMODE_STATUS_READ_MASK);
                vrtlfi_pf_signalreport($sformatf("%s.csr.sie", module_hierarchy),
                                       i_ariane.csr_regfile_i.mie_q & i_ariane.csr_regfile_i.mideleg_q);
                vrtlfi_pf_signalreport($sformatf("%s.csr.stvec", module_hierarchy), i_ariane.csr_regfile_i.stvec_q);
                vrtlfi_pf_signalreport($sformatf("%s.csr.scounteren", module_hierarchy),
                                       i_ariane.csr_regfile_i.scounteren_q);
                vrtlfi_pf_signalreport($sformatf("%s.csr.sscratch", module_hierarchy),
                                       i_ariane.csr_regfile_i.sscratch_q);
                vrtlfi_pf_signalreport($sformatf("%s.csr.sepc", module_hierarchy), i_ariane.csr_regfile_i.sepc_q);
                vrtlfi_pf_signalreport($sformatf("%s.csr.scause", module_hierarchy), i_ariane.csr_regfile_i.scause_q);
                vrtlfi_pf_signalreport($sformatf("%s.csr.stval", module_hierarchy), i_ariane.csr_regfile_i.stval_q);
                vrtlfi_pf_signalreport($sformatf("%s.csr.sip", module_hierarchy),
                                       (i_ariane.csr_regfile_i.mip_q | (64'(irq[1]) << riscv::IRQ_S_EXT)) &
                                           i_ariane.csr_regfile_i.mideleg_q);
                vrtlfi_pf_signalreport($sformatf("%s.csr.satp", module_hierarchy), i_ariane.csr_regfile_i.satp_q);
                vrtlfi_pf_signalreport($sformatf("%s.csr.mstatus", module_hierarchy), i_ariane.csr_regfile_i.mstatus_q);
                vrtlfi_pf_signalreport($sformatf("%s.csr.misa", module_hierarchy), ariane_pkg::ISA_CODE);
                vrtlfi_pf_signalreport($sformatf("%s.csr.medeleg", module_hierarchy), i_ariane.csr_regfile_i.medeleg_q);
                vrtlfi_pf_signalreport($sformatf("%s.csr.mideleg", module_hierarchy), i_ariane.csr_regfile_i.mideleg_q);
                vrtlfi_pf_signalreport($sformatf("%s.csr.mie", module_hierarchy), i_ariane.csr_regfile_i.mie_q);
                vrtlfi_pf_signalreport($sformatf("%s.csr.mtvec", module_hierarchy), i_ariane.csr_regfile_i.mtvec_q);
                vrtlfi_pf_signalreport($sformatf("%s.csr.mcounteren", module_hierarchy),
                                       i_ariane.csr_regfile_i.mcounteren_q);
                vrtlfi_pf_signalreport($sformatf("%s.csr.mscratch", module_hierarchy),
                                       i_ariane.csr_regfile_i.mscratch_q);
                vrtlfi_pf_signalreport($sformatf("%s.csr.mepc", module_hierarchy), i_ariane.csr_regfile_i.mepc_q);
                vrtlfi_pf_signalreport($sformatf("%s.csr.mcause", module_hierarchy), i_ariane.csr_regfile_i.mcause_q);
                vrtlfi_pf_signalreport($sformatf("%s.csr.mtval", module_hierarchy), i_ariane.csr_regfile_i.mtval_q);
                vrtlfi_pf_signalreport($sformatf("%s.csr.mip", module_hierarchy),
                                       i_ariane.csr_regfile_i.mip_q | (64'(irq[1]) << riscv::IRQ_S_EXT));
                vrtlfi_pf_signalreport($sformatf("%s.csr.icache", module_hierarchy), i_ariane.csr_regfile_i.icache_q);
                vrtlfi_pf_signalreport($sformatf("%s.csr.dcache", module_hierarchy), i_ariane.csr_regfile_i.dcache_q);
                vrtlfi_pf_signalreport($sformatf("%s.csr.dcsr", module_hierarchy), i_ariane.csr_regfile_i.dcsr_q);
                vrtlfi_pf_signalreport($sformatf("%s.csr.dpc", module_hierarchy), i_ariane.csr_regfile_i.dpc_q);
                vrtlfi_pf_signalreport($sformatf("%s.csr.dscratch0", module_hierarchy),
                                       i_ariane.csr_regfile_i.dscratch0_q);
                vrtlfi_pf_signalreport($sformatf("%s.csr.dscratch1", module_hierarchy),
                                       i_ariane.csr_regfile_i.dscratch1_q);
                vrtlfi_pf_signalreport($sformatf("%s.csr.mcycle", module_hierarchy), i_ariane.csr_regfile_i.cycle_q);
                vrtlfi_pf_signalreport($sformatf("%s.csr.minstret", module_hierarchy),
                                       i_ariane.csr_regfile_i.instret_q);
                vrtlfi_pf_signalreport($sformatf("%s.csr.mvendorid", module_hierarchy), 64'b0);
                vrtlfi_pf_signalreport($sformatf("%s.csr.marchid", module_hierarchy), ariane_pkg::ARIANE_MARCHID);
                vrtlfi_pf_signalreport($sformatf("%s.csr.mimpid", module_hierarchy), 64'b0);
                vrtlfi_pf_signalreport($sformatf("%s.csr.mhartid", module_hierarchy), hart_id_i);
                vrtlfi_pf_signalreport($sformatf("%s.csr.pmpcfg0", module_hierarchy), sv_read_CSR('h3a0));
                vrtlfi_pf_signalreport($sformatf("%s.csr.pmpcfg2", module_hierarchy), sv_read_CSR('h3a2));
                for (int id = 0; id < 16; id++)
                    vrtlfi_pf_signalreport($sformatf("%s.csr.pmpaddr%0d", module_hierarchy, id),
                                           sv_read_CSR('h3b0 + id));
            end
        end

        // DPI architectural access is used while clocks are stopped. State writes
        // require a freshly reset core; exact RTL checkpoints use Verilator save/restore.
        function longint
            unsigned sv_read_GPR(int id);
            if (id <= 0 || id >= 32)
                return 0;
            return i_ariane.issue_stage_i.i_issue_read_operands.i_ariane_regfile.mem[id];
        endfunction
        export "DPI-C" function sv_read_GPR;
            function void sv_write_GPR
                (int id,
                 longint unsigned data);
                if (id > 0 && id < 32)
                    i_ariane.issue_stage_i.i_issue_read_operands.i_ariane_regfile.mem[id] = data;
            endfunction
            export "DPI-C" function sv_write_GPR;
                function longint
                    unsigned sv_read_FPR(int id);
                    if (id < 0 || id >= 32)
                        return 0;
                    return i_ariane.issue_stage_i.i_issue_read_operands.float_regfile_gen.i_ariane_fp_regfile.mem[id];
                endfunction
                export "DPI-C" function sv_read_FPR;
                    function void sv_write_FPR
                        (int id,
                         longint unsigned data);
                        if (id >= 0 && id < 32)
                            i_ariane.issue_stage_i.i_issue_read_operands.float_regfile_gen.i_ariane_fp_regfile.mem[id] =
                                data;
                    endfunction
                    export "DPI-C" function sv_write_FPR;

                        function longint
                            unsigned sv_read_CSR(int id);
                            case (id)
                            12'h001:
                                return i_ariane.csr_regfile_i.fcsr_q.fflags;
                            12'h002:
                                return i_ariane.csr_regfile_i.fcsr_q.frm;
                            12'h003:
                                return i_ariane.csr_regfile_i.fcsr_q[7 : 0];
                            12'h100:
                                return i_ariane.csr_regfile_i.mstatus_q & ariane_pkg::SMODE_STATUS_READ_MASK;
                            12'h104:
                                return i_ariane.csr_regfile_i.mie_q & i_ariane.csr_regfile_i.mideleg_q;
                            12'h105:
                                return i_ariane.csr_regfile_i.stvec_q;
                            12'h106:
                                return i_ariane.csr_regfile_i.scounteren_q;
                            12'h140:
                                return i_ariane.csr_regfile_i.sscratch_q;
                            12'h141:
                                return i_ariane.csr_regfile_i.sepc_q;
                            12'h142:
                                return i_ariane.csr_regfile_i.scause_q;
                            12'h143:
                                return i_ariane.csr_regfile_i.stval_q;
                            12'h144:
                                return (i_ariane.csr_regfile_i.mip_q | (64'(irq[1]) << riscv::IRQ_S_EXT)) &
                                       i_ariane.csr_regfile_i.mideleg_q;
                            12'h180:
                                return i_ariane.csr_regfile_i.satp_q;
                            12'h300:
                                return i_ariane.csr_regfile_i.mstatus_q;
                            12'h301:
                                return ariane_pkg::ISA_CODE;
                            12'h302:
                                return i_ariane.csr_regfile_i.medeleg_q;
                            12'h303:
                                return i_ariane.csr_regfile_i.mideleg_q;
                            12'h304:
                                return i_ariane.csr_regfile_i.mie_q;
                            12'h305:
                                return i_ariane.csr_regfile_i.mtvec_q;
                            12'h306:
                                return i_ariane.csr_regfile_i.mcounteren_q;
                            12'h340:
                                return i_ariane.csr_regfile_i.mscratch_q;
                            12'h341:
                                return i_ariane.csr_regfile_i.mepc_q;
                            12'h342:
                                return i_ariane.csr_regfile_i.mcause_q;
                            12'h343:
                                return i_ariane.csr_regfile_i.mtval_q;
                            12'h344:
                                return i_ariane.csr_regfile_i.mip_q | (64'(irq[1]) << riscv::IRQ_S_EXT);
                            12'h700:
                                return i_ariane.csr_regfile_i.icache_q;
                            12'h701:
                                return i_ariane.csr_regfile_i.dcache_q;
                            12'h7b0:
                                return i_ariane.csr_regfile_i.dcsr_q;
                            12'h7b1:
                                return i_ariane.csr_regfile_i.dpc_q;
                            12'h7b2:
                                return i_ariane.csr_regfile_i.dscratch0_q;
                            12'h7b3:
                                return i_ariane.csr_regfile_i.dscratch1_q;
                            12'hb00:
                                return i_ariane.csr_regfile_i.cycle_q;
                            12'hb02:
                                return i_ariane.csr_regfile_i.instret_q;
                            12'hf11:
                                return 64'b0;
                            12'hf12:
                                return ariane_pkg::ARIANE_MARCHID;
                            12'hf13:
                                return 64'b0;
                            12'hf14:
                                return hart_id_i;
                            12'hc00:
                                return i_ariane.csr_regfile_i.cycle_q;
                            12'hc02:
                                return i_ariane.csr_regfile_i.instret_q;
                            12'h3a0:
                                return i_ariane.csr_regfile_i.pmpcfg_q[7 : 0];
                            12'h3a2:
                                return i_ariane.csr_regfile_i.pmpcfg_q[15 : 8];
                            default: begin
                                if (id >= 'h3b0 && id < 'h3c0)
                                    return{ 10'b0, i_ariane.csr_regfile_i.pmpaddr_q[id - 'h3b0][riscv::PLEN - 3 : 1],
                                            i_ariane.csr_regfile_i.pmpcfg_q[id - 'h3b0].addr_mode[1] };
                                if (id >= riscv::CSR_ML1_ICACHE_MISS && id <= riscv::CSR_MIF_EMPTY)
                                    return i_ariane.i_perf_counters.perf_counter_q[id];
                                return 0;
                            end
                            endcase
                        endfunction
                        export "DPI-C" function sv_read_CSR;

                            function void sv_write_CSR
                                (int id,
                                 longint unsigned data);
                                case (id)
                                12'h001:
                                    i_ariane.csr_regfile_i.fcsr_q.fflags = data;
                                12'h002:
                                    i_ariane.csr_regfile_i.fcsr_q.frm = data;
                                12'h003:
                                    i_ariane.csr_regfile_i.fcsr_q[7 : 0] = data;
                                12'h100:
                                    i_ariane.csr_regfile_i.mstatus_q = riscv::status_rv_t'(
                                        (i_ariane.csr_regfile_i.mstatus_q & ~ariane_pkg::SMODE_STATUS_READ_MASK) |
                                        (data & ariane_pkg::SMODE_STATUS_READ_MASK));
                                12'h104:
                                    i_ariane.csr_regfile_i.mie_q =
                                        (i_ariane.csr_regfile_i.mie_q & ~i_ariane.csr_regfile_i.mideleg_q) |
                                        (data & i_ariane.csr_regfile_i.mideleg_q);
                                12'h105:
                                    i_ariane.csr_regfile_i.stvec_q = data;
                                12'h106:
                                    i_ariane.csr_regfile_i.scounteren_q = data;
                                12'h140:
                                    i_ariane.csr_regfile_i.sscratch_q = data;
                                12'h141:
                                    i_ariane.csr_regfile_i.sepc_q = data;
                                12'h142:
                                    i_ariane.csr_regfile_i.scause_q = data;
                                12'h143:
                                    i_ariane.csr_regfile_i.stval_q = data;
                                12'h144:
                                    i_ariane.csr_regfile_i.mip_q =
                                        (i_ariane.csr_regfile_i.mip_q & ~i_ariane.csr_regfile_i.mideleg_q) |
                                        (data & i_ariane.csr_regfile_i.mideleg_q);
                                12'h180:
                                    i_ariane.csr_regfile_i.satp_q = riscv::satp_t'(data);
                                12'h300:
                                    i_ariane.csr_regfile_i.mstatus_q = riscv::status_rv_t'(data);
                                12'h302:
                                    i_ariane.csr_regfile_i.medeleg_q = data;
                                12'h303:
                                    i_ariane.csr_regfile_i.mideleg_q = data;
                                12'h304:
                                    i_ariane.csr_regfile_i.mie_q = data;
                                12'h305: begin
                                    i_ariane.csr_regfile_i.mtvec_q = data;
                                    i_ariane.csr_regfile_i.mtvec_rst_load_q = 0;
                                end
                                12'h306:
                                    i_ariane.csr_regfile_i.mcounteren_q = data;
                                12'h340:
                                    i_ariane.csr_regfile_i.mscratch_q = data;
                                12'h341:
                                    i_ariane.csr_regfile_i.mepc_q = data;
                                12'h342:
                                    i_ariane.csr_regfile_i.mcause_q = data;
                                12'h343:
                                    i_ariane.csr_regfile_i.mtval_q = data;
                                12'h344:
                                    i_ariane.csr_regfile_i.mip_q = data;
                                12'h700:
                                    i_ariane.csr_regfile_i.icache_q = data;
                                12'h701:
                                    i_ariane.csr_regfile_i.dcache_q = data;
                                12'h7b0:
                                    i_ariane.csr_regfile_i.dcsr_q = riscv::dcsr_t'(data[31 : 0]);
                                12'h7b1:
                                    i_ariane.csr_regfile_i.dpc_q = data;
                                12'h7b2:
                                    i_ariane.csr_regfile_i.dscratch0_q = data;
                                12'h7b3:
                                    i_ariane.csr_regfile_i.dscratch1_q = data;
                                12'hb00:
                                    i_ariane.csr_regfile_i.cycle_q = data;
                                12'hb02:
                                    i_ariane.csr_regfile_i.instret_q = data;
                                12'h3a0:
                                    for (int n = 0; n < 8; n++)
                                        i_ariane.csr_regfile_i.pmpcfg_q[n] = riscv::pmpcfg_t'(data[n * 8 +: 8]);
                                12'h3a2:
                                    for (int n = 0; n < 8; n++)
                                        i_ariane.csr_regfile_i.pmpcfg_q[n + 8] = riscv::pmpcfg_t'(data[n * 8 +: 8]);
                                default: begin
                                    if (id >= 'h3b0 && id < 'h3c0)
                                        i_ariane.csr_regfile_i.pmpaddr_q[id - 'h3b0] = data;
                                    if (id >= riscv::CSR_ML1_ICACHE_MISS && id <= riscv::CSR_MIF_EMPTY)
                                        i_ariane.i_perf_counters.perf_counter_q[id] = data;
                                end
                                endcase
                            endfunction
                            export "DPI-C" function sv_write_CSR;

                                function longint
                                    unsigned sv_read_PRIV();
                                    return i_ariane.csr_regfile_i.priv_lvl_q;
                                endfunction
                                export "DPI-C" function sv_read_PRIV;
                                    function void sv_write_PRIV
                                        (longint unsigned level);
                                        i_ariane.csr_regfile_i.priv_lvl_q = riscv::priv_lvl_t'(level[1 : 0]);
                                        i_ariane.csr_regfile_i.en_ld_st_translation_q =
                                            (i_ariane.csr_regfile_i.satp_q.mode == riscv::MODE_SV) &&
                                            ((i_ariane.csr_regfile_i.mstatus_q.mprv
                                                  ? i_ariane.csr_regfile_i.mstatus_q.mpp
                                                  : riscv::priv_lvl_t'(level[1 : 0])) != riscv::PRIV_LVL_M);
                                    endfunction
                                    export "DPI-C" function sv_write_PRIV;

                                        function longint
                                            unsigned sv_read_PC();
                                            return retire_pc_q;
                                        endfunction
                                        export "DPI-C" function sv_read_PC;
                                            function void sv_write_PC
                                                (longint unsigned address);
                                                if (!i_ariane.i_frontend.npc_rst_load_q ||
                                                    i_ariane.issue_stage_i.i_scoreboard.issue_cnt_q != 0 ||
                                                    axi_reads_pending_q != 0 || axi_writes_pending_q != 0)
                                                    $fatal(1, { "CVA6 architectural restore requires a freshly reset, ",
                                                                "drained core" });
                                                i_ariane.i_frontend.npc_q = address;
                                                i_ariane.i_frontend.npc_rst_load_q = 0;
                                                retire_pc_q = address;
                                            endfunction
                                            export "DPI-C" function sv_write_PC;

                                                function longint
                                                    unsigned sv_read_QUIESCENT();
                                                    return axi_reads_pending_q == 0 && axi_writes_pending_q == 0 &&
                                                           !arvalid && !awvalid && !wvalid && !rvalid && !bvalid &&
                                                           i_ariane.no_st_pending_commit &&
                                                           i_ariane.issue_stage_i.i_scoreboard.issue_cnt_q == 0;
                                                endfunction
                                                export "DPI-C" function sv_read_QUIESCENT;
                                                endmodule // cva6
