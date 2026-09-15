#!/usr/bin/env bash
# Both platform entry points use the same hard-float compiler flags and sources.
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
exec python "$ROOT/tools/build_game.py" --opt Os --bake \
  --modes "${1:-normal,reversible,morph,simple,morph_heavy,psy}" \
  --stage "${2:-3}" --mode "${3:-0}"
