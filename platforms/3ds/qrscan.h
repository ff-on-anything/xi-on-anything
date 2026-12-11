/* The title screen's Scan QR code: the outer camera, read by quirc. */
#ifndef QRSCAN_H
#define QRSCAN_H

#include <stddef.h>

/*
 * Shows the outer camera's view on the top screen and reads it until a
 * QR code's text comes (1, in out) or B cancels (0). The bottom screen is
 * left as it was drawn before.
 */
int qr_scan(char *out, size_t n);

#endif
