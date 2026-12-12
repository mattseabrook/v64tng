#!/usr/bin/env bash
# Cross-build using the normal build pipeline, preserving the release stamp and
# installing the validation binary under build/validation instead of /mnt/T7G.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
validation_dir="$PWD/build/validation"
mkdir -p "$validation_dir"
validation_script=$(mktemp /tmp/v64tng-build-check.XXXXXX)
trap 'rm -f "$validation_script"' EXIT
python3 - "$PWD" "$validation_dir" "$validation_script" <<'PY'
from pathlib import Path
import shlex
import sys
root, output, script = sys.argv[1:]
source = (Path(root) / 'build.sh').read_text()
changes = {
    'cd "$(dirname "${BASH_SOURCE[0]}")"': 'cd -- ' + shlex.quote(root),
    'TARGET_DIR="/mnt/T7G"': 'TARGET_DIR=' + shlex.quote(output),
    '\nupdate_build_version\n': '\n# Validation preserves the release identity.\n',
}
for before, after in changes.items():
    if source.count(before) != 1:
        raise SystemExit('Build script changed; update validation adapter: ' + before)
    source = source.replace(before, after, 1)
Path(script).write_text(source)
PY
export V64TNG_DEPS_CACHE="${V64TNG_DEPS_CACHE:-$validation_dir/deps}"
if [[ -z "${WINDOWS_LIBS_DIR:-}" && -d /opt/windows-libs ]]; then
    export WINDOWS_LIBS_DIR=/opt/windows-libs
fi
bash "$validation_script" "$@"
