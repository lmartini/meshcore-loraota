#!/usr/bin/env bash
# Run from the checkout, or place a copy beside MeshCore-git.
set -euo pipefail
export PYTHONDONTWRITEBYTECODE=1
if [[ -n ${MESHCORE_GIT:-} ]]; then
    cd "$MESHCORE_GIT"
elif [[ -f tools/hsm_release.py ]]; then
    :
else
    cd "$(dirname "$0")"
    if [[ ! -f tools/hsm_release.py ]]; then cd MeshCore-git; fi
fi
exec python3 -B tools/hsm_release.py "$@"
