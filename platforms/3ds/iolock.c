/* The background threads' file lock (iolock.h). */
#include <3ds.h>

#include "iolock.h"

/* all zero, as RecursiveLock_Init() leaves one */
static RecursiveLock g_lock;

void io_lock(void)
{
	RecursiveLock_Lock(&g_lock);
}

void io_unlock(void)
{
	RecursiveLock_Unlock(&g_lock);
}
