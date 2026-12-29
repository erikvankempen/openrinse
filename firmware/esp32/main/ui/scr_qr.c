#include <stdio.h>
#include <string.h>

#include "esp_netif_ip_addr.h"
#include "input.h"
#include "layout.h"
#include "qr.h"
#include "screen.h"
#include "uistrings.h"
#include "wifi.h"

static uint8_t qr_mod[QR_SIZE][QR_SIZE];
static char qr_last[96];

static void enter(void)
{
	qr_last[0] = 0;
	if (!wifi_portal_active() && wifi_state() != WIFI_CONNECTED)
		wifi_portal_request();
}

static void key(uint8_t k, const struct app_state *s)
{
	(void)s;
	if (k == KEY_OK || k == KEY_PREV)
		nav_pop();
}

static void render(const struct app_state *s)
{
	bool setup = s->portal || s->wifi_state != WIFI_CONNECTED;
	char payload[96], title[96], detail[96];

	if (setup) {
		if (s->portal)
			wifi_portal_keepalive();
		snprintf(payload, sizeof(payload), "WIFI:T:nopass;S:%s;;", s->host);
		snprintf(title, sizeof(title), str(S_QR_JOIN), s->host);
		snprintf(detail, sizeof(detail), "%s", WIFI_SETUP_URL);
	} else {
		esp_ip4_addr_t ip = { .addr = s->ip };

		if (s->ip)
			snprintf(payload, sizeof(payload), "http://" IPSTR "/", IP2STR(&ip));
		else
			snprintf(payload, sizeof(payload), "http://%s.local/", s->host);
		snprintf(title, sizeof(title), "%s", str(S_QR_WEB));
		snprintf(detail, sizeof(detail), "%s", payload);
	}
	if (!qr_last[0] || strcmp(qr_last, payload)) {
		if (qr_encode(payload, qr_mod))
			snprintf(qr_last, sizeof(qr_last), "%s", payload);
	}
	lay_qr(qr_mod, title, detail);
}

const struct screen scr_qr = {
	.enter = enter,
	.key = key,
	.render = render,
	.standby = true,
	.door_release = true,
};
