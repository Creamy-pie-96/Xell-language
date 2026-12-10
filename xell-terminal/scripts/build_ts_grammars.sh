#!/usr/bin/env bash
set -euo pipefail

# =============================================================================
# build_ts_grammars.sh — Build & install Tree-sitter .so grammars + .scm queries
# =============================================================================
# Usage: ./scripts/build_ts_grammars.sh [cpp python rust ...]
# Outputs:
#   assets/tree-sitter/tree-sitter-<lang>.so
#   assets/tree-sitter/queries/<lang>/highlights.scm
#   assets/tree-sitter/queries/<lang>/folds.scm (if upstream provides one)
# =============================================================================

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT_DIR="${ROOT_DIR}/assets/tree-sitter"
WORK_DIR="${ROOT_DIR}/tmp/ts-grammars-build"

mkdir -p "${OUT_DIR}/queries" "${WORK_DIR}"

LANGS=("$@")
if [ ${#LANGS[@]} -eq 0 ]; then
    LANGS=(cpp python rust)
fi

build_grammar() {
    local lang="$1"
    local repo=""
    local subdir=""

    case "$lang" in
        cpp)    repo="https://github.com/tree-sitter/tree-sitter-cpp.git" ;;
        c)      repo="https://github.com/tree-sitter/tree-sitter-c.git" ;;
        python) repo="https://github.com/tree-sitter/tree-sitter-python.git" ;;
        rust)   repo="https://github.com/tree-sitter/tree-sitter-rust.git" ;;
        go)     repo="https://github.com/tree-sitter/tree-sitter-go.git" ;;
        json)   repo="https://github.com/tree-sitter/tree-sitter-json.git" ;;
        javascript) repo="https://github.com/tree-sitter/tree-sitter-javascript.git" ;;
        typescript) repo="https://github.com/tree-sitter/tree-sitter-typescript.git"; subdir="typescript" ;;
        markdown)   repo="https://github.com/tree-sitter-grammars/tree-sitter-markdown.git"; subdir="tree-sitter-markdown" ;;
        *)
            echo "Unknown grammar: $lang" >&2
            return 1
            ;;
    esac

    local clone_dir="${WORK_DIR}/tree-sitter-${lang}"
    if [ ! -d "${clone_dir}" ]; then
        echo "[ts] Cloning ${repo}..."
        git clone --depth 1 "${repo}" "${clone_dir}"
    fi

    local src_base="${clone_dir}"
    if [ -n "${subdir}" ]; then
        src_base="${clone_dir}/${subdir}"
    fi

    local c_files=("${src_base}/src/parser.c")
    local use_cxx=0
    if [ -f "${src_base}/src/scanner.c" ]; then
        c_files+=("${src_base}/src/scanner.c")
    elif [ -f "${src_base}/src/scanner.cc" ]; then
        use_cxx=1
    fi

    local so_path="${OUT_DIR}/tree-sitter-${lang}.so"
    echo "[ts] Building ${so_path}..."
    if [ "${use_cxx}" -eq 1 ]; then
        cc -O2 -fPIC -I"${src_base}/src" -c "${src_base}/src/parser.c" -o "${WORK_DIR}/${lang}_parser.o"
        c++ -O2 -fPIC -I"${src_base}/src" -c "${src_base}/src/scanner.cc" -o "${WORK_DIR}/${lang}_scanner.o"
        c++ -shared "${WORK_DIR}/${lang}_parser.o" "${WORK_DIR}/${lang}_scanner.o" -o "${so_path}"
    else
        cc -O2 -fPIC -shared -I"${src_base}/src" "${c_files[@]}" -o "${so_path}"
    fi

    local q_out="${OUT_DIR}/queries/${lang}"
    mkdir -p "${q_out}"
    for q in highlights.scm folds.scm indents.scm; do
        if [ -f "${src_base}/queries/${q}" ]; then
            cp -f "${src_base}/queries/${q}" "${q_out}/${q}"
        elif [ -f "${clone_dir}/queries/${q}" ]; then
            cp -f "${clone_dir}/queries/${q}" "${q_out}/${q}"
        fi
    done

    # Resolve "; inherits: c" for C++ highlights
    if [ "${lang}" = "cpp" ] && [ -f "${q_out}/highlights.scm" ]; then
        local c_clone="${WORK_DIR}/tree-sitter-c"
        if [ ! -d "${c_clone}" ]; then
            git clone --depth 1 https://github.com/tree-sitter/tree-sitter-c.git "${c_clone}"
        fi
        if [ -f "${c_clone}/queries/highlights.scm" ] && grep -q "; inherits: c" "${q_out}/highlights.scm"; then
            cat "${c_clone}/queries/highlights.scm" "${q_out}/highlights.scm" > "${q_out}/highlights.scm.tmp"
            mv "${q_out}/highlights.scm.tmp" "${q_out}/highlights.scm"
        fi
    fi

    # Provide sensible default folds.scm if upstream didn't include one
    if [ ! -f "${q_out}/folds.scm" ]; then
        case "${lang}" in
            cpp|c)
                printf '(function_definition) @fold\n(compound_statement) @fold\n(class_specifier) @fold\n(struct_specifier) @fold\n(namespace_definition) @fold\n' > "${q_out}/folds.scm"
                ;;
            python)
                printf '(function_definition) @fold\n(class_definition) @fold\n(if_statement) @fold\n(for_statement) @fold\n(while_statement) @fold\n' > "${q_out}/folds.scm"
                ;;
            rust)
                printf '(function_item) @fold\n(struct_item) @fold\n(enum_item) @fold\n(impl_item) @fold\n(block) @fold\n' > "${q_out}/folds.scm"
                ;;
        esac
    fi

    echo "[ts] Installed ${lang} -> ${so_path}"
}

for lang in "${LANGS[@]}"; do
    build_grammar "${lang}"
done

# Also mirror into build/assets/tree-sitter if build/ exists
if [ -d "${ROOT_DIR}/build/assets" ]; then
    mkdir -p "${ROOT_DIR}/build/assets/tree-sitter"
    cp -r "${OUT_DIR}/." "${ROOT_DIR}/build/assets/tree-sitter/"
    echo "[ts] Synced to build/assets/tree-sitter/"
fi
