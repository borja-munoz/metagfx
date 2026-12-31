#!/bin/sh
# Renders scenes with the application and compares them with the approved images in tests/images.
#   tests/image_tests.sh <folder with the programs> <backend> [output folder]
# To approve new images, look at the ones in the output folder and copy them to tests/images.
root=$(cd "$(dirname "$0")/.." && pwd)
bin=$(cd "$1" && pwd)
backend=$2
output=${3:-image_tests}
mkdir -p "$output"
failed=0

check() {  # Name, scene, then the options
    name=$1
    scene=$2
    shift 2
    echo "$name"
    if ! "$bin/MetaGFX" --backend "$backend" --size 640x480 --scene "$root/assets/scenes/$scene" "$@" \
            --screenshot "$output/$name.png" > "$output/$name.log" 2>&1; then
        tail -n 30 "$output/$name.log"
        echo "FAILED: could not render"
        failed=1
    elif ! "$bin/metagfx_compare_images" "$root/tests/images/$name.png" "$output/$name.png"; then
        failed=1
    fi
}

check cornell_box_traced cornell-box/scene-v4.pbrt --shadows traced --rays 16
check subdivision_maps milestone53-subdiv.pbrt --shadows maps
check subdivision_both milestone53-subdiv.pbrt --shadows both --rays 0
exit $failed
