// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Chair of EDA, Technical University of Munich

#include <etiss/ETISS.h>
#include <iostream>

int main(int argc, char **argv)
{
    if (argc < 2)
    {
        std::cerr << "Expected at least one configured ETISS plugin name\n";
        return 1;
    }

    // Plugin names are test expectations, not ETISS command-line arguments.
    etiss::Initializer initializer(1, argv);
    const auto libraries = etiss::listLibraryPrefixes();
    for (int i = 1; i < argc; ++i)
    {
        if (libraries.count(argv[i]) == 0)
        {
            std::cerr << "ETISS did not load configured plugin: " << argv[i] << '\n';
            return 1;
        }
    }
    for (const auto &name : etiss::listCPUArchs())
    {
        if (!etiss::getCPUArch(name))
        {
            std::cerr << "Cannot create ETISS architecture: " << name << '\n';
            return 1;
        }
    }
    for (const auto &name : etiss::listJITs())
    {
        if (!etiss::getJIT(name))
        {
            std::cerr << "Cannot create ETISS JIT: " << name << '\n';
            return 1;
        }
    }
    return 0;
}
