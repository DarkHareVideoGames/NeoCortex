#!/usr/bin/env bash
set -euo pipefail

project_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
designer_dir="$project_dir/designer"

if [[ ! -s "$designer_dir/node_modules/konva/konva.min.js" ]]; then
    npm ci --prefix "$designer_dir" --ignore-scripts --no-audit --no-fund
fi
if [[ ! -x "$designer_dir/.venv/bin/python" ]]; then
    python3 -m venv "$designer_dir/.venv"
fi
if ! "$designer_dir/.venv/bin/python" -c 'from PIL import __version__; assert __version__ == "13.0.0"' 2>/dev/null; then
    "$designer_dir/.venv/bin/python" -m pip install -r "$designer_dir/requirements.txt"
fi

exec "$designer_dir/.venv/bin/python" "$designer_dir/server.py" "$@"
