#!/usr/bin/env bash
set -euo pipefail
project_root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
source "${project_root}/tools/env.sh"
exec python "${project_root}/tools/quality.py" "$@"
