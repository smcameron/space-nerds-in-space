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

/* See hdr_blackbody.h. */

#include <math.h>

#include "hdr_blackbody.h"

static double cie_lobe(double lambda, double mu, double s1, double s2)
{
	double t = (lambda - mu) / (lambda < mu ? s1 : s2);

	return exp(-0.5 * t * t);
}

void hdr_blackbody_nits(double kelvin, float rgb[3])
{
	const double h = 6.62607015e-34, c = 2.99792458e8, k = 1.380649e-23;
	double x = 0.0, y = 0.0, z = 0.0, r, g, b, lum;
	int i;

	for (i = 0; i < 471; i++) {
		double nm = 360.0 + i, lambda = nm * 1e-9;
		double planck = 2.0 * h * c * c / pow(lambda, 5.0) /
				(exp(h * c / (lambda * k * kelvin)) - 1.0) * 1e-9;	/* per nm */

		x += planck * (1.056 * cie_lobe(nm, 599.8, 37.9, 31.0) +
				0.362 * cie_lobe(nm, 442.0, 16.0, 26.7) -
				0.065 * cie_lobe(nm, 501.1, 20.4, 26.2));
		y += planck * (0.821 * cie_lobe(nm, 568.8, 46.9, 40.5) +
				0.286 * cie_lobe(nm, 530.9, 16.3, 31.1));
		z += planck * (1.217 * cie_lobe(nm, 437.0, 11.8, 36.0) +
				0.681 * cie_lobe(nm, 459.0, 26.0, 13.8));
	}
	x *= 683.0;
	y *= 683.0;
	z *= 683.0;
	r = fmax(3.2406 * x - 1.5372 * y - 0.4986 * z, 0.0);
	g = fmax(-0.9689 * x + 1.8758 * y + 0.0415 * z, 0.0);
	b = fmax(0.0557 * x - 0.2040 * y + 1.0570 * z, 0.0);
	lum = 0.2126 * r + 0.7152 * g + 0.0722 * b;
	if (lum > 0.0) {
		r *= y / lum;
		g *= y / lum;
		b *= y / lum;
	}
	rgb[0] = (float) r;
	rgb[1] = (float) g;
	rgb[2] = (float) b;
}
