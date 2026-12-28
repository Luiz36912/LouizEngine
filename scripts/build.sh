#!/usr/bin/env bash
# Uso: scripts/build.sh [debug|release|server] [--run] [--test]
set -euo pipefail
cd "$(dirname "$0")/.."

config=debug run=0 test=0
for arg in "$@"; do
    case "$arg" in
        debug|release|server) config=$arg ;;
        --run) run=1 ;;
        --test) test=1 ;;
        *) echo "opção desconhecida: $arg" >&2; exit 2 ;;
    esac
done

if [[ $config != server ]] && ! command -v slangc >/dev/null && [[ ! -x ${VULKAN_SDK:-}/bin/slangc ]]; then
    echo "Vulkan SDK não encontrado: rode 'source <pasta do SDK>/setup-env.sh' antes." >&2
    exit 1
fi

cmake --preset "$config"
cmake --build --preset "$config"
if (( test )); then ctest --preset "$config"; fi
if (( run )); then
    if [[ $config == server ]]; then exec "build/$config/bin/server"; fi
    exec "build/$config/bin/client"
fi
