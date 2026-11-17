// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Chair of EDA, Technical University of Munich

`default_nettype none
`include "uqu_config.vh"

// Passive FIVP boundary around the native core. Bus grants accept
// requests; responses arrive in order and include an acknowledgement for stores.
// RV32IM+Zicsr with M/U privilege, Dadda MAC hardware and optional native SACC.
module uquintus #(
    parameter [31:0] HART_ID = 32'd0,
    parameter ISA_XSACC = 0
) (
    input wire clk_i,
    input wire rst_ni,
    input wire [31:0] boot_addr_i,
    input wire irq_software_i,
    input wire irq_timer_i,
    input wire irq_external_i,
    output wire instr_req_o,
    output wire [31:0] instr_addr_o,
    input wire instr_gnt_i,
    input wire instr_rvalid_i,
    input wire [31:0] instr_rdata_i,
    input wire instr_err_i,
    output wire data_req_o,
    output wire data_we_o,
    output wire [31:0] data_addr_o,
    output wire [31:0] data_wdata_o,
    output wire [3:0] data_be_o,
    input wire data_gnt_i,
    input wire data_rvalid_i,
    input wire [31:0] data_rdata_i,
    input wire data_err_i,
    input wire pipeline_logging_en_i,
    input wire switch_and_tandem_en_i
);
    uqu_core #(
        .HART_ID(HART_ID),
        .ISA_E(0), .ISA_M(1), .ISA_C(0), .ISA_ZFINX(0), .ISA_F(0), .ISA_A(0),
        .ISA_XSACC(ISA_XSACC), .MUA_SACC_THIRD_SOURCE(ISA_XSACC),
        .ISA_UMODE(1), .ISA_ZIFENCEI(0), .ISA_PMP(0),
        .MUA_FORWARDING(1), .MUA_FORWARD_EX_TO_DE(1), .MUA_FORWARD_MEM_TO_DE(1),
        .MUA_FORWARD_MEM_TO_EX(1), .MUA_FORWARD_WB_TO_EX(1),
        .MUA_DE_OPERAND_RETENTION(0),
        .MUA_C_IMPL(`UQU_C_IMPL_DECOMPRESS), .MUA_C_DECOMPRESS_STAGE(`UQU_C_DECOMPRESS_IF),
        .MUA_BRANCH_PREDICTOR(`UQU_BP_NONE), .MUA_BP_ENTRIES(16),
        .MUA_BTB(`UQU_BTB_NONE), .MUA_BTB_ENTRIES(16), .MUA_BTB_IDATA_HWORDS(0),
        .MUA_REGFILE_IMPL(`UQU_RF_FF), .MUA_IF_BUFFER_WORDS(2),
        .MUA_REDIRECT_BYPASS(`UQU_REDIRECT_BYPASS_NONE), .MUA_HARDENED(0),
        .MUA_MUL(`UQU_MUL_DADDA_MAC), .MUA_DIV(`UQU_DIV_ITERATIVE), .MUA_MULDIV_ITERUNROLL(8),
        .MUA_FPU_PIPE_REGS_FMA(2), .MUA_FPU_PIPE_REGS_DIVSQRT(0),
        .MUA_FPU_PIPE_REGS_NONCOMP(0), .MUA_FPU_PIPE_REGS_CONV(1),
        .MUA_FPU_PIPE_CONFIG(`UQU_FPU_PIPE_DISTRIBUTED), .MUA_FPU_DIVSQRT(`UQU_FPU_DIVSQRT_TH32),
        .XIF(0), .XIF_NUM_RS(2), .XIF_DUALWRITE(0), .DEBUG(0)
    ) core_i (
        .clk_i(clk_i), .rst_ni(rst_ni), .boot_addr_i(boot_addr_i),
        .irq_software_i(irq_software_i), .irq_timer_i(irq_timer_i), .irq_external_i(irq_external_i),
        .imem_req_o(instr_req_o), .imem_addr_o(instr_addr_o),
        .imem_gnt_i(instr_gnt_i), .imem_rvalid_i(instr_rvalid_i),
        .imem_rdata_i(instr_rdata_i), .imem_err_i(instr_err_i),
        .dmem_req_o(data_req_o), .dmem_we_o(data_we_o), .dmem_addr_o(data_addr_o),
        .dmem_wdata_o(data_wdata_o), .dmem_be_o(data_be_o),
        .dmem_gnt_i(data_gnt_i), .dmem_rvalid_i(data_rvalid_i),
        .dmem_rdata_i(data_rdata_i), .dmem_err_i(data_err_i),
        // The blocking TLM adapter completes external effects in request order.
        .fence_req_o(), .fence_ack_i(1'b1), .fencei_req_o(), .fencei_ack_i(1'b1),
        .xif_issue_valid_o(), .xif_issue_ready_i(1'b0),
        .xif_issue_instr_o(), .xif_issue_hartid_o(), .xif_issue_id_o(),
        .xif_issue_accept_i(1'b0), .xif_issue_writeback_i(1'b0), .xif_issue_register_read_i(2'b0),
        .xif_register_valid_o(), .xif_register_ready_i(1'b0),
        .xif_register_hartid_o(), .xif_register_id_o(), .xif_register_rs_o(), .xif_register_rs_valid_o(),
        .xif_commit_valid_o(), .xif_commit_hartid_o(), .xif_commit_id_o(), .xif_commit_kill_o(),
        .xif_result_valid_i(1'b0), .xif_result_ready_o(),
        .xif_result_hartid_i(32'd0), .xif_result_id_i(3'd0),
        .xif_result_data_i(32'd0), .xif_result_rd_i(5'd0), .xif_result_we_i(1'b0)
    );

`ifdef VRTLFI
    import "DPI-C" function void vrtlfi_pf_signalreport(input string uid, input longint value);

    // Observe the edge's accepted instructions before nonblocking state updates,
    // matching the existing FIVP wrappers. No instruction or register shadow is
    // maintained, and asynchronous IRQ entry does not invent a retirement.
    always @(posedge clk_i) begin
        vrtlfi_pf_signalreport($sformatf("%m.reset"), !rst_ni);
        vrtlfi_pf_signalreport($sformatf("%m.priv_lvl"), core_i.priv_m_q ? 3 : 0);
        vrtlfi_pf_signalreport($sformatf("%m.wb.pc"), core_i.wb_pc_q);
        vrtlfi_pf_signalreport($sformatf("%m.wb.idata"), core_i.wb_original_q);
        vrtlfi_pf_signalreport($sformatf("%m.wb.valid"), rst_ni && core_i.wb_valid_q);
        vrtlfi_pf_signalreport($sformatf("%m.wb.retire"), rst_ni && core_i.wb_retire);
        vrtlfi_pf_signalreport($sformatf("%m.wb.exception"), rst_ni && core_i.wb_exception_fire);
        vrtlfi_pf_signalreport($sformatf("%m.trap.valid"),
                              rst_ni && (core_i.trap_valid || core_i.wb_exception_fire));
        vrtlfi_pf_signalreport($sformatf("%m.trap.pc"),
                              core_i.trap_valid ? core_i.trap_pc : core_i.wb_pc_q);
        vrtlfi_pf_signalreport($sformatf("%m.trap.cause"),
                              core_i.trap_valid ? {core_i.trap_interrupt, 26'd0, core_i.trap_cause}
                                                : {27'd0, core_i.wb_cause});
        vrtlfi_pf_signalreport($sformatf("%m.trap.tval"),
                              core_i.trap_valid ? core_i.trap_tval : core_i.wb_tval);
        if (pipeline_logging_en_i || switch_and_tandem_en_i) begin
            vrtlfi_pf_signalreport($sformatf("%m.if.pc"), core_i.if_pc);
            vrtlfi_pf_signalreport($sformatf("%m.if.idata"), core_i.if_original);
            vrtlfi_pf_signalreport($sformatf("%m.if.valid"), rst_ni && core_i.if_valid);
            vrtlfi_pf_signalreport($sformatf("%m.id.pc"), core_i.de_pc_q);
            vrtlfi_pf_signalreport($sformatf("%m.id.idata"), core_i.de_original_q);
            vrtlfi_pf_signalreport($sformatf("%m.id.valid"), rst_ni && core_i.de_valid_q);
            vrtlfi_pf_signalreport($sformatf("%m.ex.pc"), core_i.ex_pc_q);
            vrtlfi_pf_signalreport($sformatf("%m.ex.idata"), core_i.ex_original_q);
            vrtlfi_pf_signalreport($sformatf("%m.ex.valid"), rst_ni && core_i.ex_valid_q);
            vrtlfi_pf_signalreport($sformatf("%m.mem.pc"), core_i.mem_pc_q);
            vrtlfi_pf_signalreport($sformatf("%m.mem.idata"), core_i.mem_original_q);
            vrtlfi_pf_signalreport($sformatf("%m.mem.valid"), rst_ni && core_i.mem_valid_q);
        end
    end

    function longint unsigned sv_read_GPR(input int id);
        if (id < 0 || id >= 32) begin
            $fatal(1, "Uquintus GPR index out of range: %0d", id);
            return 0;
        end
        return {32'd0, core_i.u_gpr.regs[id]};
    endfunction
    export "DPI-C" function sv_read_GPR;

    function longint unsigned sv_read_PC();
        return {32'd0, core_i.resume_pc_q};
    endfunction
    export "DPI-C" function sv_read_PC;

    function longint unsigned sv_read_PRIV();
        return core_i.priv_m_q ? 64'd3 : 64'd0;
    endfunction
    export "DPI-C" function sv_read_PRIV;

    // Read the core's implemented architectural state directly. Packed CSR
    // representations use the same output wires as the native CSR read path.
    function longint unsigned sv_read_CSR(input int id);
        case (id)
            'h300: return {32'd0, core_i.mstatus};
            'h301: return {32'd0, core_i.u_wb.u_csregfile.MISA};
            'h304: return {32'd0, core_i.mie};
            'h305: return {32'd0, core_i.mtvec};
            'h306: return {32'd0, core_i.u_wb.u_csregfile.mcounteren};
            'h30a, 'h310, 'h31a: return 0;
            'h320: return {32'd0, core_i.u_wb.u_csregfile.mcountinhibit};
            'h340: return {32'd0, core_i.u_wb.u_csregfile.mscratch_q};
            'h341: return {32'd0, core_i.mepc};
            'h342: return {32'd0, core_i.u_wb.u_csregfile.mcause};
            'h343: return {32'd0, core_i.u_wb.u_csregfile.mtval_q};
            'h344: return {32'd0, core_i.mip};
            'hb00, 'hc00: return {32'd0, core_i.u_wb.u_csregfile.mcycle_q[31:0]};
            'hb80, 'hc80: return {32'd0, core_i.u_wb.u_csregfile.mcycle_q[63:32]};
            'hb02, 'hc02: return {32'd0, core_i.u_wb.u_csregfile.minstret_q[31:0]};
            'hb82, 'hc82: return {32'd0, core_i.u_wb.u_csregfile.minstret_q[63:32]};
            'hf11, 'hf12, 'hf13, 'hf15: return 0;
            'hf14: return {32'd0, HART_ID};
            default: begin
                // Disabled PMP and unimplemented HPM registers are mapped zero
                // by the core, rather than providing hidden backing storage.
                if ((id >= 'h3a0 && id <= 'h3a3) || (id >= 'h3b0 && id <= 'h3bf) ||
                    (id >= 'hb03 && id <= 'hb1f) || (id >= 'hb83 && id <= 'hb9f) ||
                    (id >= 'hc03 && id <= 'hc1f) || (id >= 'hc83 && id <= 'hc9f) ||
                    (id >= 'h323 && id <= 'h33f)) return 0;
                $fatal(1, "Unsupported Uquintus CSR read: 0x%0h", id);
                return 0;
            end
        endcase
    endfunction
    export "DPI-C" function sv_read_CSR;

    // The shared refinement-map API references writers even for MODE=rtl.
    // Reject their use explicitly; this backend has no architectural restore.
    function void sv_write_GPR(input int id, input longint unsigned data);
        $fatal(1, "Uquintus architectural writes are unsupported (GPR %0d)", id);
    endfunction
    export "DPI-C" function sv_write_GPR;

    function void sv_write_CSR(input int id, input longint unsigned data);
        $fatal(1, "Uquintus architectural writes are unsupported (CSR 0x%0h)", id);
    endfunction
    export "DPI-C" function sv_write_CSR;

    function void sv_write_PC(input longint unsigned data);
        $fatal(1, "Uquintus architectural writes are unsupported (PC)");
    endfunction
    export "DPI-C" function sv_write_PC;

    function void sv_write_PRIV(input longint unsigned data);
        $fatal(1, "Uquintus architectural writes are unsupported (PRIV)");
    endfunction
    export "DPI-C" function sv_write_PRIV;
`endif
endmodule

`default_nettype wire
