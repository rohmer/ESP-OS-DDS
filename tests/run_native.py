"""Build DDS-XRCE tests without installing tools or contacting an agent by default."""
import argparse
from pathlib import Path
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-dir', type=Path)
    parser.add_argument('--cmake', default='cmake')
    parser.add_argument('--ctest', default='ctest')
    parser.add_argument('--jobs', type=int, default=2)
    parser.add_argument('--sanitizers', action='store_true')
    parser.add_argument('--agent', type=Path)
    parser.add_argument('--agent-library-path', default='')
    args = parser.parse_args()
    if not 1 <= args.jobs <= 64:
        parser.error('--jobs must be 1..64')
    tests = Path(__file__).resolve().parent
    build = (args.build_dir or tests.parents[2] / 'build/dds-native').resolve()
    build.mkdir(parents=True, exist_ok=True)
    configure = [args.cmake, '-S', str(tests / 'native'), '-B', str(build), '-G', 'Ninja',
                 '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_TRY_COMPILE_CONFIGURATION=Release',
                 '-DDDS_SANITIZERS=' + ('ON' if args.sanitizers else 'OFF'),
                 '-DDDS_AGENT_EXECUTABLE=' + (str(args.agent.resolve()) if args.agent else ''),
                 '-DDDS_AGENT_LIBRARY_PATH=' + args.agent_library_path]
    subprocess.run(configure, check=True)
    subprocess.run([args.cmake, '--build', str(build), '--parallel', str(args.jobs)], check=True)
    subprocess.run([args.ctest, '--test-dir', str(build), '--output-on-failure',
                    '--output-junit', str(build/'results.xml')], check=True)


if __name__ == '__main__':
    main()
