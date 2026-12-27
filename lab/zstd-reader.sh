#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Generate the upstream standalone decoder strictly outside the public tree.
set -euo pipefail
umask 077
lab=${CORAL_LAB:-"$HOME/Developer/coral-lab"}
ref="$lab/refs/zstd-1.5.7"
commit=f8745da6ff1ad1e7bab384bd1f9d742439278e99
output=${1:?Supply the private build directory}
[[ -d $output ]]
output=$(cd "$output" && pwd -P)
if [[ ! -d $ref ]]; then
    git clone --depth 1 --branch v1.5.7 --single-branch https://github.com/facebook/zstd.git "$ref"
fi
[[ $(git -C "$ref" rev-parse HEAD) == "$commit" ]]
[[ -z $(git -C "$ref" status --porcelain --untracked-files=all) ]]
cd "$ref/build/single_file_libs"
python3 -B combine.py -r ../../lib -x legacy/zstd_legacy.h \
    -o "$output/coral_zstd_src.h" zstddeclib-in.c
echo "5eb38abe0a7eea13674b312a006df72002d4192f0f0b4d09e6f03fb927a1f3d0  $output/coral_zstd_src.h" | shasum -a 256 -c -
