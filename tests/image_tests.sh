#!/bin/sh
# Renders scenes with the application and compares them with the approved images in tests/images.
#   tests/image_tests.sh <folder with the programs> <backend> [output folder]
# Traced images use the compute path. To test both paths, set RAY_TRACING="compute hardware".
# To approve new images, look at the ones in the output folder and copy them to tests/images.
root=$(cd "$(dirname "$0")/.." && pwd)
bin=$(cd "$1" && pwd)
backend=$2
output=${3:-image_tests}
mkdir -p "$output"
failed=0

check() {  # Name of the output, approved image, scene, then the options
    name=$1
    approved=$2
    scene=$3
    shift 3
    echo "$name"
    if ! "$bin/MetaGFX" --backend "$backend" --size 640x480 --scene "$root/assets/scenes/$scene" "$@" \
            --screenshot "$output/$name.png" > "$output/$name.log" 2>&1; then
        tail -n 30 "$output/$name.log"
        echo "FAILED: could not render"
        failed=1
    elif ! "$bin/metagfx_compare_images" "$root/tests/images/$approved.png" "$output/$name.png"; then
        failed=1
    fi
}

check subdivision_maps subdivision_maps milestone53-subdiv.pbrt --shadows maps
for path in ${RAY_TRACING:-compute}; do
    check "cornell_box_traced_$path" cornell_box_traced cornell-box/scene-v4.pbrt \
        --shadows traced --rays 16 --ray-tracing "$path"
    # The ray-traced view has to look like the rasterizer with traced shadows
    check "cornell_box_colors_$path" cornell_box_traced cornell-box/scene-v4.pbrt \
        --view colors --rays 16 --ray-tracing "$path"
    # Has every kind of texture
    check "helmet_colors_$path" helmet_colors ../models/DamagedHelmet.glb \
        --view colors --rays 4 --ray-tracing "$path"
    check "subdivision_both_$path" subdivision_both milestone53-subdiv.pbrt \
        --shadows both --rays 0 --ray-tracing "$path"
done

# Compared with a render from Tungsten. 64 samples leave up to 10% of noise in a block, but hardly any in the average.
check_paths() {  # Name of the output, then the options
    name=$1
    shift
    echo "$name"
    if ! "$bin/MetaGFX" --backend "$backend" --size 512x512 --scene "$root/assets/scenes/cornell-box/scene-v4.pbrt" \
            --path-trace 64 "$@" --screenshot "$output/$name.pfm" > "$output/$name.log" 2>&1; then
        tail -n 30 "$output/$name.log"
        echo "FAILED: could not render"
        failed=1
    elif ! "$bin/metagfx_compare_images" "$root/tests/images/cornell_box_reference.pfm" "$output/$name.pfm" 0.01 0.12; then
        failed=1
    fi
}

check_paths cornell_box_paths_cpu --cpu
for path in ${RAY_TRACING:-compute}; do
    check_paths "cornell_box_paths_$path" --ray-tracing "$path"
    # Both use the same random numbers, so hardly any noise is between them
    if [ -f "$output/cornell_box_paths_$path.pfm" ] && [ -f "$output/cornell_box_paths_cpu.pfm" ] &&
            ! "$bin/metagfx_compare_images" "$output/cornell_box_paths_cpu.pfm" "$output/cornell_box_paths_$path.pfm" 0.001 0.01; then
        failed=1
    fi
done
exit $failed
