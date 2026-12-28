#!/usr/bin/env bash
# Optional local Apple Silicon check. Nothing here runs on the phone.
set -euo pipefail
umask 077
cd "$(dirname "$0")/.."
repo=$PWD
lab=${CORAL_LAB:-"$HOME/Developer/coral-lab"}
src=$lab/xnu-ram
if [[ $(uname -sm) != 'Darwin arm64' || $(sysctl -n hw.optional.arm.FEAT_SHA256 2>/dev/null) != 1 ]]; then
    echo "This check requires an Apple Silicon Mac with SHA256 instructions" >&2
    exit 1
fi
pin=ac9718fb1af618d5ce8678d0dc6e8a58f252216f
[[ $(git -C "$src" rev-parse upstream) == "$pin" ]]
git -C "$src" diff --exit-code --quiet "$pin" -- osfmk/corecrypto osfmk/arm64/corecrypto/sha256_compress_arm64.s EXTERNAL_HEADERS/corecrypto
work=$(mktemp -d "$lab/verify-digest.XXXXXX")
trap 'rm -f "$work"/*.o "$work/check"; rmdir "$work"' EXIT
cd "$work"
cc=(xcrun clang -arch arm64 -O2 -idirafter "$src/EXTERNAL_HEADERS" -I"$src/osfmk/corecrypto")
"${cc[@]}" -c "$src/osfmk/corecrypto"/cc{digest_init,digest_update,digest_final_64be,sha256_initial_state,sha256_ltc_di,sha256_ltc_compress,sha256_K,_clear,_dit}.c
xcrun clang -arch arm64 -march=armv8-a+sha2 -x assembler-with-cpp -DBUILDKERNEL=1 \
    -c "$src/osfmk/arm64/corecrypto/sha256_compress_arm64.s" -o arm64.o
"${cc[@]}" "$repo/tests/dsu_digest.c" ./*.o -o check
./check
