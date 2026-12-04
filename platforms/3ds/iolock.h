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

#endif
