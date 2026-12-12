#!/usr/bin/env bash
# Package engine source, including new files that are not committed yet.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
if [[ $# != 1 ]]; then
    printf 'Usage: %s OUTPUT.txt\n' "$0" >&2
    exit 2
fi
python3 - "$PWD" "$1" <<'PY'
from pathlib import Path
import subprocess
import sys
root = Path(sys.argv[1])
output = Path(sys.argv[2])
files = subprocess.check_output([
    'rg', '--files', 'src', 'include', 'shaders', 'scripts', 'tests', 'docs',
    '-g', '!include/nlohmann/**', '-g', '!include/schellingb/**',
    '-g', '!**/__pycache__/**',
], cwd=root, text=True).splitlines()
allowed = {'.cpp', '.h', '.hpp', '.inl', '.comp', '.hlsl', '.sh', '.py', '.md'}
files = sorted(set(name for name in files if Path(name).suffix in allowed) |
               {'build.sh', 'build_windows_libs.sh', 'resource.h', 'resource.rc'})
with output.open('w', encoding='utf-8') as stream:
    stream.write('v64tng engine source snapshot\nIncludes working-tree source and headers, including uncommitted files.\n')
    for name in files:
        stream.write('\n' + '=' * 72 + '\nFILE: ' + name + '\n' + '=' * 72 + '\n')
        stream.write((root / name).read_text(encoding='utf-8', errors='replace'))
        stream.write('\n')
PY
