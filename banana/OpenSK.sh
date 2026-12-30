#!/bin/sh
# BananaOS runs this script with the front end's DRM handles released.
set -eu
base=$(CDPATH= cd -- "$(dirname "$0")" && pwd)
exe=bin/opensk
case "$base" in
    */opensk-banana/.deploying)
        [ "${1:-}" = --check ] || exit 2
        root=${base%/*}
        exe=.deploying/opensk
        ;;
    */opensk-banana) root=$base ;;
    *) root=$base/opensk-banana ;;
esac
cd "$root"
mkdir -p logs saves
check=0
if [ "${1:-}" = --check ]; then
    check=1
else
    if [ -s logs/start.log ] && [ "$(stat -c %s logs/start.log)" -ge 2097152 ]; then
        mv -f logs/start.log logs/previous.log
    fi
    exec >>logs/start.log 2>&1
    date -u
fi
fail() { echo "OpenSK: $*" >&2; exit 2; }
[ "$(uname -m)" = aarch64 ] || fail 'expected AArch64'
[ -c /dev/dri/card0 ] && [ -d /sys/module/panfrost ] || fail 'Panfrost/DRM unavailable'
[ ! -e /run/peel-gpu ] || fail 'GPU already owned'
[ ! -e /run/opensk-banana ] || fail 'another OpenSK instance or stale lock'
[ "$check" -eq 1 ] || [ ! -e .deploying ] || fail 'install in progress'
helper=/data/store/apps/peel3ds/runtime/vulkan.sh
export OSK_ZH=0
if [ -e data/zh-Hans ]; then
    [ -s data/letters.osk ] || fail 'missing Chinese glyphs'
    export OSK_ZH=1
fi
for file in "$exe" "$helper" data/opensk_manifest.txt data/meshes.osk data/textures.osk \
    data/world_tamriel.osk data/records.osk data/scripts.osk data/quest_ai.osk data/chargen.osk \
    data/actors.osk data/anims.osk data/startmenu.oswz data/messagebox.oswz; do
    [ -s "$file" ] || fail "missing $file"
done
# The upstream completeness flag includes optional voice and music packs.
# Validate our required formats and the sizes of the files actually converted.
manifest=data/opensk_manifest.txt
for fmt in 'records 26' 'scripts 3' 'world 3' 'meshes 8' 'ui 9' 'physics 6'; do
    grep -qx "format $fmt" "$manifest" || fail "expected $fmt"
done
if [ "$check" -eq 1 ]; then
    count=0
    while read -r tag name bytes; do
        [ "$tag" = file ] || continue
        case "$name" in *[!a-zA-Z0-9_.-]*|.*|*..*) fail 'unexpected filename in manifest' ;; esac
        case "$name" in *.osk|*.oswf|*.oswz) ;; *) fail "unexpected format $name" ;; esac
        [ -s "data/$name" ] && [ "$(stat -c %s "data/$name")" = "$bytes" ] || fail "check data/$name"
        count=$((count + 1))
    done < "$manifest"
    [ "$count" -gt 0 ] || fail 'empty file list'
    echo "OpenSK: $count files from the upstream manifest checked"
fi
rt=$(sh "$helper" pick) || fail "Vulkan runtime: $rt"
[ -s "$rt/lib/libvulkan.so.1" ] && [ -s "$rt/lib/mali.json" ] || fail 'incomplete Vulkan runtime'
gov=/sys/class/devfreq/fde60000.gpu/governor
before=$(cat "$gov")
if [ "$check" -eq 1 ]; then echo "OpenSK: preflight OK ($before)"; exit 0; fi
work=$(mktemp -d /tmp/opensk.XXXXXX)
child=
finish(){
    trap - EXIT
    trap '' HUP INT TERM
    if [ -n "$child" ]; then
        kill -TERM "$child" 2>/dev/null || true
        wait "$child" || true
    fi
    if [ "$(cat /run/peel-gpu 2>/dev/null || true)" = "$$" ]; then
        sh "$helper" restore || echo "GPU restore failed"
    fi
    rm -f "$work/opensk"
    rmdir "$work"
    if [ "$(cat /run/opensk-banana 2>/dev/null || true)" = "$$" ]; then rm -f /run/opensk-banana; fi
    if [ -d /sys/module/panfrost ] && [ ! -d /sys/module/mali_kbase ] &&
       [ -c /dev/dri/renderD128 ] && [ "$(cat "$gov")" = "$before" ]; then
        echo "OpenSK: restored panfrost $before"
    else
        echo "OpenSK: check GPU state"; exit 3
    fi
}
trap finish EXIT
trap 'exit 143' HUP INT TERM
( set -C; echo "$$" >/run/opensk-banana ) || fail 'OpenSK launch collision'
[ ! -e .deploying ] || fail 'install in progress'
# Optional single run requested from SSH. The profile is data, never shell code.
profile=/run/opensk-banana-benchmark
if [ "$#" -eq 0 ] && [ -f "$profile" ]; then
    mode=$(cat "$profile")
    rm -f "$profile"
    export OSK_MODE=intro OSK_TEST=1 OSK_SECONDS=267 OSK_CAPTURE=0
    export OSK_SERIAL=0 OSK_REFERENCE=0 OSK_VERIFY=0
    case "$mode" in
        material4) export OSK_STAGE=4 OSK_MATERIAL_ORDER=1 ;;
        fixed4) export OSK_STAGE=4 OSK_FIXED_COST=1 ;;
        trial6) export OSK_STAGE=5 OSK_TRIAL6=1 OSK_PROFILE_GPU=1 OSK_SERIAL=1 OSK_SECONDS=240 ;;
        probe6) export OSK_STAGE=5 OSK_OCC_NEON=1 OSK_CORE3=0 OSK_STATIC_OCC=1 OSK_OCC_PROBE=1 OSK_TRIAL6=1 OSK_PROFILE_GPU=1 OSK_SERIAL=1 OSK_SECONDS=240 ;;
        near6) export OSK_STAGE=5 OSK_NEAR_SWITCH=1 ;;
        mask6) export OSK_STAGE=5 OSK_MASK_SHADER=1 ;;
        occ6) export OSK_STAGE=5 OSK_OCC_NEON=1 OSK_CORE3=0 OSK_STATIC_OCC=1 OSK_PROFILE_GPU=1 ;;
        raw7) export OSK_STAGE=6 OSK_TRIAL7=1 OSK_INSPECT=1 OSK_NO_ASTC=1 OSK_SERIAL=1 OSK_PROFILE_GPU=1 OSK_SECONDS=240 ;;
        depth7) export OSK_STAGE=6 OSK_DEPTH_TRIAL=1 OSK_OCC_NEON=1 OSK_CORE3=0 OSK_STATIC_OCC=1 OSK_OCC_PROBE=1 OSK_TRIAL7=1 OSK_SERIAL=1 OSK_PROFILE_GPU=1 OSK_SECONDS=240 ;;
        box7) export OSK_STAGE=7 OSK_NO_DEPTH7=1 OSK_FLIPS=1 ;;
        trial7) export OSK_STAGE=6 OSK_TRIAL7=1 OSK_INSPECT=1 OSK_SERIAL=1 OSK_PROFILE_GPU=1 OSK_SECONDS=240 ;;
        seen7) export OSK_STAGE=7 OSK_FLIPS=1 OSK_FEEDBACK=1 ;;
        rest7) export OSK_STAGE=7 OSK_FLIPS=1 OSK_FEEDBACK=1 OSK_REST7=1 ;;
        guard7) export OSK_STAGE=7 OSK_SERIAL=1 OSK_VERIFY=1 OSK_FEEDBACK=1 ;;
        pace8) export OSK_STAGE=8 OSK_FLIPS=1 ;;
        pace7) export OSK_STAGE=7 OSK_FLIPS=1 ;;
        inspect7) export OSK_STAGE=6 OSK_INSPECT=1 OSK_FLIPS=1 OSK_SECONDS=30 ;;
        pace6) export OSK_STAGE=6 OSK_FLIPS=1 ;;
        pose8) export OSK_STAGE=7 OSK_EIGHT=1 OSK_EXTENTS=1 OSK_POSED=1 OSK_TRIAL8=1 OSK_PROFILE_GPU=1 OSK_SERIAL=1 OSK_SECONDS=240 ;;
        extent8) export OSK_STAGE=7 OSK_EIGHT=1 OSK_EXTENTS=1 OSK_TRIAL8=1 OSK_PROFILE_GPU=1 OSK_SERIAL=1 OSK_SECONDS=240 ;;
        runs8) export OSK_STAGE=7 OSK_EIGHT=1 OSK_INSPECT=1 OSK_SECTIONS=1 OSK_TRIAL8=1 OSK_PROFILE_GPU=1 OSK_SERIAL=1 OSK_SECONDS=240 ;;
        matrix8) export OSK_STAGE=7 OSK_EIGHT=1 OSK_MATRIX=1 OSK_PROFILE_GPU=1 OSK_SERIAL=1 OSK_SECONDS=240 ;;
        matrix7) export OSK_STAGE=6 OSK_MATRIX=1 OSK_SEVEN=1 OSK_PROFILE_GPU=1 OSK_SERIAL=1 OSK_SECONDS=240 ;;
        matrix6) export OSK_STAGE=5 OSK_MATRIX=1 OSK_PROFILE_GPU=1 OSK_SERIAL=1 OSK_SECONDS=240 ;;
        matrix) export OSK_STAGE=4 OSK_MATRIX=1 OSK_PROFILE_GPU=1 OSK_SERIAL=1 OSK_SECONDS=240 ;;
        profile4) export OSK_STAGE=4 OSK_PROFILE_GPU=1 ;;
        stage[012345678]) export OSK_STAGE=${mode#stage} ;;
        check[12345678]) export OSK_STAGE=${mode#check} OSK_SERIAL=1 OSK_VERIFY=1 ;;
        rgba) export OSK_STAGE=3 OSK_NO_ASTC=1 ;;
        far) export OSK_STAGE=3 OSK_FULL_DISTANCE=1 ;;
        serial) export OSK_STAGE=0 OSK_SERIAL=1 ;;
        parallel) export OSK_STAGE=0 ;;
        reference) export OSK_STAGE=0 OSK_REFERENCE=1 ;;
        verify) export OSK_STAGE=0 OSK_SERIAL=1 OSK_VERIFY=1 ;;
        preview) export OSK_SECONDS=90 OSK_CAPTURE=1 ;;
        companion) export OSK_COMPANION=1 OSK_CAPTURE=1 OSK_SECONDS=180 ;;
        chart) export OSK_COMPANION=1 OSK_CAPTURE=1 OSK_MODE=title OSK_SECONDS=180 ;;
        test) export OSK_MODE=title ;;
        *) fail 'unknown benchmark mode' ;;
    esac
fi
cp "$exe" "$work/opensk"
chmod 700 "$work/opensk"
export OSK_DATA="$root/data/" LD_LIBRARY_PATH="$rt/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export SDL_AUDIODRIVER=alsa SDL_VIDEODRIVER=dummy SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS=1
export VK_ICD_FILENAMES="$rt/lib/mali.json" VK_DRIVER_FILES="$rt/lib/mali.json"
if [ "${OSK_HEADLESS:-0}" != 1 ]; then
    setsid sh "$helper" watch "$$" </dev/null >/dev/null 2>&1 &
    sh "$helper" load "$rt" "$$"
    [ -c /dev/mali0 ]
    for node in /sys/class/input/event*; do
        case "$(readlink -f "$node/device")" in
            *"${BANANA_TOUCH:-fe5e0000.i2c}"*) export OSK_TOUCH="/dev/input/${node##*/}"; break ;;
        esac
    done
fi
"$work/opensk" "$@" &
child=$!
rc=0
wait "$child" || rc=$?
child=
echo "OpenSK status=$rc"
exit "$rc"
