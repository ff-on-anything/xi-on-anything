/*
 * One lock the background readers and writers take around their file
 * work, so that only one of them is in the C library's file code at a
 * time: the sound effects' loader (audio.c), the effects' and battle
 * motions' readers and the log's writer.
 */
#ifndef IOLOCK_H
#define IOLOCK_H

void io_lock(void);
void io_unlock(void);
/*
 * The lock for a read the player waits on (a spell's effect): the
 * readers that take io_lock_after() let it go first.
 */
void io_lock_first(void);
/* The lock, once no io_lock_first() waits for it (the models' reads) */
void io_lock_after(void);

#endif
