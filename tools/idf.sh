#!/usr/bin/env bash
set -euo pipefail
project_root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
source "${project_root}/tools/env.sh"
cd "${project_root}"
exec python "${IDF_PATH}/tools/idf.py" -B build/gcc \
    -D SDKCONFIG=build/gcc/sdkconfig -D IDF_TOOLCHAIN=gcc "$@"
