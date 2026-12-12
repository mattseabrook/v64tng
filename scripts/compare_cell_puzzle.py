#!/usr/bin/env python3
"""Check move order, pruning and RNG parity with a pre-change git revision."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
p = argparse.ArgumentParser(description=__doc__)
p.add_argument('--baseline', required=True)
p.add_argument('--benchmark', action='store_true', help='optimized native build without sanitizer instrumentation')
a = p.parse_args()
with tempfile.TemporaryDirectory(prefix='v64tng-cell-diff-') as temporary:
    tmp = Path(temporary)
    for name in ['include/cell_puzzle.h', 'src/cell_puzzle.cpp']:
        text = subprocess.check_output(['git', 'show', f'{a.baseline}:{name}'], cwd=root, text=True)
        text = text.replace('CellPuzzle', 'ReferenceCellPuzzle').replace('CELL_PUZZLE_H', 'REFERENCE_CELL_PUZZLE_H').replace('"cell_puzzle.h"', '"reference_cell_puzzle.h"')
        (tmp / ('reference_cell_puzzle' + Path(name).suffix)).write_text(text)
    flags = ['-O2'] if a.benchmark else ['-O1', '-g', '-fsanitize=address,undefined', '-fno-omit-frame-pointer']
    subprocess.run([os.environ.get('CXX', 'g++'), '-std=c++23', *flags,
                    '-I'+str(root / 'include'), '-I'+str(tmp), str(root / 'tests/cell_differential.cpp'),
                    str(root / 'src/cell_puzzle.cpp'), str(tmp / 'reference_cell_puzzle.cpp'), '-o', str(tmp / 'test')], check=True)
    subprocess.run([str(tmp / 'test')], check=True)
