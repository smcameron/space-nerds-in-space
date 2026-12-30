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
#ifndef HDR_BLACKBODY_H__
#define HDR_BLACKBODY_H__

/* A blackbody's luminance and colour at kelvin: Planck's law through the CIE 1931 standard observer,
 * in nits, linear RGB (Rec. 709, as hdr_renderer's frame is).  The colour matching functions are
 * Wyman, Sloan and Shirley's multi-lobe fit (JCGT 2013), close enough for a fire's colour.  A deep
 * red's blue goes out of gamut negative and is clipped, keeping the luminance.  Integrated a
 * nanometre at a time from 360 to 830 nm: for a table, or a few calls a frame, not per pixel. */
void hdr_blackbody_nits(double kelvin, float rgb[3]);

#endif
