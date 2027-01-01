#!/usr/bin/env bash
# Download every package in build.zig.zon, retrying when a download fails. Zig keeps the packages it
# already has, so each retry fetches only the missing ones, and none when they are all cached.
set -uo pipefail

for delay in 15 30 60 120 0; do
  zig build --fetch=all && exit 0
  if ((delay)); then
    echo "Fetching dependencies failed; trying again in $delay seconds"
    sleep "$delay"
  fi
done

echo "::error::Could not download the dependencies after 5 attempts"
exit 1
