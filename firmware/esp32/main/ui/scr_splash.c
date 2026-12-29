// Startup splash: black screen with the OpenRobert logo, shown for a moment after boot (ui.c)
#include "screen.h"

static void splash_render(const struct app_state *s)
{
	(void)s;
	lay_splash();
}

// Keys during the splash do nothing; the screen ends on its own
static void splash_key(uint8_t key, const struct app_state *s)
{
	(void)key;
	(void)s;
}

const struct screen scr_splash = {
	.key = splash_key,
	.render = splash_render,
	.standby = false,
};
