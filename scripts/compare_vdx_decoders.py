#!/usr/bin/env python3
"""Compare all RGB/index/palette/audio hashes against a pre-change git revision.

Native builds use only engine decode sources; no Windows renderer is emulated.
The baseline decoder is extracted from its UI translation unit in a temporary
folder. The current build also checks async streaming against eager decode.
"""
import argparse
import difflib
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
p = argparse.ArgumentParser(description=__doc__)
p.add_argument('--baseline', required=True, help='git revision before optimization')
p.add_argument('--assets', type=Path, default=ROOT / 'T7G')
p.add_argument('--limit', type=int, default=0, help='0 checks every VDX')
p.add_argument('--skip-stream', action='store_true', help='compare eager decode only for equivalent native timing work')
p.add_argument('--output', type=Path, default=Path('/tmp/v64tng-vdx-comparison'))
args = p.parse_args()
args.output.mkdir(parents=True, exist_ok=True)
compiler = os.environ.get('CXX', 'g++')

def old(path):
    return subprocess.check_output(['git', 'show', f'{args.baseline}:{path}'], cwd=ROOT, text=True)

with tempfile.TemporaryDirectory(prefix='v64tng-vdx-diff-') as temporary:
    tmp = Path(temporary)
    source = old('src/vdx.cpp')
    helpers = source[source.index('constexpr uint32_t readLE32'):source.index('// RAII guard')]
    start = source.index('/*\n===============================================================================\nFunction Name: parseVDXFile')
    decode = source[start:source.index('\ndouble vdxPlaybackRate', start)]
    (tmp / 'vdx_decode.cpp').write_text(
        '#include "vdx.h"\n#include "lzss.h"\n#include "delta.h"\n#include "console_log.h"\n'
        '#include <algorithm>\n#include <cstring>\n#include <stdexcept>\nnamespace {\n' + helpers + '}\n' + decode)
    for name in ['lzss', 'bitmap', 'delta']:
        (tmp / f'{name}.cpp').write_text(old(f'src/{name}.cpp'))
    common = [str(ROOT / 'tests/vdx_corpus.cpp'), str(ROOT / 'tests/headless_log.cpp'),
              str(ROOT / 'src/gjd.cpp'), str(ROOT / 'src/rl.cpp')]
    for version in ['baseline', 'current']:
        sources = ([str(tmp / f'{name}.cpp') for name in ['vdx_decode', 'lzss', 'bitmap', 'delta']]
                   if version == 'baseline' else
                   [str(ROOT / 'src' / f'{name}.cpp') for name in ['vdx_decode', 'vdx_stream', 'lzss', 'bitmap', 'delta', 'simd_pixels']])
        command = [compiler, '-std=c++23', '-O2', '-pthread', '-I'+str(ROOT / 'include'), *common, *sources,
                   '-o', str(tmp / version)]
        if version == 'baseline' or args.skip_stream: command.insert(1, '-DVDX_BASELINE')
        subprocess.run(command, check=True)
        with (args.output / f'{version}.txt').open('w') as output, (args.output / f'{version}.stats').open('w') as stats:
            result = subprocess.run([str(tmp / version), str(args.assets.resolve()), str(args.limit)], stdout=output, stderr=stats)
        print(version, 'exit', result.returncode, (args.output / f'{version}.stats').read_text().strip(), flush=True)
    before = (args.output / 'baseline.txt').read_text().splitlines(keepends=True)
    after = (args.output / 'current.txt').read_text().splitlines(keepends=True)
    differences = ''.join(difflib.unified_diff(before, after, fromfile='baseline', tofile='current'))
    (args.output / 'diff.txt').write_text(differences)
    if differences:
        print(differences[:10000])
        raise SystemExit('Decoder outputs differ; see ' + str(args.output / 'diff.txt'))
    if any(' ERROR ' in line for line in after):
        raise SystemExit('Hashes match, but both versions rejected some clips; inspect output')
    print(f'PASS: {len(after)} VDX resources match frame, index, palette and audio hashes')
