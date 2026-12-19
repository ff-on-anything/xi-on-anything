/*
 * Captures of calls to hot game functions (capture.c), for timing the same
 * calls on another machine. Only in the capture build (-DRT_CAPTURE,
 * tools/build.py host64-capture).
 */
#pragma once

#if defined(RT_CAPTURE)
void capture_init(void);
#else
static inline void capture_init(void)
{
}
#endif
