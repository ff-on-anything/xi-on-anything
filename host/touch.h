/* The touch controls (touch.c), for the hosts that have a touch screen. */
#ifndef XI_TOUCH_H
#define XI_TOUCH_H

#ifdef __cplusplus
extern "C" {
#endif

#if defined(FFXI_IOS) || defined(__ANDROID__)
#define XI_TOUCH 1
void touch_init(void);
void touch_frame(int in_game);
/* Lets the player drag the controls around, until Done. Any thread. */
void touch_arrange(void);
#else
#define XI_TOUCH 0
static inline void touch_arrange(void)
{
}
#endif

#ifdef __cplusplus
}
#endif

#endif
