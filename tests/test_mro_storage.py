"""Check disabled checkpoint-diff retention without simulator dependencies."""

import os
from pathlib import Path
import shlex
import shutil
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]


class MroStorage(unittest.TestCase):
    def test_disabled_writer_does_not_accumulate_or_write(self):
        compiler = shlex.split(os.environ.get('CXX', 'c++'))
        if not compiler or not shutil.which(compiler[0]):
            self.skipTest('a C++17 compiler is required')
        source = (ROOT / 'src/common/multilevel/cpu_mux_behavior.cpp').read_text()
        start = source.index('int CpuMultiplexerBehavior::write_diff(')
        end = source.index('\n#endif\nstd::vector<uint64_t> const &'
                           'CpuMultiplexerBehavior::get_injection_cycles', start)
        function = source[start:end]
        legacy_start = source.index('int CpuMultiplexerBehavior::write_mro(')
        legacy_end = source.index('\n#if defined(SYS_DIFF)', legacy_start)
        legacy_function = source[legacy_start:legacy_end]
        declaration = '\n'.join(item[:item.index('\n{')].replace(
            'CpuMultiplexerBehavior::', '') + ';' for item in (legacy_function, function))
        program = r'''
#include <vector>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <new>
static std::size_t allocations = 0;
void *operator new(std::size_t size) {
    ++allocations;
    if (void *pointer = std::malloc(size)) return pointer;
    throw std::bad_alloc();
}
void operator delete(void *pointer) noexcept { std::free(pointer); }
void operator delete(void *pointer, std::size_t) noexcept { std::free(pointer); }
namespace vrtlfi { namespace td { struct UniqueElementTriplet { uint64_t value; }; } }
class CpuMultiplexerBehavior { public:
''' + declaration + '\n};\n' + legacy_function + '\n' + function + r'''
int main() {
    CpuMultiplexerBehavior behavior;
    std::vector<vrtlfi::td::UniqueElementTriplet> rtl(16, {3}), sys(32, {7}), empty;
    const auto before = allocations;
    for (unsigned cycle = 0; cycle != 1000; ++cycle) {
        if (behavior.write_diff(cycle, 1, 2, 0, 3, 4, rtl, sys)) return 1;
        if (behavior.write_diff(cycle, 1, 2, 0, 3, 4, empty, empty)) return 2;
        if (behavior.write_mro(cycle, 1, 2, 0)) return 5;
    }
    if (allocations != before) return 3;
    if (rtl.size() != 16 || sys.size() != 32 || rtl.front().value != 3 || sys.front().value != 7)
        return 4;
    return 0;
}
'''
        # No HDF5/writer declarations are supplied: the actual disabled branch
        # must compile without those dependencies. A residual writer path is a
        # compile failure; retained vector copies fail the allocation counter.
        with tempfile.TemporaryDirectory() as temporary:
            directory = Path(temporary)
            cpp, executable = directory / 'probe.cpp', directory / 'probe'
            cpp.write_text(program)
            result = subprocess.run(compiler + ['-std=c++17', '-DFIVP_NO_MRO_STORAGE',
                                               str(cpp), '-o', str(executable)],
                                    capture_output=True, text=True, timeout=60)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            result = subprocess.run([str(executable)], cwd=directory,
                                    capture_output=True, text=True, timeout=10)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertEqual({path.name for path in directory.iterdir()}, {'probe.cpp', 'probe'})


if __name__ == '__main__':
    unittest.main()
