#!/usr/bin/env bash
# A76 only. No ADB, fastboot, physical disk or network.
set -euo pipefail
umask 077
cd "$(dirname "$0")/.."
lab=${CORAL_LAB:-"$HOME/Developer/coral-lab"}
art="$lab/artifacts"
work="$lab/private/apple/24B156/test"
case ${1:-run} in
    build)
        bash lab/ramkernel.sh vtrace
        bash lab/ios-stage.sh vtrace 24B156 8
        python3 -B tools/trace_disk.py prepare "$work/system.apfs" "$work/vtrace-stage.apfs" "$art/vtrace.img"
        bash lab/arm64.sh vtrace
        ;;
    run)
        out=${2:-"$lab/logs/vtrace-$(date -u +%Y%m%d-%H%M%S)"}
        python3 -B tools/trace_vm.py "$art/vtrace/Image" "$lab/private/google/coral10-fixture.dtb" \
            "$art/vtrace.img" "$work/system.apfs" "$out" --seconds "${3:-5300}"
        ;;
    report)
        python3 -B tools/trace_disk.py report "$work/system.apfs" "${2:?Supply the VM output directory}/disk.trace" \
            --reference "${3:-$art/startup.img}"
        ;;
    *) echo "Usage: $0 build|run [new-directory] [seconds]|report directory [packed-disk]" >&2; exit 2 ;;
esac
