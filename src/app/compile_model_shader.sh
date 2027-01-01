#!/bin/sh
# Compiles model.vert and the three versions of model.frag. Run it after changing them, shading.glsl, light_shadow.glsl
# or trace*.glsl in src/renderer.
set -e
cd "$(dirname "$0")"

glslangValidator -V model.vert -o model.vert.spv
python3 convert_spv.py model.vert.spv model.vert.spv.inl

compile() {  # Name, then the options
    name=$1
    shift
    glslangValidator -V "$@" model.frag -o "$name.spv"
    python3 convert_spv.py "$name.spv" "$name.spv.inl"
}

compile model.frag
compile model_traced.frag -DTRACE_SHADOWS
# Ray queries need GLSL 4.60
compile model_traced_hardware.frag --glsl-version 460 --target-env vulkan1.2 -DTRACE_SHADOWS -DTRACE_HARDWARE
