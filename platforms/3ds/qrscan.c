/*
 * The outer camera's view, drawn straight into the top screen's
 * framebuffer while citro3d draws nothing, and every DECODE_EVERY frames
 * read in grey by quirc (third_party/quirc). The camera and quirc's
 * buffers are made when the scan starts and freed when it ends.
 */
#include <stdlib.h>
#include <string.h>

#include <3ds.h>

#include "../../third_party/quirc/quirc.h"
#include "qrscan.h"

#define CAM_W 400
#define CAM_H 240
#define DECODE_EVERY 4
#define FRAME_WAIT_NS 300000000LL

/* the RGB565 picture into the top screen's BGR framebuffer, 90° turned */
static void show(const u16 *px)
{
	u8 *fb = gfxGetFramebuffer(GFX_TOP, GFX_LEFT, NULL, NULL);

	for (int y = 0; y < CAM_H; ++y)
		for (int x = 0; x < CAM_W; ++x) {
			u16 c = px[y * CAM_W + x];
			u8 *o = fb + (x * CAM_H + (CAM_H - 1 - y)) * 3;

			o[0] = (u8)((c & 0x1F) << 3);
			o[1] = (u8)((c >> 5 & 0x3F) << 2);
			o[2] = (u8)((c >> 11) << 3);
		}
	gfxFlushBuffers();
	gfxScreenSwapBuffers(GFX_TOP, false);
}

/* the first QR code quirc finds in the picture, as text; 0 for none */
static int decode(struct quirc *q, const u16 *px, char *out, size_t n)
{
	int w, h;
	u8 *grey = quirc_begin(q, &w, &h);

	for (int i = 0; i < w * h; ++i) {
		u16 c = px[i];

		/* the green's 6 bits weigh most, as luminance does */
		grey[i] = (u8)((((c >> 11) << 3) * 77 +
				((c >> 5 & 0x3F) << 2) * 151 +
				((c & 0x1F) << 3) * 28) >>
			       8);
	}
	quirc_end(q);
	for (int k = 0; k < quirc_count(q); ++k) {
		struct quirc_code code;
		struct quirc_data data;

		quirc_extract(q, k, &code);
		if (quirc_decode(&code, &data) != QUIRC_SUCCESS)
			continue;
		if ((size_t)data.payload_len >= n)
			continue;
		memcpy(out, data.payload, (size_t)data.payload_len);
		out[data.payload_len] = 0;
		return 1;
	}
	return 0;
}

int qr_scan(char *out, size_t n)
{
	u16 *px = malloc(CAM_W * CAM_H * 2);
	struct quirc *q = quirc_new();
	u32 bytes = 0;
	int found = 0;

	if (!px || !q || quirc_resize(q, CAM_W, CAM_H) < 0 ||
	    R_FAILED(camInit())) {
		free(px);
		if (q)
			quirc_destroy(q);
		return 0;
	}
	CAMU_SetSize(SELECT_OUT1, SIZE_CTR_TOP_LCD, CONTEXT_A);
	CAMU_SetOutputFormat(SELECT_OUT1, OUTPUT_RGB_565, CONTEXT_A);
	CAMU_SetNoiseFilter(SELECT_OUT1, true);
	CAMU_SetAutoExposure(SELECT_OUT1, true);
	CAMU_SetAutoWhiteBalance(SELECT_OUT1, true);
	CAMU_SetTrimming(PORT_CAM1, false);
	CAMU_GetMaxBytes(&bytes, CAM_W, CAM_H);
	CAMU_SetTransferBytes(PORT_CAM1, bytes, CAM_W, CAM_H);
	CAMU_Activate(SELECT_OUT1);
	CAMU_ClearBuffer(PORT_CAM1);
	CAMU_StartCapture(PORT_CAM1);
	for (int frame = 0; !found && aptMainLoop(); ++frame) {
		Handle got = 0;

		hidScanInput();
		if (hidKeysDown() & (KEY_B | KEY_START))
			break;
		CAMU_SetReceiving(&got, px, PORT_CAM1, CAM_W * CAM_H * 2,
				  (s16)bytes);
		svcWaitSynchronization(got, FRAME_WAIT_NS);
		svcCloseHandle(got);
		show(px);
		if (frame % DECODE_EVERY == 0)
			found = decode(q, px, out, n);
	}
	CAMU_StopCapture(PORT_CAM1);
	CAMU_Activate(SELECT_NONE);
	camExit();
	quirc_destroy(q);
	free(px);
	return found;
}
