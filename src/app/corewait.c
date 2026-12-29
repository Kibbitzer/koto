#include "src/app/corewait.h"

#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define DEPTH_MAX 4 /* children's children, and theirs */

/* What each thread had waited when last looked at. */
static struct {
	pid_t tid;
	uint64_t ns;
	bool seen;
} *known;
static size_t n_known, cap_known;

/* The thread's name, as bgprio gives the workers theirs. */
static bool named(pid_t pid, pid_t tid, const char *name) {
	char path[96], b[32] = "";
	snprintf(path, sizeof path, "/proc/%d/task/%d/comm", (int)pid, (int)tid);
	FILE *f = fopen(path, "re");
	if (!f) return false;
	if (!fgets(b, sizeof b, f)) b[0] = '\0';
	fclose(f);
	b[strcspn(b, "\n")] = '\0';
	return strcmp(b, name) == 0;
}

uint64_t corewait_fd(int fd) {
	char b[96];
	ssize_t n = pread(fd, b, sizeof b - 1, 0);
	if (n <= 0) return 0;
	b[n] = '\0';
	unsigned long long ran, waited;
	return sscanf(b, "%llu %llu", &ran, &waited) == 2 ? waited : 0;
}

static uint64_t thread_since(pid_t pid, pid_t tid) {
	char path[96];
	snprintf(path, sizeof path, "/proc/%d/task/%d/schedstat", (int)pid, (int)tid);
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0) return 0;
	uint64_t now = corewait_fd(fd), before = 0;
	close(fd);
	size_t i = 0;
	while (i < n_known && known[i].tid != tid) i++;
	if (i < n_known) {
		before = known[i].ns;
	} else {
		if (n_known == cap_known) {
			size_t cap = cap_known ? cap_known * 2 : 32;
			void *p = realloc(known, cap * sizeof *known);
			if (!p) return 0;
			known = p;
			cap_known = cap;
		}
		known[n_known++].tid = tid;
	}
	known[i].ns = now;
	known[i].seen = true;
	return now > before ? now - before : 0;
}

/* The most any one thread waited. */
static uint64_t process_since(pid_t pid, pid_t skip, const char *skip_name, int depth) {
	char path[96];
	snprintf(path, sizeof path, "/proc/%d/task", (int)pid);
	DIR *d = opendir(path);
	if (!d) return 0;
	uint64_t most = 0;
	for (struct dirent *e; (e = readdir(d));) {
		if (!isdigit((unsigned char)e->d_name[0])) continue;
		pid_t tid = (pid_t)atoi(e->d_name);
		uint64_t ns = tid == skip ? 0 : thread_since(pid, tid);
		if (ns > most && !(skip_name && named(pid, tid, skip_name))) most = ns;
		snprintf(path, sizeof path, "/proc/%d/task/%d/children", (int)pid, (int)tid);
		FILE *f = depth < DEPTH_MAX ? fopen(path, "re") : NULL;
		for (int child; f && fscanf(f, "%d", &child) == 1;) {
			ns = process_since((pid_t)child, skip, skip_name, depth + 1);
			if (ns > most) most = ns;
		}
		if (f) fclose(f);
	}
	closedir(d);
	return most;
}

uint64_t corewait_since(pid_t skip, const char *skip_name) {
	for (size_t i = 0; i < n_known; i++) known[i].seen = false;
	uint64_t most = process_since(getpid(), skip, skip_name, 0);
	size_t n = 0;
	for (size_t i = 0; i < n_known; i++)
		if (known[i].seen) known[n++] = known[i];
	n_known = n;
	return most;
}
