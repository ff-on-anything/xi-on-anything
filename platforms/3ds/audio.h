/*
 * The game's music on the 3DS's DSP (audio.c): its own music files
 * (tools/audio3ds.py), decoded as they play.
 */
#pragma once

/* The DSP, and the music in dir/music; 0 without the DSP's firmware. */
int audio_open(const char *dir);

/*
 * Plays music number from its start, looping as the file says; the one
 * playing goes on when it is the same, and 0 stops it.
 */
void audio_music(int number);

void audio_close(void);
