// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Chair of EDA, Technical University of Munich

// Execute the guest with the real ETISS decoder and JIT. Completion is a host
// mailbox write, independent of the instruction/trap behavior under test.
#include <etiss/CPUCore.h>
#include <etiss/ETISS.h>
#include <etiss/Plugin.h>
#include <etiss/SimpleMemSystem.h>

#include <fstream>
#include <vector>

class TestMemory : public etiss::SimpleMemSystem
{
  public:
    bool completed = false;
    std::vector<uint32_t> observations;

    etiss::int32 dwrite(ETISS_CPU *cpu, etiss::uint64 address, etiss::uint8 *data, etiss::uint32 length) override
    {
        if (length == 4 && data && (address == 0x10000000 || address == 0x10000004))
        {
            const uint32_t value =
                uint32_t(data[0]) | (uint32_t(data[1]) << 8) | (uint32_t(data[2]) << 16) | (uint32_t(data[3]) << 24);
            if (address == 0x10000004)
            {
                observations.push_back(value);
                return etiss::RETURNCODE::NOERROR;
            }
            completed = value == 0x600d;
            return etiss::RETURNCODE::CPUFINISHED;
        }
        return etiss::SimpleMemSystem::dwrite(cpu, address, data, length);
    }
};

class ExecutionBound : public etiss::CoroutinePlugin
{
  public:
    unsigned callbacks = 0;
    bool exceeded = false;
    etiss::int32 execute() override
    {
        if (++callbacks > 10000)
        {
            exceeded = true;
            return etiss::RETURNCODE::CPUFINISHED;
        }
        return etiss::RETURNCODE::NOERROR;
    }

  protected:
    std::string _getPluginName() const override { return "FivpRegressionBound"; }
};

int main(int argc, const char **argv)
{
    etiss::Initializer initializer(argc, argv);
    TestMemory memory;
    memory.init_memory();
    auto cpu = etiss::CPUCore::create("RV32IMACFD", "regression");
    if (!cpu)
        return 2;
    cpu->setTimer(false);
    auto start = memory.get_startaddr();
    cpu->reset(&start);
    auto bound = std::make_shared<ExecutionBound>();
    cpu->addPlugin(bound);
    initializer.loadIniJIT(cpu);
    const auto result = cpu->execute(memory);
    const bool finished = memory.completed && !bound->exceeded && result == etiss::RETURNCODE::CPUFINISHED;
    std::ofstream report(etiss::cfg().get<std::string>("fivp.test_result", "result.json"));
    report << "{\"completed\":" << (memory.completed ? "true" : "false")
           << ",\"bound_exceeded\":" << (bound->exceeded ? "true" : "false") << ",\"returncode\":" << result
           << ",\"observations\":[";
    for (size_t i = 0; i < memory.observations.size(); ++i)
        report << (i ? "," : "") << memory.observations[i];
    report << "]}\n";
    return finished && report.good() ? 0 : 1;
}
