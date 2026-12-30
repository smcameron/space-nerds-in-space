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
#ifndef HDR_KTX2_H__
#define HDR_KTX2_H__

/* A KTX2 cubemap of linear light into a GL cubemap: half floats, as StarCanopy writes its skies,
 * whose mipmaps are made here, or BC6H blocks with the mipmaps in the file.  Anything else is
 * refused with a message rather than guessed at.  Returns the texture, or 0. */
unsigned int hdr_ktx2_load_cubemap(const char *path);

#endif
