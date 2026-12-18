# Source from the project's Bash wrappers; no shell profile changes are needed.
source "$(dirname "${BASH_SOURCE[0]}")/versions.sh"
export IDF_PATH=${OBD2_IDF_PATH:-${HOME}/esp/esp-idf-${OBD2_IDF_VERSION}}
export IDF_TOOLS_PATH=${IDF_TOOLS_PATH:-${HOME}/.espressif}
export IDF_PYTHON_ENV_PATH="${IDF_TOOLS_PATH}/python_env/idf6.1_py3.13_env"

if [[ ! -f "${IDF_PATH}/export.sh" || ! -x "${IDF_PYTHON_ENV_PATH}/bin/python" ]]; then
    echo 'ESP-IDF environment missing; run make setup.' >&2
    exit 1
fi
if [[ $(git -C "${IDF_PATH}" rev-parse HEAD) != "${OBD2_IDF_COMMIT}" ]]; then
    echo 'Incorrect ESP-IDF revision; run make setup.' >&2
    exit 1
fi
export PATH="${IDF_PYTHON_ENV_PATH}/bin:${PATH}"
source "${IDF_PATH}/export.sh" >/dev/null
export OBD2_CLANG_BIN="${IDF_TOOLS_PATH}/tools/esp-clang/${OBD2_CLANG_VERSION}/esp-clang/bin"
if [[ ! -x "${OBD2_CLANG_BIN}/clang-tidy" || ! -x "${OBD2_CLANG_BIN}/clang-format" ]]; then
    echo 'Espressif Clang tools missing; run make setup.' >&2
    exit 1
fi
# Override inherited toolchain choices; quality.py explicitly selects Clang for analysis.
unset IDF_TOOLCHAIN
