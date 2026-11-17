"""Check the Make entry point without simulator dependencies or a C++ compiler."""

import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import textwrap
import unittest


MAKEFILE = Path(__file__).resolve().parents[1] / 'Makefile'
MAKE = shutil.which('gmake') or shutil.which('make')
CMAKE = shutil.which('cmake')


class MakeEntry(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if not MAKE:
            raise unittest.SkipTest('GNU Make is unavailable')
        version = subprocess.run([MAKE, '--version'], capture_output=True,
                                 text=True, check=True, timeout=10)
        if 'GNU Make' not in version.stdout:
            raise unittest.SkipTest('the entry point requires GNU Make')

    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        shutil.copyfile(MAKEFILE, self.root / 'Makefile')
        # Test runs must not inherit the runner's jobserver or CMake settings.
        self.env = {key: value for key, value in os.environ.items()
                    if not key.startswith(('MAKE', 'CMAKE_'))
                    and key not in ('MFLAGS', 'GNUMAKEFLAGS', 'JOBS')}

    def invoke(self, cmake, *arguments):
        result = subprocess.run(
            [MAKE, '--no-print-directory', f'CMAKE={cmake}', 'BUILD_DIR=build',
             f'BENDER={sys.executable}', 'CMAKE_ARGS=', *arguments],
            cwd=self.root, env=self.env, text=True, stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout)
        return result.stdout


class MakeArguments(MakeEntry):
    def setUp(self):
        super().setUp()
        self.calls = self.root / 'calls.jsonl'
        self.cmake = self.root / 'cmake-stub'
        self.cmake.write_text(f'#!{sys.executable}\n' + textwrap.dedent('''\
            import json
            from pathlib import Path
            import sys
            with Path(__file__).with_name('calls.jsonl').open('a') as calls:
                calls.write(json.dumps(sys.argv[1:]) + '\\n')
        '''))
        self.cmake.chmod(0o755)

    def assert_jobs(self, expected, *arguments):
        self.calls.unlink(missing_ok=True)
        self.invoke(self.cmake, *arguments)
        calls = [json.loads(line) for line in self.calls.read_text().splitlines()]
        self.assertEqual(len(calls), 2)
        self.assertEqual(calls[0][0], '-S')
        self.assertEqual(calls[1][0], '--build')
        self.assertEqual(calls[1][calls[1].index('--parallel') + 1], str(expected))

    def test_job_options_and_explicit_override(self):
        for expected, arguments in (
                (2, ()), (1, ('-j1',)), (4, ('-j4',)), (4, ('-j', '4')),
                (6, ('--jobs=6',)), (6, ('--jobs', '6')), (2, ('-j',)),
                (3, ('-j4', 'JOBS=3')), (5, ('JOBS=5',)),
                (2, ('CMAKE_ARGS=-X -j12',)),
                (4, ('-j4', 'CMAKE_ARGS=-X -j12'))):
            with self.subTest(arguments=arguments):
                self.assert_jobs(expected, *arguments)

    def test_local_jobs_override_make_flags(self):
        (self.root / 'config.mk').write_text('JOBS = 5\n')
        self.assert_jobs(5, '-j4')
        self.assert_jobs(3, '-j4', 'JOBS=3')

    def test_dry_run_does_not_execute_cmake(self):
        output = self.invoke(self.cmake, '-n', '-j4')
        self.assertIn('--parallel "4"', output)
        self.assertFalse(self.calls.exists())


@unittest.skipUnless(CMAKE, 'CMake is unavailable')
class MakeParallelBuild(MakeEntry):
    def check_generator(self, generator):
        (self.root / 'CMakeLists.txt').write_text(textwrap.dedent('''\
            cmake_minimum_required(VERSION 3.15)
            project(parallel_probe LANGUAGES NONE)
            foreach(index RANGE 1 ${PROBE_JOBS})
                add_custom_target(job_${index} ALL
                    COMMAND "${PROBE_PYTHON}" "${CMAKE_SOURCE_DIR}/worker.py"
                        "${CMAKE_BINARY_DIR}/arrivals" "${PROBE_JOBS}" "${index}"
                    VERBATIM)
            endforeach()
        '''))
        # Every job waits for all peers to start. A serial or undersized build
        # fails at this barrier, without relying on wall-clock speed thresholds.
        (self.root / 'worker.py').write_text(textwrap.dedent('''\
            from pathlib import Path
            import sys
            import time
            arrivals = Path(sys.argv[1])
            arrivals.mkdir(exist_ok=True)
            (arrivals / sys.argv[3]).touch()
            deadline = time.monotonic() + 10
            while len(list(arrivals.iterdir())) < int(sys.argv[2]):
                if time.monotonic() >= deadline:
                    raise SystemExit('build did not start enough concurrent jobs')
                time.sleep(0.01)
        '''))
        for expected, arguments in ((2, ()), (4, ('-j4',)),
                                    (3, ('-j4', 'JOBS=3'))):
            with self.subTest(generator=generator, jobs=expected):
                self.invoke(CMAKE, *arguments, f'BUILD_DIR=build-{expected}',
                            f'CMAKE_ARGS=-G "{generator}" -DPROBE_JOBS={expected} '
                            f'-DPROBE_PYTHON="{sys.executable}"')
                arrivals = self.root / f'build-{expected}' / 'arrivals'
                self.assertEqual(len(list(arrivals.iterdir())), expected)

    def test_unix_makefiles_run_requested_jobs_concurrently(self):
        self.check_generator('Unix Makefiles')

    @unittest.skipUnless(shutil.which('ninja'), 'Ninja is unavailable')
    def test_ninja_runs_requested_jobs_concurrently(self):
        self.check_generator('Ninja')


if __name__ == '__main__':
    unittest.main()
