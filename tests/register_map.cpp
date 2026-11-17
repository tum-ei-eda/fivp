// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Chair of EDA, Technical University of Munich

#include <systemc>
#include <cassert>
#include <cstdint>
#include <iostream>
#include <map>
#include <string>
#include <tuple>
#include <type_traits>
#include <vector>

#if defined(FIVP_TEST_CV32E40P)
// The P header also declares a pipeline-flush routine. Its ISS endpoint is
// irrelevant to register construction; keep that unused endpoint independent of ETISS.
namespace etiss_sc
{
struct CPU
{
    struct Register
    {
        uint64_t read() const { return 0; }
    };
    struct State
    {
        Register reg;
        Register *findName(const char *) { return &reg; }
    } state;
    State *get_core_struct() { return &state; }
    void wake_up_cpu() {}
};
} // namespace etiss_sc
#endif

#include "vp/rmap.h"

// Controlled capture/DPI endpoints exercise the actual core map headers without RTL.
std::map<std::string, uint64_t> vrtlfi::pi::SignalCapture::storage_;
void vrtlfi::pi::SignalCapture::capture(const std::string &name, uint64_t value)
{
    storage_[name] = value;
}
uint64_t &vrtlfi::pi::SignalCapture::retrieve(const std::string &name)
{
    return storage_[name];
}

namespace
{
struct Scope
{
    std::string name;
};
std::map<std::string, Scope> scopes;
Scope *scope = nullptr;
using RegisterKey = std::tuple<std::string, char, int>;
std::map<RegisterKey, uint64_t> dpi_values;
RegisterKey last_write;
uint64_t last_value = 0;
unsigned write_count = 0;
constexpr uint64_t dpi_marker = 0x5500550055005500ULL;

unsigned long dpi_read(char kind, int id)
{
    assert(scope != nullptr);
    return dpi_values.at({ scope->name, kind, id });
}
void dpi_write(char kind, int id, unsigned long value)
{
    assert(scope != nullptr);
    last_write = { scope->name, kind, id };
    last_value = value;
    ++write_count;
}

uint64_t captured_value(const std::string &signal)
{
    uint32_t hash = 2166136261U;
    for (unsigned char c : signal)
        hash = (hash ^ c) * 16777619U;
    return 0x1234567800000000ULL | hash;
}
void seed(const std::string &module, const std::string &signal, char kind, int id, uint64_t value)
{
    vrtlfi::pi::SignalCapture::capture(module + "." + signal, value);
    dpi_values[{ module, kind, id }] = value ^ dpi_marker;
}
uint64_t expected_read(uint64_t captured, char kind, int id)
{
#ifdef FIVP_DPI_REGISTER_READS
    return kind == 'x' && id == 0 ? 0 : captured ^ dpi_marker;
#else
    return captured;
#endif
}

struct ExpectedRegister
{
    int id;
    const char *name;
    const char *signal;
};

template <typename Map>
void check_bank(Map &bank, const std::string &module, char kind, const std::vector<ExpectedRegister> &expected)
{
    assert(bank.size() == expected.size());
    for (const auto &entry : expected)
    {
        auto &reg = bank.at(entry.id);
        using Word = decltype(reg.read());
        const auto value = captured_value(entry.signal);
        seed(module, entry.signal, kind, entry.id, value);
        assert(reg.get_id() == entry.id);
        assert(reg.get_name() == entry.name);
        assert(reg.get_module_name() == module);
        assert(reg.read() == static_cast<Word>(expected_read(value, kind, entry.id)));
#ifndef FIVP_TEST_UQUINTUS
        const Word written = static_cast<Word>(0xfedcba9876543210ULL);
        assert(reg.write(written));
        assert(last_write == RegisterKey(module, kind, entry.id));
        assert(last_value == written);
#endif
    }
}

std::vector<ExpectedRegister> csr_expectations()
{
#if defined(FIVP_TEST_CVA6)
    return { { 1, "CSR1", "csr.fflags" },         { 2, "CSR2", "csr.frm" },
             { 3, "CSR3", "csr.fcsr" },           { 256, "CSR256", "csr.sstatus" },
             { 260, "CSR260", "csr.sie" },        { 261, "CSR261", "csr.stvec" },
             { 262, "CSR262", "csr.scounteren" }, { 320, "CSR320", "csr.sscratch" },
             { 321, "CSR321", "csr.sepc" },       { 322, "CSR322", "csr.scause" },
             { 323, "CSR323", "csr.stval" },      { 324, "CSR324", "csr.sip" },
             { 384, "CSR384", "csr.satp" },       { 768, "CSR768", "csr.mstatus" },
             { 769, "CSR769", "csr.misa" },       { 770, "CSR770", "csr.medeleg" },
             { 771, "CSR771", "csr.mideleg" },    { 772, "CSR772", "csr.mie" },
             { 773, "CSR773", "csr.mtvec" },      { 774, "CSR774", "csr.mcounteren" },
             { 832, "CSR832", "csr.mscratch" },   { 833, "CSR833", "csr.mepc" },
             { 834, "CSR834", "csr.mcause" },     { 835, "CSR835", "csr.mtval" },
             { 836, "CSR836", "csr.mip" },        { 928, "CSR928", "csr.pmpcfg0" },
             { 930, "CSR930", "csr.pmpcfg2" },    { 944, "CSR944", "csr.pmpaddr0" },
             { 945, "CSR945", "csr.pmpaddr1" },   { 946, "CSR946", "csr.pmpaddr2" },
             { 947, "CSR947", "csr.pmpaddr3" },   { 948, "CSR948", "csr.pmpaddr4" },
             { 949, "CSR949", "csr.pmpaddr5" },   { 950, "CSR950", "csr.pmpaddr6" },
             { 951, "CSR951", "csr.pmpaddr7" },   { 952, "CSR952", "csr.pmpaddr8" },
             { 953, "CSR953", "csr.pmpaddr9" },   { 954, "CSR954", "csr.pmpaddr10" },
             { 955, "CSR955", "csr.pmpaddr11" },  { 956, "CSR956", "csr.pmpaddr12" },
             { 957, "CSR957", "csr.pmpaddr13" },  { 958, "CSR958", "csr.pmpaddr14" },
             { 959, "CSR959", "csr.pmpaddr15" },  { 2816, "CSR2816", "csr.mcycle" },
             { 2818, "CSR2818", "csr.minstret" } };
#elif defined(FIVP_TEST_UQUINTUS)
    return { { 0x300, "CSR768", "csr.mstatus" },    { 0x301, "CSR769", "csr.misa" },
             { 0x304, "CSR772", "csr.mie" },        { 0x305, "CSR773", "csr.mtvec" },
             { 0x306, "CSR774", "csr.mcounteren" }, { 0x320, "CSR800", "csr.mcountinhibit" },
             { 0x340, "CSR832", "csr.mscratch" },   { 0x341, "CSR833", "csr.mepc" },
             { 0x342, "CSR834", "csr.mcause" },     { 0x343, "CSR835", "csr.mtval" },
             { 0x344, "CSR836", "csr.mip" },        { 0xb00, "CSR2816", "csr.mcycle" },
             { 0xb80, "CSR2944", "csr.mcycleh" },   { 0xb02, "CSR2818", "csr.minstret" },
             { 0xb82, "CSR2946", "csr.minstreth" }, { 0xc00, "CSR3072", "csr.cycle" },
             { 0xc80, "CSR3200", "csr.cycleh" },    { 0xc02, "CSR3074", "csr.instret" },
             { 0xc82, "CSR3202", "csr.instreth" },  { 0xf14, "CSR3860", "csr.mhartid" } };
#else
    return { { 0x300, "CSR768", "csr.mstatus" }, { 0x301, "CSR769", "X0" },
#if defined(FIVP_TEST_CV32E40P)
             { 0x302, "CSR770", "X0" },          { 0x303, "CSR770", "X0" },
#endif
             { 0x304, "CSR772", "csr.mie" },     { 0x305, "CSR773", "csr.mtvec" },  { 0x340, "CSR832", "csr.mscratch" },
             { 0x341, "CSR833", "csr.mepc" },    { 0x342, "CSR834", "csr.mcause" }, { 0x343, "CSR835", "X0" },
             { 0x344, "CSR836", "csr.mip" } };
#endif
}

template <typename Map>
void check_numbered_bank(Map &bank, const std::string &module, char kind, const char *prefix)
{
    assert(bank.size() == 32);
    for (int id = 0; id < 32; ++id)
    {
        auto &reg = bank.at(id);
        using Word = decltype(reg.read());
        const auto name = prefix + std::to_string(id);
        const auto value = captured_value(name);
        seed(module, name, kind, id, value);
        assert(reg.get_id() == id && reg.get_name() == name && reg.get_module_name() == module);
        assert(reg.read() == static_cast<Word>(expected_read(value, kind, id)));
    }
}
} // namespace

extern "C"
{
    svScope svGetScopeFromName(const char *name)
    {
        return &scopes.emplace(name, Scope{ name }).first->second;
    }
    svScope svSetScope(const svScope selected)
    {
        auto previous = scope;
        scope = static_cast<Scope *>(selected);
        return previous;
    }
    unsigned long sv_read_PC()
    {
        return dpi_read('i', 0);
    }
    unsigned long sv_read_GPR(int id)
    {
        return dpi_read('x', id);
    }
    unsigned long sv_read_CSR(int id)
    {
        return dpi_read('c', id);
    }
    unsigned long sv_read_FPR(int id)
    {
        return dpi_read('f', id);
    }
#if defined(FIVP_TEST_CVA6) || defined(FIVP_TEST_UQUINTUS)
    unsigned long sv_read_PRIV()
    {
        return dpi_read('p', 0);
    }
#endif
    void sv_write_PC(unsigned long value)
    {
        dpi_write('i', 0, value);
    }
    void sv_write_GPR(int id, unsigned long value)
    {
        dpi_write('x', id, value);
    }
    void sv_write_CSR(int id, unsigned long value)
    {
        dpi_write('c', id, value);
    }
    void sv_write_FPR(int id, unsigned long value)
    {
        dpi_write('f', id, value);
    }
#if defined(FIVP_TEST_CVA6) || defined(FIVP_TEST_UQUINTUS)
    void sv_write_PRIV(unsigned long value)
    {
        dpi_write('p', 0, value);
    }
#endif
    void sv_set_id_invalid() {}
    void sv_set_ex_invalid() {}
}

int sc_main(int, char **)
{
    const std::string module = "faulty";
#if defined(FIVP_TEST_CVA6)
    VRTLCoreStruct state(module);
    using Word = uint64_t;
    const std::string pc_signal = "retire.pc";
    check_numbered_bank(state.FPR, module, 'f', "F");
    check_bank(state.PRIV, module, 'p', { { 0, "PRIV", "priv_lvl" } });
#elif defined(FIVP_TEST_UQUINTUS)
    VRTLCoreStruct state(module);
    using Word = uint32_t;
    const std::string pc_signal = "resume.pc";
    assert(state.FPR.empty());
    check_bank(state.PRIV, module, 'p', { { 0, "PRIV", "priv_lvl" } });
#else
    VRTLCoreStruct state(RMap::create_IP_map(module), RMap::create_GPR_map(module), RMap::create_CSR_map(module),
                         RMap::create_signal(module, "id.valid"), RMap::create_signal(module, "id.halt_id"),
                         RMap::create_signal(module, "id.is_decoding"), RMap::create_signal(module, "id.is_illegal"),
                         RMap::create_signal(module, "ex.ready"), RMap::create_signal(module, "ex.valid"),
                         RMap::create_signal(module, "lsu.busy"), RMap::create_signal(module, "lsu.we_ex"),
                         RMap::create_signal(module, "wb.we"), RMap::create_signal(module, "wb.valid"),
                         RMap::create_register(module, "wb.addr"), RMap::create_register(module, "wb.data"),
                         RMap::create_signal(module, "alu.fw.we"), RMap::create_register(module, "alu.fw.addr"),
                         RMap::create_register(module, "alu.fw.data"));
    using Word = uint32_t;
    const std::string pc_signal = "id.pc";
    assert(state.FPR.empty() && state.PRIV.empty());
    auto *base = static_cast<fivp::CPUStructBase *>(&state);
    assert(dynamic_cast<VRTLCoreStruct *>(base) == &state);
    vrtlfi::pi::SignalCapture::capture(module + ".id.valid", 3);
    assert(state.id_valid.read() == 1);
    vrtlfi::pi::SignalCapture::capture(module + ".id.valid", 2);
    assert(state.id_valid.read() == 0);
    vrtlfi::pi::SignalCapture::capture(module + ".wb.data", 0x12345678abcdef01ULL);
    assert(state.wb_fw_data_reg.read() == 0xabcdef01U);
    const auto writes_before_sample = write_count;
    assert(!state.wb_fw_data_reg.write(7));
    assert(write_count == writes_before_sample);
#endif
    static_assert(std::is_same_v<decltype(state.IP.read()), Word>);
    check_numbered_bank(state.GPR, module, 'x', "X");
    check_bank(state.CSR, module, 'c', csr_expectations());
    assert(state.IP.get_name() == "instructionPointer" && state.IP.get_id() == 0);
    seed(module, pc_signal, 'i', 0, 0x12345678a0001000ULL);
    assert(state.IP.read() == static_cast<Word>(expected_read(0x12345678a0001000ULL, 'i', 0)));
#ifndef FIVP_TEST_UQUINTUS
    assert(state.IP.write(static_cast<Word>(0xfedcba9876543210ULL)));
    assert(last_value == static_cast<Word>(0xfedcba9876543210ULL));
    assert(last_write == RegisterKey(module, 'i', 0));
#endif

    // Module selection and live reads must remain independent for faulty/reference cores.
    auto reference = fivp::RefinementMap::create_numbered_map<Word, fivp::RefinementMap::GPR>("reference", "X");
    seed(module, "X1", 'x', 1, 0x1111111122222222ULL);
    seed("reference", "X1", 'x', 1, 0x3333333344444444ULL);
    assert(state.GPR.at(1).read() == static_cast<Word>(expected_read(0x1111111122222222ULL, 'x', 1)));
    assert(reference.at(1).read() == static_cast<Word>(expected_read(0x3333333344444444ULL, 'x', 1)));
#ifndef FIVP_TEST_UQUINTUS
    assert(reference.at(1).write(static_cast<Word>(0x123456789abcdef0ULL)));
    assert(last_write == RegisterKey("reference", 'x', 1));
    assert(last_value == static_cast<Word>(0x123456789abcdef0ULL));
#endif
    std::cout << "Register maps preserve names, paths, widths and backend selection\n";
    return 0;
}
