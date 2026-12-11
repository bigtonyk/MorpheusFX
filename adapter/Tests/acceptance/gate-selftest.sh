#!/usr/bin/env bash
# Proves the acceptance gate can fail.
#
# The gate passes on every push, so nothing in it says a failure is possible. This script runs
# two questions with two answers, and exits 1 when either answer is wrong:
#
# 1. No two committed references are the same file. Two configs with one reference under two
#    names both pass, so a copied config that was never re-recorded would pin a sound it does
#    not own without any run going red. The references are the files each manifest names -
#    `name.wav.json` beside `name.wav` - so the inputs are not mistaken for them.
# 2. A config given another sound's reference fails, and fails as a comparison rather than as a
#    missing file or a bad rate. The probe is built in the work directory from committed files,
#    so it never becomes a config the gate itself runs.
#
# usage: gate-selftest.sh <pluginval> <plugin.vst3> <work directory>
#
# The reference half of 2 is the 48 kHz Modern render: the probe plays the render pin's state,
# so a comparison against it must differ by far more than the 1e-6 tolerance.

set -euo pipefail

if [ "$#" -ne 3 ]; then
  echo "usage: $0 <pluginval> <plugin.vst3> <work directory>"
  exit 2
fi

pluginval=$1
plugin=$2
work=$3
here=$(cd "$(dirname "$0")" && pwd)

# 1. Two references that are the same bytes are one reference under two names.
references=()
for manifest in "$here"/*.wav.json; do
  [ -e "$manifest" ] || continue
  references+=("$(basename "${manifest%.json}")")
done
if [ "${#references[@]}" -lt 2 ]; then
  echo "references: ${#references[@]} manifest(s), too few to compare"
  exit 1
fi
for reference in "${references[@]}"; do
  if [ ! -f "$here/$reference" ]; then
    echo "a manifest names a missing reference: $reference"
    exit 1
  fi
done

hashes=$(cd "$here" && sha256sum "${references[@]}" | sort)
duplicates=$(printf '%s\n' "$hashes" | awk '{print $1}' | uniq -d)
if [ -n "$duplicates" ]; then
  echo "two references are the same file:"
  for hash in $duplicates; do
    printf '%s\n' "$hashes" | grep "^$hash" | sed 's/^/  /'
  done
  exit 1
fi
echo "references: ${#references[@]} files, all different"

# 2. A config given another sound's reference must fail the comparison.
rm -rf "$work"
mkdir -p "$work"
cp "$here/morphfx-render-input.wav" "$work/input.wav"
cp "$here/morphfx-render-state.bin" "$work/state.bin"
cp "$here/morphfx-render-modern.wav" "$work/wrong.wav"
cat > "$work/can-fail.json" <<'EOF'
{
  "name": "can-fail",
  "input": { "audio": "input.wav" },
  "state": { "file": "state.bin" },
  "reference": "wrong.wav",
  "sample_rate": 48000,
  "block_size": 512,
  "comparison": { "sample": 1e-6 }
}
EOF

status=0
"$pluginval" test "$work/can-fail.json" --plugin "$plugin" \
  --json-results "$work/report.json" > "$work/log.txt" 2>&1 || status=$?

# Exit 1 is the gate's mismatch code; 0 would mean the wrong reference passed, and any other
# code means pluginval could not run the test, which says nothing about the comparison.
if [ "$status" -ne 1 ]; then
  echo "a wrong reference exited $status, not 1:"
  sed 's/^/  /' "$work/log.txt"
  exit 1
fi
if ! grep -q '"outcome": "failed"' "$work/report.json"; then
  echo "the gate exited 1 for a reason other than the comparison:"
  sed 's/^/  /' "$work/report.json"
  exit 1
fi
echo "a wrong reference: exit 1, comparison failed"
echo "the acceptance gate can fail"
