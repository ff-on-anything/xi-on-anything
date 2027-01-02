/* host/display_fit.c's sizes for phones and iPads in landscape (docs/platforms/ios-dev.md), without SDL:
 *   clang -DDISPLAY_FIT_POLICY_ONLY -I host tests/host/display_fit_test.c host/display_fit.c -o build/display_fit_test */
#include <stdio.h>
#include <stdlib.h>

#include "display_fit.h"

static int failed;

static void expect(const char *what, int got, int want)
{
	if (got != want) {
		printf("%s: %d, not %d\n", what, got, want);
		failed = 1;
	}
}

int main(void)
{
	DisplayOut o;
	/* iPhone 18 Pro: 874x402 at 3, the Dynamic Island's inset each side */
	DisplayIn phone = { 874, 402, 3.0f, 62, 1.0f, 2.4e6 };
	display_policy(&phone, &o);
	expect("phone within budget", o.w * o.h <= 2400000 + 4000, 1);
	expect("phone fills the screen", abs(o.w * 402 - o.h * 874) < 874 * 2,
	       1);
	expect("phone interface h", o.menu_h,
	       480); /* 402 points: forced to 480 lines */
	expect("phone interface w", o.menu_w, 896);
	expect("phone interface shape", (int)(o.ui_aspect * 480 + 0.5f), 896);
	/* the same phone with no budget: the screen's own pixels */
	phone.max_pixels = 0;
	display_policy(&phone, &o);
	expect("phone native w", o.w, 2622);
	expect("phone native h", o.h, 1206);
	/* a UI Scale keeps the interface in the same box */
	phone.ui_scale = 2.0f;
	display_policy(&phone, &o);
	expect("phone scale 2 interface h", o.menu_h, 604);
	expect("phone scale 2 interface w", o.menu_w, 1126);
	/* iPad Pro 13": 1376x1032 at 2, no cutout */
	DisplayIn ipad = { 1376, 1032, 2.0f, 0, 1.0f, 4.0e6 };
	display_policy(&ipad, &o);
	expect("ipad interface w", o.menu_w,
	       1376); /* one point an interface pixel */
	expect("ipad interface h", o.menu_h, 1032);
	expect("ipad interface fills it", o.ui_aspect == 0.0f, 1);
	expect("ipad within budget", o.w * o.h <= 4000000 + 4000, 1);
	/* a bigger UI on the iPad: 1.25 points a pixel */
	ipad.ui_points = 1.25f;
	display_policy(&ipad, &o);
	expect("ipad 1.25 interface h", o.menu_h, 826);
	/* a tall window past the interface's 1200 lines: capped */
	DisplayIn tall = { 2000, 1500, 1.0f, 0, 1.0f, 0 };
	display_policy(&tall, &o);
	expect("tall interface h", o.menu_h, 1200);
	expect("tall fills the window", o.w, 2000);
	/* the player's UI Scale over the fit's: 1.5 back buffer pixels an interface pixel */
	DisplayIn thor = { 1920, 1080, 1.0f, 0, 1.0f, 0, 1.5f };
	display_policy(&thor, &o);
	expect("scale 1.5 interface w", o.menu_w, 1280);
	expect("scale 1.5 interface h", o.menu_h, 720);
	/* one that leaves the interface under 480 lines: the fit's */
	thor.ui_scale = 3.0f;
	display_policy(&thor, &o);
	expect("scale 3 too small: the fit's", o.menu_h, 1080);
	if (!failed)
		printf("display_fit_test: ok\n");
	return failed;
}
