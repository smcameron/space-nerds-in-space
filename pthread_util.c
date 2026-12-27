/*
	Copyright (C) 2017 Stephen M. Cameron
	Author: Stephen M. Cameron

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
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <pthread.h>
#include <string.h>

#include "pthread_util.h"
#include "snis_profile.h"

struct pthread_setname_trampoline_args {
	int has_name;
	char thread_name[16];
	void *(*thread_start) (void *);
	void *thread_args;
};

/* On MacOS X we can only set a threads name from inside that thread.
 * Because of this, we have pthread_create specify a trampoline function
 * that calls the actual routine that the thread will be running.
 */
void *pthread_setname_trampoline(void *args)
{
	struct pthread_setname_trampoline_args *t_args = args;
	void *(*start_routine)(void *) = t_args->thread_start;
	void *thread_args = t_args->thread_args;

	if (t_args->has_name) {
		PROFILE_SET_THREAD_NAME(t_args->thread_name);
#ifdef __APPLE__
		pthread_setname_np(t_args->thread_name);
#else
#if defined(_GNU_SOURCE) && !defined(__EMSCRIPTEN__)
		pthread_setname_np(pthread_self(), t_args->thread_name);
#endif
#endif
	}
	free(t_args);
	return start_routine(thread_args);
}

int create_thread(pthread_t *thread,  void *(*start_routine) (void *), void *arg, char *name, int detached)
{
	int rc;
	pthread_attr_t attr;
	struct pthread_setname_trampoline_args *t_args;

	t_args = calloc(1, sizeof(*t_args));
	if (!t_args)
		return ENOMEM;
	if (name) {
		t_args->has_name = 1;
		snprintf(t_args->thread_name, sizeof(t_args->thread_name), "%s", name);
	}
	t_args->thread_start = start_routine;
	t_args->thread_args = arg;
	if (detached) {
		pthread_attr_init(&attr);
		pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
		rc = pthread_create(thread, &attr, pthread_setname_trampoline, t_args);
		pthread_attr_destroy(&attr);
	} else {
		rc = pthread_create(thread, NULL, pthread_setname_trampoline, t_args);
	}
	if (rc)
		free(t_args);
	return rc;
}
