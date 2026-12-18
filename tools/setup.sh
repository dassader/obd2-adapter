#!/usr/bin/env bash
set -euo pipefail

project_root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
source "${project_root}/tools/versions.sh"
sdk_dir=${OBD2_IDF_PATH:-${HOME}/esp/esp-idf-${OBD2_IDF_VERSION}}

if command -v python3.13 >/dev/null 2>&1; then
    setup_python=$(command -v python3.13)
elif [[ -x /opt/homebrew/opt/python@3.13/bin/python3.13 ]]; then
    setup_python=/opt/homebrew/opt/python@3.13/bin/python3.13
else
    echo 'Python 3.13 is required. On macOS: brew install python@3.13 cmake ninja' >&2
    exit 1
fi

for tool in git cmake ninja node npm; do
    command -v "$tool" >/dev/null 2>&1 || { echo "Missing tool: ${tool}" >&2; exit 1; }
done

if [[ ! -d "${sdk_dir}" ]]; then
    mkdir -p "$(dirname "${sdk_dir}")"
    git clone --branch "${OBD2_IDF_VERSION}" --depth 1 --shallow-submodules \
        --recursive https://github.com/espressif/esp-idf.git "${sdk_dir}"
fi
if [[ $(git -C "${sdk_dir}" rev-parse HEAD) != "${OBD2_IDF_COMMIT}" ]]; then
    echo "SDK at ${sdk_dir} does not match ${OBD2_IDF_VERSION} (${OBD2_IDF_COMMIT})." >&2
    exit 1
fi
git -C "${sdk_dir}" submodule update --init --recursive --depth 1
"${setup_python}" "${sdk_dir}/tools/idf_tools.py" install --targets=esp32c6
"${setup_python}" "${sdk_dir}/tools/idf_tools.py" install esp-clang
"${setup_python}" "${sdk_dir}/tools/idf_tools.py" install-python-env
echo 'Setup complete. Run make check.'
