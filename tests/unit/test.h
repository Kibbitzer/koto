#ifndef R1_TEST_H
#define R1_TEST_H

#include <stdint.h>
#include <stdio.h>

extern int test_failures;
extern int test_count;

#define CHECK(cond)                                                          \
	do {                                                                     \
		if (!(cond)) {                                                       \
			fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, \
					#cond);                                                  \
			test_failures++;                                                 \
		}                                                                    \
	} while (0)

#define RUN(fn)        \
	do {               \
		test_count++;  \
		fn();          \
	} while (0)

/* The time a test waits and measures by: the monotonic clock without the time this process's threads (and its children)
 * were ready to run but waited for a core, so that a limit holds on a loaded computer too. For the most something may
 * take. For the least, read CLOCK_MONOTONIC: another thread's wait counts here. */
int64_t test_now_ms(void);
void test_sleep_ms(int64_t ms);

#endif
