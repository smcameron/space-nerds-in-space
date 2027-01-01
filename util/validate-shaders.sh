#!/bin/bash
#

set -e

GLSLANGVALIDATOR=/usr/bin/glslangValidator

cd "$(dirname "$0")/.."

# The engine prepends GRAVITATIONAL_LENS_HEADER to the skybox shader, so validating it needs
# the same define or its uniform arrays have no size.  Read the count out of graph_dev.h
# rather than repeating it here -- keeping the shader and the C constant from drifting apart
# is the entire reason that header exists.  The other shaders do not use it, but an unused
# define costs nothing and passing it everywhere keeps this script simple.
LENS_DEFINE="-DMAX_GRAVITATIONAL_LENSES=$(sed -n \
    's/^#define MAX_GRAVITATIONAL_LENSES[ \t]\+\([0-9]\+\).*/\1/p' graph_dev.h)"

validate_es_vs() {
    echo "ES VS: $@"
    cat "share/snis/shader-es/filmic.glsl" "$@" | \
        ${GLSLANGVALIDATOR} -l -DINCLUDE_VS ${LENS_DEFINE} --glsl-version 100 --stdin -S vert
}

validate_es_fs() {
    echo "ES FS: $@"
    cat "share/snis/shader-es/filmic.glsl" "$@" | \
        ${GLSLANGVALIDATOR} -l -DINCLUDE_FS ${LENS_DEFINE} --glsl-version 100 \
        "-Pprecision highp float;" --stdin -S frag
}

validate_es_both() {
    validate_es_vs "$@"
    validate_es_fs "$@"
}

validate_gl_vs() {
    echo "GS VS: $@"
    cat "share/snis/shader/filmic.glsl" "$@" | \
        ${GLSLANGVALIDATOR} -l -DINCLUDE_VS ${LENS_DEFINE} --glsl-version 150 --stdin -S vert
}

validate_gl_fs() {
    echo "GS FS: $@"
    cat "share/snis/shader/filmic.glsl" "$@" | \
        ${GLSLANGVALIDATOR} -l -DINCLUDE_FS ${LENS_DEFINE} --glsl-version 150 --stdin -S frag
}

validate_gl_both() {
    validate_gl_vs "$@"
    validate_gl_fs "$@"
}

# now actually validate.
validate_es_both "share/snis/shader-es/alpha_by_normal.shader"
validate_es_fs "share/snis/shader-es/atmosphere.frag"
validate_es_vs "share/snis/shader-es/atmosphere.vert"
validate_es_fs "share/snis/shader-es/color_by_w.frag"
validate_es_vs "share/snis/shader-es/color_by_w.vert"
validate_es_both "share/snis/shader-es/explosion.shader"
validate_es_both "share/snis/shader-es/fs-effect-copy.shader"
validate_es_fs "share/snis/shader-es/line-single-color.frag"
validate_es_vs "share/snis/shader-es/line-single-color.vert"
validate_es_both "share/snis/shader-es/particles.shader"
validate_es_fs "share/snis/shader-es/per_vertex_color.frag"
validate_es_vs "share/snis/shader-es/per_vertex_color.vert"
validate_es_both "share/snis/shader-es/planetary-lightning.shader"
validate_es_both "share/snis/shader-es/planetary-ring-dust.shader"
validate_es_fs "share/snis/shader-es/point_cloud.frag"
validate_es_vs "share/snis/shader-es/point_cloud.vert"
validate_es_both "share/snis/shader-es/shrapnel.shader"
validate_es_fs "share/snis/shader-es/single_color.frag"
validate_es_fs "share/snis/shader-es/single-color-lit-per-pixel.frag"
validate_es_vs "share/snis/shader-es/single-color-lit-per-pixel.vert"
validate_es_fs "share/snis/shader-es/single-color-lit-per-vertex.frag"
validate_es_vs "share/snis/shader-es/single-color-lit-per-vertex.vert"
validate_es_vs "share/snis/shader-es/single_color.vert"
validate_es_vs "share/snis/shader-es/sun.vert"
validate_es_fs "share/snis/shader-es/sun.frag"
validate_es_fs "share/snis/shader-es/skybox.frag"
validate_es_vs "share/snis/shader-es/skybox.vert"
validate_es_both "share/snis/shader-es/smaa-high.shader" "share/snis/shader-es/SMAA.hlsl" "share/snis/shader-es/smaa-blend.shader"
validate_es_both "share/snis/shader-es/smaa-high.shader" "share/snis/shader-es/SMAA.hlsl" "share/snis/shader-es/smaa-edge.shader"
validate_es_both "share/snis/shader-es/smaa-high.shader" "share/snis/shader-es/SMAA.hlsl" "share/snis/shader-es/smaa-neighborhood.shader"
validate_es_both "share/snis/shader-es/textured-and-lit-per-pixel.shader"
validate_es_both "share/snis/shader-es/textured-and-lit-per-vertex.shader"
validate_es_both "share/snis/shader-es/textured-cubemap-and-lit-with-annulus-shadow-per-pixel.shader"
validate_es_both "share/snis/shader-es/textured-cubemap-shield-per-pixel.shader"
validate_es_fs "share/snis/shader-es/textured-particle.frag"
validate_es_vs "share/snis/shader-es/textured-particle.vert"
validate_es_both "share/snis/shader-es/textured.shader"
validate_es_both "share/snis/shader-es/textured-with-sphere-shadow-per-pixel.shader"
validate_es_both "share/snis/shader-es/volume_composite.shader"
validate_es_both "share/snis/shader-es/warp-gate-effect.shader"
validate_es_fs "share/snis/shader-es/wireframe_filled.frag"
validate_es_vs "share/snis/shader-es/wireframe_filled.vert"
validate_es_fs "share/snis/shader-es/wireframe_transparent.frag"
validate_es_fs "share/snis/shader-es/wireframe-transparent-sphere-clip.frag"
validate_es_vs "share/snis/shader-es/wireframe-transparent-sphere-clip.vert"
validate_es_vs "share/snis/shader-es/wireframe_transparent.vert"
validate_es_vs "share/snis/shader-es/exhaust-plume.vert"
validate_es_fs "share/snis/shader-es/exhaust-plume.frag"
validate_es_both "share/snis/shader-es/wreck.shader"

# The HDR renderer's shaders are compiled with their defines first, then the files they share, then
# their own; see hdr_program_load() in hdr/hdr_gl.c.  Usage: validate_hdr "DEFINE ..." file ...
validate_hdr() {
    echo "HDR: $@"
    local defines="#define TEXTURES_ARE_LINEAR 1"
    local d
    for d in $1; do
        defines="$defines"$'\n'"#define ${d/=/ }"
    done
    shift
    local stage
    for stage in VS:vert FS:frag; do
        { echo "$defines"; cd share/snis/shader; cat "$@"; cd ../../..; } | \
            ${GLSLANGVALIDATOR} -l -DINCLUDE_${stage%:*} ${LENS_DEFINE} --glsl-version 150 --stdin -S ${stage#*:}
    done
}

# now actually validate.
validate_gl_both "share/snis/shader/alpha_by_normal.shader"
validate_gl_fs "share/snis/shader/atmosphere.frag"
validate_gl_vs "share/snis/shader/atmosphere.vert"
validate_gl_fs "share/snis/shader/color_by_w.frag"
validate_gl_vs "share/snis/shader/color_by_w.vert"
validate_gl_both "share/snis/shader/explosion.shader"
validate_gl_both "share/snis/shader/fs-effect-copy.shader"
validate_gl_fs "share/snis/shader/line-single-color.frag"
validate_gl_vs "share/snis/shader/line-single-color.vert"
validate_gl_both "share/snis/shader/particles.shader"
validate_gl_fs "share/snis/shader/per_vertex_color.frag"
validate_gl_vs "share/snis/shader/per_vertex_color.vert"
validate_gl_both "share/snis/shader/planetary-lightning.shader"
validate_gl_both "share/snis/shader/planetary-ring-dust.shader"
validate_gl_fs "share/snis/shader/point_cloud.frag"
validate_gl_vs "share/snis/shader/point_cloud.vert"
validate_gl_both "share/snis/shader/shrapnel.shader"
validate_gl_fs "share/snis/shader/single_color.frag"
validate_gl_fs "share/snis/shader/single-color-lit-per-pixel.frag"
validate_gl_vs "share/snis/shader/single-color-lit-per-pixel.vert"
validate_gl_fs "share/snis/shader/single-color-lit-per-vertex.frag"
validate_gl_vs "share/snis/shader/single-color-lit-per-vertex.vert"
validate_gl_vs "share/snis/shader/single_color.vert"
validate_gl_vs "share/snis/shader/sun.vert"
validate_gl_fs "share/snis/shader/sun.frag"
validate_gl_fs "share/snis/shader/skybox.frag"
validate_gl_vs "share/snis/shader/skybox.vert"
validate_gl_both "share/snis/shader/smaa-high.shader" "share/snis/shader/SMAA.hlsl" "share/snis/shader/smaa-blend.shader"
validate_gl_both "share/snis/shader/smaa-high.shader" "share/snis/shader/SMAA.hlsl" "share/snis/shader/smaa-edge.shader"
validate_gl_both "share/snis/shader/smaa-high.shader" "share/snis/shader/SMAA.hlsl" "share/snis/shader/smaa-neighborhood.shader"
validate_gl_both "share/snis/shader/textured-and-lit-per-pixel.shader"
validate_gl_both "share/snis/shader/textured-and-lit-per-vertex.shader"
validate_gl_both "share/snis/shader/textured-cubemap-and-lit-with-annulus-shadow-per-pixel.shader"
validate_gl_both "share/snis/shader/textured-cubemap-shield-per-pixel.shader"
validate_gl_fs "share/snis/shader/textured-particle.frag"
validate_gl_vs "share/snis/shader/textured-particle.vert"
validate_gl_both "share/snis/shader/textured.shader"
validate_gl_both "share/snis/shader/textured-with-sphere-shadow-per-pixel.shader"
validate_gl_both "share/snis/shader/volume_composite.shader"
validate_gl_both "share/snis/shader/warp-gate-effect.shader"
validate_gl_fs "share/snis/shader/wireframe_filled.frag"
validate_gl_vs "share/snis/shader/wireframe_filled.vert"
validate_gl_fs "share/snis/shader/wireframe_transparent.frag"
validate_gl_fs "share/snis/shader/wireframe-transparent-sphere-clip.frag"
validate_gl_vs "share/snis/shader/wireframe-transparent-sphere-clip.vert"
validate_gl_vs "share/snis/shader/wireframe_transparent.vert"
validate_gl_both "share/snis/shader/city.shader"
validate_gl_vs "share/snis/shader/exhaust-plume.vert"
validate_gl_fs "share/snis/shader/exhaust-plume.frag"
validate_gl_both "share/snis/shader/wreck.shader"

HDR_SURFACE="csm.shader pbr_ring_shadow.glsl pbr_sun_transmittance.glsl"
HDR_CSM="USE_CSM=1 MAX_SHADOW_CASCADES=6 SHADOW_MAP_SIZE=2048 CSM_PCF_MAX_RADIUS=3"
HDR_FIRE="pbr_fire.glsl pbr_emission.glsl"
validate_hdr "$HDR_CSM" $HDR_SURFACE pbr_lit.shader
validate_hdr "$HDR_CSM PLANET=1" $HDR_SURFACE pbr_lit.shader
validate_hdr "$HDR_CSM WRECK=1" $HDR_SURFACE pbr_fire.glsl pbr_lit.shader
validate_hdr "$HDR_CSM LOD_FADE=1" $HDR_SURFACE pbr_lit.shader
validate_hdr "$HDR_CSM GLASS=1" $HDR_SURFACE pbr_lit.shader
validate_hdr "$HDR_CSM SLIDE=1" $HDR_SURFACE pbr_lit.shader
validate_hdr "" pbr_slide_depth.shader
validate_hdr "$HDR_CSM BENT=1 BENT_FRAMES=48" $HDR_SURFACE pbr_bend.glsl pbr_lit.shader
validate_hdr "BENT=1 BENT_FRAMES=48" pbr_bend.glsl pbr_slide_depth.shader
validate_hdr "" pbr_sky.shader
validate_hdr "" pbr_resolve.shader
validate_hdr "" pbr_ring_shadow.glsl pbr_atmosphere.shader
validate_hdr "" pbr_black_hole.shader
validate_hdr "" pbr_sun_transmittance.glsl pbr_clouds.shader
validate_hdr "" pbr_ring.shader
validate_hdr "" pbr_jet.shader
validate_hdr "" pbr_tractor.shader
validate_hdr "" pbr_gate.shader
validate_hdr "MAX_PANELS=512 MAX_HITS=12 MAX_MOVED=128" pbr_shield.shader
validate_hdr "" pbr_particle.shader
validate_hdr "" pbr_line.shader
validate_hdr "" pbr_meter.shader
for effect in SPRITE SHIELD RIM LIGHTNING WARPGATE CITY BY_NORMAL; do
    validate_hdr "$effect=1" pbr_effect.shader
done
for step in PREFILTER IRRADIANCE BRDF_LUT; do
    validate_hdr "$step" pbr_ibl.shader
done
for step in DOWNSAMPLE UPSAMPLE SUN; do
    validate_hdr "$step" pbr_bloom.shader
done
validate_hdr "NO_FIRE=1" pbr_emission.glsl planetary-ring-dust.shader
for fire in shrapnel particles explosion; do
    validate_hdr "" $HDR_FIRE $fire.shader
done
