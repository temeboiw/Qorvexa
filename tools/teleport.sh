#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_DIR="$(cd -- "$SCRIPT_DIR/.." && pwd)"
PIPE="$PROJECT_DIR/.qorvexa-teleport.fifo"

if [[ $# -ne 1 ]]; then
    echo "Usage: ./tools/teleport.sh <altitude>"
    echo "Examples: ./tools/teleport.sh 0.1km"
    echo "          ./tools/teleport.sh 4.4km"
    echo "          ./tools/teleport.sh 250m"
    exit 2
fi

if [[ ! -p "$PIPE" ]]; then
    echo "Qorvexa is not running, or its project teleport pipe is unavailable."
    echo "Start ./build/Qorvexa first, then run this command from another proot shell."
    exit 1
fi

VALUE="$1"
if [[ ! "$VALUE" =~ ^-?[0-9]+([.][0-9]+)?(km|m)?$ ]]; then
    echo "Invalid altitude: $VALUE"
    echo "Use a value such as 0.1km, 4.4km, or 250m."
    exit 2
fi

printf '%s\n' "$VALUE" > "$PIPE"
echo "Teleport requested: $VALUE"
