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

/*
 * Plays sound effect number (dir/se/<number>.spw) once, beside the music
 * and the other effects playing. It is read and decoded on a thread of
 * its own, so the caller never waits on the card: 0 when it is asked
 * for, else why not: the AUDIO_ values.
 */
int audio_effect(int number);

/* 1 when the effects have their own thread, 0 when they play at once */
int audio_effects_queued(void);

enum {
	AUDIO_OFF = 1, /* no DSP */
	AUDIO_NO_FILE, /* not on the card */
	AUDIO_UNREADABLE, /* not an effect this decodes */
};

/* the menus' effects, as the game's */
enum {
	EFFECT_MOVE = 1, /* the cursor to another item */
	EFFECT_CONFIRM, /* an item picked */
	EFFECT_CANCEL, /* back, or a window shut */
	EFFECT_ERROR, /* what cannot be done */
};

/* The music's and the effects' loudness, from 0 (silent) to 1 (as made) */
void audio_volume(float music, float effects);

void audio_close(void);
