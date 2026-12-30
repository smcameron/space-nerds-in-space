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

#include <errno.h>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include "lock_dir.h"

#define TRIES 20
#define BETWEEN_TRIES 10000 /* microseconds */

int lock_dir_take(const char *path)
{
	struct stat ours, there;
	int i, fd;

	for (i = 0; i < TRIES; i++) {
		if (i > 0)
			usleep(BETWEEN_TRIES); /* It may only be lock_dir_is_held(), having a look. */
		if (mkdir(path, 0755) != 0 && errno != EEXIST)
			return errno;
		/* Not for any program that this one starts: that would hold the lock too. */
		fd = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
		if (fd < 0 && errno == ENOENT)
			continue; /* Its holder has just let go of it. */
		if (fd < 0)
			return errno;
		/* It is ours if it is still there, and not one that its holder removed meanwhile. */
		if (flock(fd, LOCK_EX | LOCK_NB) == 0 && fstat(fd, &ours) == 0 && stat(path, &there) == 0 &&
			ours.st_dev == there.st_dev && ours.st_ino == there.st_ino)
			return 0; /* fd stays open, as the lock goes with it. */
		close(fd);
	}
	return -1;
}

int lock_dir_is_held(const char *path)
{
	int held, fd = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);

	if (fd < 0)
		return errno != ENOENT;
	held = flock(fd, LOCK_SH | LOCK_NB) != 0;
	close(fd);
	return held;
}

#ifdef TEST_LOCK_DIR

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>

static int failures;

static void check(int ok, const char *what)
{
	printf("  %s: %s\n", ok ? "ok" : "FAILED", what);
	failures += !ok;
}

/* Another process that takes the lock, and has said whether it did when this returns. */
static pid_t taker(const char *path, int *took)
{
	int p[2], r;
	pid_t pid;

	if (pipe(p) != 0) {
		perror("pipe");
		exit(1);
	}
	pid = fork();
	if (pid < 0) {
		perror("fork");
		exit(1);
	}
	if (pid == 0) {
		r = lock_dir_take(path);
		if (write(p[1], &r, sizeof(r)) != sizeof(r) || r != 0)
			_exit(1);
		pause();
		_exit(0);
	}
	if (read(p[0], took, sizeof(*took)) != sizeof(*took))
		*took = -2;
	close(p[0]);
	close(p[1]);
	return pid;
}

static void end(pid_t pid)
{
	kill(pid, SIGKILL);
	waitpid(pid, NULL, 0);
}

#define RIVALS 12

int main(void)
{
	char dir[] = "/tmp/test_lock_dir.XXXXXX", path[100];
	int i, took, winners = 0, p[2], r;
	pid_t pid, other;

	if (!mkdtemp(dir)) {
		perror(dir);
		return 1;
	}
	snprintf(path, sizeof(path), "%s/lock", dir);

	check(!lock_dir_is_held(path), "nobody holds what is not there");
	pid = taker(path, &took);
	check(took == 0 && lock_dir_is_held(path), "the first gets it");
	other = taker(path, &took);
	check(took == -1, "the second does not");
	end(other);
	check(lock_dir_is_held(path), "and that leaves it held");
	end(pid);
	check(access(path, F_OK) == 0 && !lock_dir_is_held(path), "a crash leaves the directory, held by nobody");
	pid = taker(path, &took);
	check(took == 0 && lock_dir_is_held(path), "the next takes it over");
	end(pid);

	/* Many at once, for one that a crash has left */
	if (pipe(p) != 0)
		return 1;
	for (i = 0; i < RIVALS; i++) {
		if (fork() == 0) {
			r = lock_dir_take(path);
			if (write(p[1], &r, sizeof(r)) != sizeof(r))
				_exit(1);
			sleep(1); /* longer than any goes on trying */
			_exit(0);
		}
	}
	for (i = 0; i < RIVALS; i++)
		if (read(p[0], &r, sizeof(r)) == sizeof(r) && r == 0)
			winners++;
	while (wait(NULL) > 0)
		;
	check(winners == 1, "of many at once, one gets it");

	snprintf(path, sizeof(path), "%s/none/lock", dir);
	check(lock_dir_take(path) == ENOENT, "there can be none in a directory that is not there");
	snprintf(path, sizeof(path), "%s/lock", dir);
	rmdir(path);
	rmdir(dir);
	printf("lock_dir: %s\n", failures ? "FAILED" : "passed");
	return failures != 0;
}
#endif
