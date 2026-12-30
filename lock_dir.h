#ifndef LOCK_DIR_H__
#define LOCK_DIR_H__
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

/* A lock that is a directory, so that there is only ever one of some process.  Its holder has it
 * flock()ed too, which ends with the process however that ends: a directory that a crash left behind
 * is held by nobody.  To let go of it, rmdir() it, which a signal handler may do. */

/* Takes the lock until the process ends.  Returns 0, or -1 if another process has it, or errno if
 * there can be no such directory. */
int lock_dir_take(const char *path);

/* Whether a process has the lock. */
int lock_dir_is_held(const char *path);

#endif
