#!/usr/bin/env bash
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
if [ ! -f "$HERE/index.html" ] || [ "$HERE/src/installer.html" -nt "$HERE/index.html" ]; then
  python3 "$HERE/build.py"
fi
exec python3 "$HERE/serve.py" "$@"
