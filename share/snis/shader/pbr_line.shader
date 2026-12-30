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

/* Lines and points in one colour, as light, for the HDR renderer. */

#if defined(INCLUDE_VS)
uniform mat4 u_MVP;
in vec3 a_Position;

void main()
{
	gl_Position = u_MVP * vec4(a_Position, 1.0);
}
#endif

#if defined(INCLUDE_FS)
uniform vec4 u_Color;		/* luminance by the frame's exposure, and alpha */
out vec4 f_FragColor;

void main()
{
	f_FragColor = u_Color;
}
#endif
