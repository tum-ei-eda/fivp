#!/bin/bash

set -euo pipefail

usage() {
    cat <<'EOF'
Usage: clear_campaign_hdf5_state.sh [--dry-run] <path/to/campaign.hdf5>

Clears stale HDF5 status flags on a campaign file and its related worker files.
This is useful after a crashed MPI campaign before restarting with --resume.

Files cleared:
- <campaign_dir>/campaign.hdf5
- <campaign_dir>/w_*.hdf5
- <campaign_dir>/dhash.h5
- <campaign_dir>/mro/*.hdf5
EOF
}

if ! command -v h5clear >/dev/null 2>&1; then
    echo "h5clear not found in PATH" >&2
    exit 1
fi

DRY_RUN=0
CAMPAIGN_PATH=""

while [[ $# -gt 0 ]]; do
    case "$1" in
        --dry-run)
            DRY_RUN=1
            shift
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            if [[ -n "${CAMPAIGN_PATH}" ]]; then
                echo "Unexpected extra argument: $1" >&2
                usage >&2
                exit 1
            fi
            CAMPAIGN_PATH="$1"
            shift
            ;;
    esac
done

if [[ -z "${CAMPAIGN_PATH}" ]]; then
    usage >&2
    exit 1
fi

if [[ ! -f "${CAMPAIGN_PATH}" ]]; then
    echo "Campaign file does not exist: ${CAMPAIGN_PATH}" >&2
    exit 1
fi

CAMPAIGN_DIR="$(cd "$(dirname "${CAMPAIGN_PATH}")" && pwd)"
CAMPAIGN_FILE="$(basename "${CAMPAIGN_PATH}")"

declare -a FILES=()
FILES+=("${CAMPAIGN_DIR}/${CAMPAIGN_FILE}")

shopt -s nullglob
for file in "${CAMPAIGN_DIR}"/w_*.hdf5; do
    FILES+=("${file}")
done
for file in "${CAMPAIGN_DIR}"/dhash.h5; do
    FILES+=("${file}")
done
for file in "${CAMPAIGN_DIR}"/mro/*.hdf5; do
    FILES+=("${file}")
done
shopt -u nullglob

if [[ ${#FILES[@]} -eq 0 ]]; then
    echo "No HDF5 files found to clear under ${CAMPAIGN_DIR}" >&2
    exit 1
fi

printf 'Clearing HDF5 state for %s file(s):\n' "${#FILES[@]}"
for file in "${FILES[@]}"; do
    printf '  %s\n' "${file}"
done

if [[ "${DRY_RUN}" -eq 1 ]]; then
    exit 0
fi

for file in "${FILES[@]}"; do
    h5clear -s "${file}"
done

echo "Done. You can now retry run_campaign.py --resume"
