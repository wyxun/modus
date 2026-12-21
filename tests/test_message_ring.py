"""Compile the production message-ring functions with real public types.
Usage: python tests/test_message_ring.py [host C compiler]
"""
from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
compiler = sys.argv[1] if len(sys.argv) > 1 else shutil.which('gcc')
if not compiler:
    raise SystemExit('Pass a host C compiler path as the first argument')
environment = os.environ.copy()
environment['PATH'] = str(Path(compiler).resolve().parent) + os.pathsep + environment.get('PATH', '')
with tempfile.TemporaryDirectory(prefix='modus-message-ring-') as directory:
    cfile = root / 'src/tests/test_mbase.c'
    binary = Path(directory) / 'test.exe'
    subprocess.run([compiler, '-std=c11', '-Wall', '-Wextra', '-Werror',
                    '-O2', '-Wno-deprecated-declarations',
                    '-D__NO_USE_ASSERT', '-D__NO_USE_LOG__',
                    '-I', str(root / 'src'), '-I', str(root / 'lib/plooc'),
                    str(cfile), str(root / 'src/mbase.c'),
                    str(root / 'src/utilities/mlist.c'), '-o', str(binary)],
                   check=True, env=environment)
    subprocess.run([str(binary)], check=True, env=environment)
print('Message ring boundary and preservation checks passed')
