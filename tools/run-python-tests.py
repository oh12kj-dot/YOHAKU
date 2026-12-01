"""Run the maintained worker tests using the repository's provisioned packages."""
import argparse
import sys
import unittest
from pathlib import Path

root = Path(__file__).resolve().parents[1]
worker_tools = root / 'apps/ue/Tools'
sys.path[:0] = [str(root / 'local-runtime' / name) for name in ('triposr_packages', 'python_packages')]
sys.path.insert(0, str(worker_tools))

parser = argparse.ArgumentParser()
parser.add_argument('--experimental', action='store_true')
args = parser.parse_args()
experimental = {'test_planar_faces.py'}

if args.experimental:
    suite = unittest.TestLoader().discover(str(root / 'tools'), pattern='test_planar_faces.py')
else:
    suite = unittest.TestSuite()
    for directory in (root / 'tools', worker_tools):
        for path in sorted(directory.glob('test_*.py')):
            if path.name not in experimental:
                suite.addTests(unittest.TestLoader().discover(str(directory), pattern=path.name))

sys.exit(0 if unittest.TextTestRunner(verbosity=2).run(suite).wasSuccessful() else 1)
