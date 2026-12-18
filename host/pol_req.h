/*
 * The game's PlayOnline requests for a launcher in this same process
 * (--pol-status app, host64.c). host_pol_line gets each request as a
 * line. The launcher sends it on its PlayOnline session and hands the
 * reply line to host_pol_answer, from any thread.
 */
#ifndef XI_HOST_POL_REQ_H
#define XI_HOST_POL_REQ_H

extern void (*host_pol_line)(const char *line);
void host_pol_answer(const char *line);

#endif
