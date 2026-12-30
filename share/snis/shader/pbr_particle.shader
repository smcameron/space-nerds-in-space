/*
	Copyright (C) 2026 ChalkWalk

	This file is part of Spacenerds In Space.

	Spacenerds in Space is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 2 of the License, or
	(at your option) any later version.

	Spacenerds in Space is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with Spacenerds in Space; if not, write to the Free Software
	Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA  02110-1301  USA
*/

/* the HDR renderer's particle animations -- thrust plumes -- as light.
 *
 * The vertex stage is the game's textured-particle.vert: each particle a camera-facing quad
 * carried from its start to its end of flight as the animation runs.  The fragment stage
 * is where it parts from the game's: not tone mapped, as the whole frame is, later, but
 * radiance -- the texture's colour, linear, by the tint and opacity the game gives it, at
 * u_Nits at full, by the frame's exposure -- added to the HDR frame, so the plume is
 * exposed and bloomed with everything else. */

#if defined(INCLUDE_VS)
uniform mat4 u_MVPMatrix;
uniform vec3 u_CameraUpVec;	/* the camera's up and right in the model's space */
uniform vec3 u_CameraRightVec;
uniform float u_Time;		/* 0 to 1, where in its loop */
uniform float u_Radius;		/* half the particle's quad */

in vec4 a_MultiOne;		/* texture u, v; time offset */
in vec3 a_StartPosition;
in vec3 a_StartTintColor;
in vec2 a_StartAPM;		/* additivity, opacity */
in vec3 a_EndPosition;
in vec3 a_EndTintColor;
in vec2 a_EndAPM;

out vec2 v_TexCoord;
out vec4 v_TintColor;

void main()
{
	vec2 uv = a_MultiOne.xy;
	float t = u_Time + a_MultiOne.z;

	if (t > 1.0)
		t -= 1.0;
	v_TexCoord = uv;
	v_TintColor.rgb = mix(a_StartTintColor, a_EndTintColor, t);
	v_TintColor.a = 1.0 - mix(a_StartAPM.x, a_EndAPM.x, t);
	v_TintColor *= mix(a_StartAPM.y, a_EndAPM.y, t);
	vec3 corner = mix(a_StartPosition, a_EndPosition, t) +
		(uv.x - 0.5) * 2.0 * u_Radius * u_CameraRightVec +
		(uv.y - 0.5) * 2.0 * u_Radius * u_CameraUpVec;
	gl_Position = u_MVPMatrix * vec4(corner, 1.0);
}
#endif

#if defined(INCLUDE_FS)
uniform sampler2D u_AlbedoTex;
uniform float u_Nits;		/* the plume's luminance where the texture is full */
uniform float u_Exposure;

in vec2 v_TexCoord;
in vec4 v_TintColor;

out vec4 f_FragColor;

void main()
{
	vec4 t = texture(u_AlbedoTex, v_TexCoord);
#if !defined(TEXTURES_ARE_LINEAR)	/* graph_dev's are: the hardware has decoded them */
	t.rgb = pow(t.rgb, vec3(2.2));
#endif
	vec4 c = v_TintColor * t;

	f_FragColor = vec4(c.rgb * u_Nits * u_Exposure, c.a);
}
#endif
