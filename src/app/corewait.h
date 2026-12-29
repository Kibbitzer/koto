/* Host only (R1_VERIFY scripts and the unit tests): how long threads that were ready to run waited for a core, from
 * /proc's schedstat. On a loaded computer that time is the computer's, not the app's: a script or a test that measures
 * without it measures the app. All 0 where the kernel does not tell. */
#ifndef R1_COREWAIT_H
#define R1_COREWAIT_H

#include <stdint.h>
#include <sys/types.h>

/* The ns the thread whose schedstat file is open at fd has waited so far. */
uint64_t corewait_fd(int fd);

/* The most ns that one thread of this process and its child processes, but thread `skip` (0: none) and those named
 * skip_name (NULL: none), has waited since the last call: threads that wait side by side delay what they do together by
 * the longest. Not for two threads at once. */
uint64_t corewait_since(pid_t skip, const char *skip_name);

#endif
