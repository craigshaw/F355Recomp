"""Run focused Python checks against the maintained source layout."""
import argparse
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
SUITES = {
    'repository': 'tests/repository',
    'recompiler': 'tests/recompiler',
    'discovery': 'tests/recompiler/discovery',
    'flycast': 'tests/flycast',
}

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('suite', choices=(*SUITES, 'all'), default='all', nargs='?')
    parser.add_argument('--pattern', default='test_*.py')
    args = parser.parse_args()
    env = os.environ.copy()
    env['PYTHONPATH'] = os.pathsep.join(str(ROOT/p) for p in
        ('src/recompiler', 'src/recompiler/discovery', 'tools/flycast', 'tools'))
    for name in SUITES if args.suite == 'all' else (args.suite,):
        result = subprocess.run([sys.executable, '-B', '-m', 'unittest', 'discover',
            '-s', str(ROOT/SUITES[name]), '-p', args.pattern, '-v'], cwd=ROOT, env=env)
        if result.returncode:
            return result.returncode
    return 0

if __name__ == '__main__':
    raise SystemExit(main())
