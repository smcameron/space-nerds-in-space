/* The shadow maps' depth, as the game's csm_depth, of a mesh losing detail: each vertex on its way
 * to the one it collapses onto; see mesh_slide.h.  Or, with BENT, of one that bends: pbr_bend.glsl. */
#if defined(INCLUDE_VS)

uniform mat4 u_ShadowMVP;
#ifndef BENT
uniform float u_Slide;

in vec3 a_Position;
in vec3 a_Position2;
#endif

void main()
{
#ifdef BENT
	mat3 frame;
	vec3 straight;

	gl_Position = u_ShadowMVP * vec4(bend(frame, straight), 1.0);
#else
	gl_Position = u_ShadowMVP * vec4(mix(a_Position, a_Position2, u_Slide), 1.0);
#endif
}

#endif

#if defined(INCLUDE_FS)

void main()
{
}

#endif
