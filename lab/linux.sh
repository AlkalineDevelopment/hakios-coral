#!/usr/bin/env bash
# Local Linux/arm64 builder on Docker Desktop. No host devices or phone tools.
set -euo pipefail
umask 077
cd "$(dirname "$0")/.."
# shellcheck source=lab/sources.env
. lab/sources.env
lab=${CORAL_LAB:-"$HOME/Developer/coral-lab"}
name=${CORAL_CONTAINER:-coral-xnu}
volume=${CORAL_VOLUME:-hakios-coral-lab}
image=${CORAL_IMAGE:-hakios-coral:lab}
mkdir -p "$lab/logs"
case "${1:-}" in
    image) docker build -t "$image" - < lab/Dockerfile ;;
    setup)
        bash lab/common.sh fetch
        if [[ ! -e "$lab/sdks" ]]; then
            git clone --filter=blob:none --sparse --no-checkout "$SDKS_URL" "$lab/sdks"
            git -C "$lab/sdks" sparse-checkout set iPhoneOS16.5.sdk
            git -C "$lab/sdks" switch --detach "$SDKS_SHA"
        fi
        [[ $(git -C "$lab/sdks" rev-parse HEAD) == "$SDKS_SHA" ]]
        git -C "$lab/sdks" diff --quiet HEAD -- iPhoneOS16.5.sdk
        [[ -d "$lab/sdks/iPhoneOS16.5.sdk" ]]
        if ! docker container inspect "$name" >/dev/null 2>&1; then
            docker run -d --name "$name" --platform linux/arm64 -v "$volume:/lab" \
                --mount "type=bind,src=$lab/sdks/iPhoneOS16.5.sdk,dst=/sdk/iPhoneOS16.5.sdk,readonly" \
                -e DARWIN_SDK=/sdk/iPhoneOS16.5.sdk -e JOBS="${JOBS:-5}" "$image" sleep infinity
        fi
        [[ $(docker inspect --format '{{range .Mounts}}{{if eq .Destination "/lab"}}{{.Name}}{{end}}{{end}}' "$name") == "$volume" ]]
        if [[ $(docker inspect --format '{{.State.Running}}' "$name") != true ]]; then docker start "$name"; fi
        docker exec "$name" test -d /sdk/iPhoneOS16.5.sdk
        if ! docker exec "$name" test -e /lab/common; then
            src=${HAKIOS:-"$lab/hakios-dev"}
            # Send only public history reachable from the pinned commit, never the working tree.
            git -C "$src" pack-objects --stdout --revs <<<"$COMMON_SHA" | \
                docker exec -i "$name" sh -ec 'git init -q /lab/common; git -C /lab/common index-pack --stdin'
            docker exec "$name" git -C /lab/common switch --detach "$COMMON_SHA"
        fi
        [[ $(docker exec "$name" git -C /lab/common rev-parse HEAD) == "$COMMON_SHA" ]]
        docker exec "$name" git -C /lab/common diff --exit-code HEAD --
        docker exec "$name" uname -sm
        ;;
    qemu)
        docker cp tests/pmic.inc "$name:/lab/coral-pmic.inc"
        docker cp tests/panel.inc "$name:/lab/coral-panel.inc"
        docker cp tests/touch.inc "$name:/lab/coral-touch.inc"
        docker exec -i "$name" bash -s < lab/qemu-coral.sh | tee "$lab/logs/qemu-coral-build.log"
        ;;
    *) echo "Usage: $0 image|setup|qemu" >&2; exit 2 ;;
esac
