#!/bin/sh
# Build the TETHER Terminal with fm1-base. BASE: an fm1-base checkout with its toolchain (tools/setup_toolchain.sh).
#   ./build.sh            app/build/tether.fwsc
#   ./build.sh --host     the host simulator: app/build/host/tether_host
set -e
cd "$(dirname "$0")"
BASE="${BASE:-../fm1-ctl/base}"
exec "$BASE/.venv/bin/python" "$BASE/tools/build.py" app "$@"
