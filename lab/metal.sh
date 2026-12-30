#!/usr/bin/env bash
# Build the Adreno 640 Metal plug-in from pinned sources into the lab.
# The plug-in's code stays outside this checkout. Never contacts a device.
set -euo pipefail
umask 077
repo=$(cd "$(dirname "$0")/.." && pwd -P)
# shellcheck source=lab/sources.env
. "$repo/lab/sources.env"
lab=${CORAL_LAB:-"$HOME/Developer/coral-lab"}
jobs=${JOBS:-6}
fw="$lab/private/apple/24B156"
case ${1:-build} in
    build|test|clean) ;;
    *) echo "Usage: $0 [build|test|clean]" >&2; exit 2 ;;
esac
[[ $(uname -s) == Darwin && $(uname -m) == arm64 ]] || { echo "Expected an arm64 Mac" >&2; exit 1; }
case "$lab" in *" "*) echo "Use a CORAL_LAB path without spaces" >&2; exit 1 ;; esac
llvm=$(brew --prefix llvm)
as=${LLVM_AS:-"$(brew --prefix llvm@21)/bin/llvm-as"}
PATH="$(brew --prefix bison)/bin:$(brew --prefix flex)/bin:$llvm/bin:$(brew --prefix python@3.12)/libexec/bin:$PATH"
# Newer assemblers add a record that the plug-in's reader refuses.
"$as" --version | grep -q 'LLVM version 21\.' || { echo "Install llvm@21 for its llvm-as" >&2; exit 1; }
# The same compiler for everyone, not whichever Command Line Tools are there
xcrun --sdk iphoneos --show-sdk-path > /dev/null 2>&1 ||
    { echo "Select full Xcode with DEVELOPER_DIR" >&2; exit 1; }
sdk="$lab/sdks/iPhoneOS16.5.sdk"
[[ -f $sdk/System/Library/Frameworks/Metal.framework/Metal.tbd ]]
top="$lab/metal"
src="$top/source"
if [[ ${1:-build} == clean ]]; then rm -rf "$top/tree" "$top/host" "$top/deps"; exit 0; fi
mkdir -p "$top" "$lab/logs" "$lab/artifacts"
SDKROOT=$(xcrun --sdk macosx --show-sdk-path)
export SDKROOT
logged() {
    local log="$lab/logs/$1"
    shift
    if ! "$@" > "$log" 2>&1; then tail -30 "$log" >&2; echo "Failed: $log" >&2; return 1; fi
}

if [[ ! -e $src ]]; then
    git init -q "$src"
    git -C "$src" remote add origin "$METAL_URL"
    git -C "$src" fetch -q --no-tags --depth 1 origin "$METAL_SHA"
    git -C "$src" -c advice.detachedHead=false checkout -q --detach "$METAL_SHA"
fi
[[ $(git -C "$src" rev-parse HEAD) == "$METAL_SHA" ]]
git -C "$src" diff --exit-code HEAD --
# A build of the same sources, patches, compiler and scripts is kept.
stamp=$({ echo "$METAL_SHA"; cat "$repo"/patches/metal/*.patch "$repo/lab/metal-requirements.txt" \
              "$repo/lab/metal.sh" "$repo"/tools/metal_{sweep,bundle}.py
          xcrun clang --version; "$as" --version; xcrun -sdk iphoneos metal --version; cat "$repo/tools/metallib_header.py"; } | shasum -a 256 | cut -d' ' -f1)
done="$lab/artifacts/metal"
if [[ ${1:-build} == build && $(cat "$done/stamp" 2>/dev/null || true) == "$stamp" ]]; then
    python3 -B "$repo/tools/metal_bundle.py" "$done/HakiosMetal.bundle" --compare "$done/manifest.json"
    exit 0
fi
if [[ $(cat "$top/tree/.coral" 2>/dev/null || true) != "$stamp" ]]; then
    rm -rf "$top/tree" "$top/host" "$top/deps/build" "$top/deps/host"
    mkdir -p "$top/tree"
    git -C "$src" archive "$METAL_SHA" components/metal/plugin arch/arm64/tools kernel LICENSES |
        tar -x -C "$top/tree"
    for patch in "$repo"/patches/metal/*.patch; do
        (cd "$top/tree" && GIT_CEILING_DIRECTORIES="$top" git apply --whitespace=nowarn "$patch")
    done
    # The two halves of one build: the phone's in tree, the host's tests in
    # host/tree, because the tests write their fixtures into their sources.
    mkdir -p "$top/host"
    cp -Rc "$top/tree" "$top/host/tree"
    echo "$stamp" > "$top/tree/.coral"
fi
plugin="$top/tree/components/metal/plugin"

# The upstream script calls its cross compiler by this name. No local path
# may reach the objects, or two labs would not build the same plug-in.
deps="$top/deps"
mkdir -p "$deps/host/bin" "$deps/build/mesa"
for tool in clang clang++; do
    cat > "$deps/host/bin/xnu-$tool" <<SH
#!/bin/sh
exec "$(xcrun -f $tool)" -ffile-prefix-map="$top/"= "\$@"
SH
    chmod 0755 "$deps/host/bin/xnu-$tool"
done
# Mesa writes some tables in the order of a Python set. Fix the order.
export XNUDEPS="$deps" THEOS=/nonexistent DARWIN_SDK="$sdk" IOS_ARCH=arm64e ZERO_AR_DATE=1 PYTHONHASHSEED=0
if [[ ! -x $deps/build/mesa/venv/bin/meson-ready ]]; then
    python3 -m venv --clear "$deps/build/mesa/venv"
    "$deps/build/mesa/venv/bin/pip" -q --disable-pip-version-check install --require-hashes --no-deps \
        -r "$repo/lab/metal-requirements.txt"
    ln -s python3 "$deps/build/mesa/venv/bin/meson-ready"
fi
logged metal-mesa.log bash "$plugin/tools/mk-mesa.sh"
cross="$deps/build/mesa/build-arm64e"
mesa="$deps/build/mesa/mesa-25.0.7"
archives=()
while read -r file; do archives+=("$file"); done < <(
    awk '/^MESA_ARCHIVE_PATHS *=/ { on=1; next } on { more=/\\$/; gsub(/[ \t\\]/, ""); print; if (!more) exit }' \
        "$plugin/tools/kernels.mk")
[[ ${#archives[@]} == 12 ]]

host_make() {
    local list=("${archives[@]/#/$top/host/mesa/}")
    PATH="$deps/build/mesa/venv/bin:$PATH" make -C "$top/host/tree/components/metal/plugin" "-j$jobs" \
        LLVM_AS="$as" CXX=xnu-clang++ MESA_SRC="$mesa" MESA_BUILD="$top/host/mesa" MESA_LIBS="${list[*]} -lz -lm" \
        HAKIOS_METAL_MESA_LIBS="$top/host/mesa/src/compiler/air/libair.a ${list[*]} -lz -lm" "$@"
}
export PATH="$deps/host/bin:$PATH"

# The same compiler for this Mac, with Mesa's assertions. It runs the tests
# and compiles the phone's shaders in advance.
if [[ ! -f $top/host/mesa/build.ninja ]]; then
    PATH="$deps/build/mesa/venv/bin:$PATH" CC=xnu-clang CXX=xnu-clang++ \
        logged metal-host-setup.log meson setup "$top/host/mesa" "$mesa" --wrap-mode=nofallback --buildtype=debugoptimized \
        -Dplatforms= -Dgallium-drivers=softpipe,freedreno -Dfreedreno-kmds=msm -Dvulkan-drivers= -Dglx=disabled \
        -Degl=disabled -Dgbm=disabled -Dosmesa=true -Dllvm=disabled -Dshared-glapi=enabled -Dgles1=disabled \
        -Dgles2=enabled -Dopengl=true -Dzstd=disabled -Dxmlconfig=disabled -Dexpat=disabled -Dshader-cache=disabled \
        -Dvalgrind=disabled -Dlibunwind=disabled -Dglvnd=disabled -Dvideo-codecs= -Dtools= -Dgallium-vdpau=disabled \
        -Dgallium-va=disabled -Dgallium-xa=disabled -Dlmsensors=disabled -Dbuild-tests=false
fi
PATH="$deps/build/mesa/venv/bin:$PATH" logged metal-host-mesa.log ninja -j"$jobs" -C "$top/host/mesa" \
    src/compiler/air/libair.a "${archives[@]}" src/gallium/drivers/freedreno/{ir3_compiler,air_run}

if [[ ${1:-build} == test ]]; then
    logged metal-tests-layout.log host_make a640-offline
    grep 'FD640 chip 0x06040001' "$lab/logs/metal-tests-layout.log"
    logged metal-tests-profile.log host_make test-profile HAKIOS_METAL_A640=1
    # The full suite holds words and listings of the Adreno 635's compiler.
    logged metal-tests-a635.log host_make test MESA=1
    grep ' tests, ' "$lab/logs/metal-tests-a635.log"
    # The same suite for the A640. Exactly the tests that compare with those
    # words may fail.
    host_make test MESA=1 HAKIOS_METAL_A640=1 > "$lab/logs/metal-tests-a640.log" 2>&1 || true
    grep ' tests, ' "$lab/logs/metal-tests-a640.log"
    diff - <(sed -n 's/^FAIL //p' "$lab/logs/metal-tests-a640.log" | sort) <<'LIST'
a_pointer_phi_into_one_buffer_compiles
a_size_query_after_a_sample_leaves_the_texture_its_class
a_threadgroup_argument_starts_past_the_static_arrays
argument_buffer_members_are_bound_from_the_words_in_their_set
compiler_matches_the_texture_fixtures
compiler_without_mesa_refuses_by_name_and_with_it_matches_the_fixture
LIST
    # CoreAnimation's paths against the real IOSurface and a model of the GPU
    bash "$top/host/tree/components/metal/plugin/plugin/tests/ca-views-test.sh" 2>&1 | tee "$lab/logs/metal-views.log"
    python3 -B "$repo/tests/test_metal_shader.py" "$as" "$top/host/mesa/src/gallium/drivers/freedreno/air_run" \
        "$top/host/tree/components/metal/plugin/tools/kernels/null_phi.ll"
    exit 0
fi

# The driver core and its compiler for the phone.
bundle=/System/Library/Extensions/HakiosMetal.bundle
logged metal-ios.log make -s -C "$plugin" out/ios-a640-mesa/libhakios-metal.a MESA=1 HAKIOS_METAL_A640=1 IOS_ARCH=arm64e SDK="$sdk" \
    IOS_CXX="xnu-clang++ -arch arm64e -isysroot $sdk -miphoneos-version-min=16.5" \
    IOS_AR="llvm-ar --format=darwin rcs"
work=$(mktemp -d "$top/build.XXXXXX")
trap 'rm -rf "$work"' EXIT
new="$work/HakiosMetal.bundle"
mkdir -p "$new/share"
flags=(-arch arm64e -isysroot "$sdk" -miphoneos-version-min=16.5 -O2 -DHAKIOS_METAL_A640=1
       "-DHM_IMAGE_ROOT=\"$bundle\"" -DHM_SHOWN=\"\" -I"$plugin/include" -I"$plugin/plugin")
# The one shader of the plug-in's own. Needs Xcode's Metal Toolchain: xcodebuild -downloadComponent MetalToolchain
(cd "$top/tree/components/metal/plugin/plugin" && xcrun -sdk iphoneos metal -std=ios-metal2.4 -target air64-apple-ios16.5 -O2 -Wall -Werror \
    -c ycbcr.metal -o "$work/ycbcr.air")
xcrun -sdk iphoneos metallib "$work/ycbcr.air" -o "$work/ycbcr.metallib"
python3 -B "$repo/tools/metallib_header.py" "$work/ycbcr.metallib" "$work/ycbcr_metallib.h" ycbcr_metallib
flags+=("-I$work")
for source in HakiosMetalCA.m ca_paths.c; do
    (cd "$top/tree" && xnu-clang "${flags[@]}" -Wno-objc-protocol-property-synthesis -Wno-objc-multiple-method-names \
        -Wno-deprecated-declarations -c "components/metal/plugin/plugin/$source" -o "$work/$source.o")
done
# Metal on Vulkan is not built. The plug-in looks for its hooks weakly.
undefined=()
for hook in open first_problem status formats variant_hook; do
    undefined+=("-Wl,-U,_native_bridge_metal_$hook")
done
xnu-clang -arch arm64e -isysroot "$sdk" -miphoneos-version-min=16.5 -bundle -Wl,-fixup_chains -Wl,-dead_strip \
    -framework Foundation -framework IOKit -framework IOSurface -framework Metal -lobjc \
    -o "$work/linked" "$work/HakiosMetalCA.m.o" "$work/ca_paths.c.o" "$plugin/out/ios-a640-mesa/libhakios-metal.a" \
    "$cross/src/compiler/air/libair.a" "${archives[@]/#/$cross/}" -lz -lc++ "${undefined[@]}"
# This processor has no pointer authentication. Rewrite the instructions
# instead of trapping on each one.
ssl=$(brew --prefix openssl@3)
xcrun --sdk macosx clang -O2 -I"$ssl/include" -L"$ssl/lib" -o "$work/pacstrip" "$top/tree/arch/arm64/tools/pacstrip.c" -lcrypto
codesign --remove-signature "$work/linked"
"$work/pacstrip" macho "$work/linked" "$work/HakiosMetal" > "$lab/logs/metal-pacstrip.log"
"$work/pacstrip" census "$work/HakiosMetal" > "$lab/logs/metal-census.log"
# Neither a rewritable instruction left nor one this processor lacks
[[ $(grep -cE '^ +0  total$' "$lab/logs/metal-census.log") == 2 ]]
# Sign the file alone. Inside its bundle, codesign would add a resource seal.
codesign --sign - --timestamp=none --identifier com.hakios.metal "$work/HakiosMetal"
codesign --verify --strict "$work/HakiosMetal"
mv "$work/HakiosMetal" "$new/HakiosMetal"
cp "$plugin/plugin/HakiosMetal.plist" "$new/Info.plist"
plutil -lint "$new/Info.plist" > /dev/null
if grep -aFq "$lab" "$new/HakiosMetal"; then echo "A local path reached the plug-in" >&2; exit 1; fi

# Compile the shaders of the programs that get Metal now, not on the phone.
# A stage is found by the hash of the compiler that made it.
key=$(strings -a "$new/HakiosMetal" | grep -xE '[0-9a-f]{24}-a640')
[[ $(wc -l <<< "$key") -eq 1 ]]
rm -rf "$top/host/tree/components/metal/plugin/out/host-mesa-a640/sweep"
logged metal-sweep.log host_make sweep MESA=1 HAKIOS_METAL_A640=1 \
    "CXXFLAGS=-O2 -DHAKIOS_METAL_CACHE_BUILD='\"${key%-a640}\"'"
python3 -B "$repo/tools/metal_sweep.py" "$fw/mounted/root" \
    "$top/host/tree/components/metal/plugin/out/host-mesa-a640/sweep" "$work/shaders" --jobs "$jobs" \
    --clients "backboardd,MercuryPosterExtension,PosterBoard,Setup" --cache "$new/share/hakios-metal-cache"
chmod 0755 "$new" "$new/share" "$new/share/hakios-metal-cache" "$new/HakiosMetal"
chmod 0444 "$new/Info.plist" "$new"/share/hakios-metal-cache/*.stage
python3 -B "$repo/tools/metal_bundle.py" "$new" --key "$key" --manifest "$work/manifest.json"
echo "$stamp" > "$work/stamp"
rm -rf "$done.old"
mkdir -p "$work/done"
mv "$new" "$work/manifest.json" "$work/stamp" "$work/shaders/report.json" "$work/done/"
if [[ -e $done ]]; then mv "$done" "$done.old"; fi
mv "$work/done" "$done"
rm -rf "$done.old"
shasum -a 256 "$done/HakiosMetal.bundle/HakiosMetal"
