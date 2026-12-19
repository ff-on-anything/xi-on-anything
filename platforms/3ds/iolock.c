/* The background threads' file lock (iolock.h). */
#include <3ds.h>

#include "iolock.h"

/* all zero, as RecursiveLock_Init() leaves one */
static RecursiveLock g_lock;
/* how many io_lock_first() wait for the lock */
static int g_first;
#define STEP_ASIDE_NS 1000000LL

void io_lock(void)
{
	RecursiveLock_Lock(&g_lock);
}

void io_unlock(void)
{
	RecursiveLock_Unlock(&g_lock);
}

void io_lock_first(void)
{
	__atomic_add_fetch(&g_first, 1, __ATOMIC_ACQ_REL);
	RecursiveLock_Lock(&g_lock);
	__atomic_sub_fetch(&g_first, 1, __ATOMIC_ACQ_REL);
}

void io_lock_after(void)
{
	while (__atomic_load_n(&g_first, __ATOMIC_ACQUIRE))
		svcSleepThread(STEP_ASIDE_NS);
	RecursiveLock_Lock(&g_lock);
}
