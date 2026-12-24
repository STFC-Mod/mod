#!/usr/bin/env bash
# Syncs assets/translations with the config repository, which holds the translations of every STFC project.
# It sends this repository's English there and brings the translations back.
#
#   scripts/sync-translations.sh           sync both sides
#   scripts/sync-translations.sh --check   only report what a sync would change
#
# The config checkout is ../config, or MODCONFIG_DIR.
set -euo pipefail

cd "$(dirname "$0")/.."
config="${MODCONFIG_DIR:-../config}"
if [[ ! -f "$config/scripts/sync-project-texts.mjs" ]]; then
  echo "No config checkout with scripts/sync-project-texts.mjs at $config. Set MODCONFIG_DIR to its folder." >&2
  exit 1
fi
exec node "$config/scripts/sync-project-texts.mjs" mod assets/translations "$@"
