/* A long thing's mesh, laid along a straight spine in three shapes, blended and laid along the one it has
 * now: hdr/hdr_bent_mesh.h.  For a vertex shader. */
#if defined(INCLUDE_VS)

uniform vec3 u_Shape;			/* how much of each shape */
uniform float u_SpineLength;		/* what it was made for */
uniform vec3 u_Spine[BENT_FRAMES];
uniform vec3 u_Ahead[BENT_FRAMES];
uniform vec3 u_Back[BENT_FRAMES];

in vec3 a_Position, a_Position2, a_Position3;	/* along the spine, 0 to 1, towards its back, to its side */

/* The place; ahead, back and side there, as columns, in FRAME; and before bending, in STRAIGHT. */
vec3 bend(out mat3 frame, out vec3 straight)
{
	vec3 p = u_Shape.x * a_Position + u_Shape.y * a_Position2 + u_Shape.z * a_Position3;
	float s = clamp(p.x, 0.0, 1.0);
	float at = s * float(BENT_FRAMES - 1);
	int i = min(int(at), BENT_FRAMES - 2);
	float f = at - float(i);
	vec3 ahead = normalize(mix(u_Ahead[i], u_Ahead[i + 1], f));
	vec3 back = mix(u_Back[i], u_Back[i + 1], f);

	back = normalize(back - dot(back, ahead) * ahead);
	frame = mat3(ahead, back, cross(ahead, back));
	straight = vec3(p.x * u_SpineLength, p.yz);
	/* What is beyond an end goes straight on. */
	return mix(u_Spine[i], u_Spine[i + 1], f) + frame * vec3((p.x - s) * u_SpineLength, p.yz);
}

#endif
