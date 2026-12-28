#ifndef R1_ENGINE_SONIC_ADAPTER_H
#define R1_ENGINE_SONIC_ADAPTER_H

#include "third_party/sonic/sonic.h"

/* What sonic's API does not say about a stream, read from its own state by
 * sonic_adapter.c, the translation unit that compiles sonic.c.
 *
 * Input frames written to the stream that it has made no output from yet. */
int sonic_adapter_held_input(sonicStream stream);

/* Moves those frames to the stream's output as they are, not stretched: they
 * follow on from the output made so far with no seam. The stream is then empty
 * but for its output. 0 when sonic could not grow its output buffer. */
int sonic_adapter_release(sonicStream stream);

#endif
