#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "esp_http_server.h"
#include "mbedtls/platform_util.h"

#include "api.h"
#include "app.h"
#include "auth.h"
#include "commands.h"
#include "monitor.h"
#include "presets.h"
#include "portal.h"
#include "tariff_state.h"
#include "debug.h"
#include "cycles.h"
#include "evlog.h"
#include "settings.h"
#include "status.h"
#include "pumps.h"
#include "uistrings.h"
#include "ui.h"
#include "update.h"
#include "wallclock.h"
#include "web.h"

#define CMD_WAIT_MS		10000
#define BODY_MAX		1024
#define LOG_DEFAULT		20
#define LOG_MAX			200

extern const char page_start[] asm("_binary_index_html_gz_start");
extern const char page_end[] asm("_binary_index_html_gz_end");

#define NAME(tab, i)	((unsigned)(i) < sizeof(tab) / sizeof(tab[0]) && tab[i] ? tab[i] : "?")

static const char *const type_names[] = {
	[SETTING_BOOL] = "bool", [SETTING_ENUM] = "enum", [SETTING_UINT] = "uint", [SETTING_MASK] = "mask",
	[SETTING_STRING] = "string",
};
static const char *const src_names[] = { "esp", "stm32" };

// ---- request and response helpers ----

esp_err_t api_send_json(httpd_req_t *req, cJSON *j, const char *status)
{
	char *s = cJSON_PrintUnformatted(j);
	esp_err_t err;

	cJSON_Delete(j);
	if (!s)
		return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "out of memory");
	httpd_resp_set_type(req, "application/json");
	if (status)
		httpd_resp_set_status(req, status);
	err = httpd_resp_sendstr(req, s);
	cJSON_free(s);
	return err;
}

esp_err_t api_send_error(httpd_req_t *req, const char *status, const char *msg)
{
	cJSON *j = cJSON_CreateObject();

	cJSON_AddBoolToObject(j, "ok", false);
	cJSON_AddStringToObject(j, "error", msg);
	return api_send_json(req, j, status);
}

// NULL for an empty, oversized or malformed body
cJSON *api_recv_json(httpd_req_t *req)
{
	int len = req->content_len;
	cJSON *j = NULL;
	char *buf;

	if (len <= 0 || len > BODY_MAX || !(buf = malloc(len)))
		return NULL;
	if (web_recv(req, buf, len))
		j = cJSON_ParseWithLength(buf, len);
	free(buf);
	return j;
}

// Array streamed in chunks, one element at a time: the whole document is never held in RAM
struct stream {
	httpd_req_t *req;
	bool started;
	esp_err_t err;
};

static void stream_elem(struct stream *st, cJSON *j)
{
	char *s;

	if (st->err != ESP_OK) {
		cJSON_Delete(j);
		return;
	}
	// print on the heap: one element may exceed any fixed stack buffer (hidden_cycles grows with cycles)
	s = cJSON_PrintUnformatted(j);
	cJSON_Delete(j);
	if (!s) {
		st->err = ESP_ERR_NO_MEM;
		return;
	}
	if (!st->started)
		httpd_resp_set_type(st->req, "application/json");
	st->err = httpd_resp_sendstr_chunk(st->req, st->started ? "," : "[");
	if (st->err == ESP_OK)
		st->err = httpd_resp_sendstr_chunk(st->req, s);
	cJSON_free(s);
	st->started = true;
}

static esp_err_t stream_end(struct stream *st)
{
	if (st->err != ESP_OK) {
		httpd_resp_sendstr_chunk(st->req, NULL);
		return st->err;
	}
	if (!st->started)
		httpd_resp_set_type(st->req, "application/json");
	httpd_resp_sendstr_chunk(st->req, st->started ? "]" : "[]");
	return httpd_resp_sendstr_chunk(st->req, NULL);
}

static int query_int(httpd_req_t *req, const char *key, int def)
{
	char q[48], v[12];

	if (httpd_req_get_url_query_str(req, q, sizeof(q)) != ESP_OK ||
	    httpd_query_key_value(q, key, v, sizeof(v)) != ESP_OK)
		return def;
	return atoi(v);
}

// ---- status ----

static esp_err_t status_get(httpd_req_t *req)
{
	struct app_state a;
	cJSON *j = cJSON_CreateObject();

	app_get(&a);
	status_json(j, &a);
	return api_send_json(req, j, NULL);
}

// ---- commands ----

static const char *http_status(int res)
{
	switch (res) {
	case CMD_OK:
		return NULL;
	case CMD_ERR_PARAM:
		return "400 Bad Request";
	case CMD_ERR_REMOTE_START:
	case CMD_ERR_SOURCE:
		return "403 Forbidden";
	case CMD_ERR_TIMEOUT:
		return "504 Gateway Timeout";
	default:
		return "409 Conflict";
	}
}

// Adds ok, result, link (executed commands) and cassette (cassette errors) to j
static esp_err_t send_result(httpd_req_t *req, int res, const struct cmd_done *d, cJSON *j)
{
	cmd_result_json(j, res, d);
	return api_send_json(req, j, http_status(res));
}

static const struct {
	const char *name;
	uint8_t type;
} commands[] = {
	{ "pause", CMD_PAUSE },
	{ "resume", CMD_RESUME },
	{ "cancel", CMD_CANCEL },
	{ "start_now", CMD_START_NOW },
	{ "drain", CMD_DRAIN },
	{ "fill", CMD_FILL },
	{ "door", CMD_DOOR_RELEASE },
	{ "maintenance_reset", CMD_MAINT_RESET },
};

static esp_err_t command_post(httpd_req_t *req)
{
	const char *name = strrchr(req->uri, '/') + 1;
	size_t n = strcspn(name, "?");
	struct cmd_done d;

	for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
		struct cmd_req rq = { .type = commands[i].type };

		if (strlen(commands[i].name) == n && !strncmp(name, commands[i].name, n))
			return send_result(req, cmd_run(&rq, CMD_SRC_WEB, CMD_WAIT_MS, &d), &d, cJSON_CreateObject());
	}
	return api_send_error(req, "404 Not Found", "unknown command");
}

// 0..255; -1 if missing or out of range
static int json_u8(const cJSON *o, const char *key)
{
	const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);

	return cJSON_IsNumber(v) && v->valuedouble >= 0 && v->valuedouble <= 255 ? (int)v->valuedouble : -1;
}

// false if the body names an unknown cycle or fill mode
static bool parse_start(const cJSON *b, struct cmd_req *rq)
{
	const cJSON *cyc = cJSON_GetObjectItemCaseSensitive(b, "cycle");
	const cJSON *fill = cJSON_GetObjectItemCaseSensitive(b, "fill");
	struct cycle_sel *sel = &rq->start.sel;
	int id = cJSON_IsString(cyc) ? cycle_find(cyc->valuestring) : -1;

	if (id < 0)
		return false;
	sel->id = id;
	if (id == CYC_CUSTOM) {
		int min = json_u8(b, "minutes"), temp = json_u8(b, "temp");

		if (min < 0 || temp < 0)
			return false;
		sel->minutes = min;
		sel->temp_c = temp;
	}
	rq->start.fill = CMD_FILL_SETTING;
	if (!fill)
		return true;
	if (!cJSON_IsString(fill))
		return false;
	if (!strcmp(fill->valuestring, "nv"))
		rq->start.fill = LINK_FILL_NV;
	else if (!strcmp(fill->valuestring, "yv"))
		rq->start.fill = LINK_FILL_YV;
	else
		return false;
	return true;
}

static esp_err_t start_post(httpd_req_t *req)
{
	struct cmd_req rq = { .type = CMD_START };
	struct cmd_done d;
	cJSON *b, *j;
	bool ok;
	int res;

	b = api_recv_json(req);
	ok = b && parse_start(b, &rq);
	cJSON_Delete(b);
	if (!ok)
		return api_send_error(req, "400 Bad Request",
				  "body {\"cycle\": key, \"minutes\": n, \"temp\": n (custom), \"fill\": \"nv\"|\"yv\"}");
	res = cmd_run(&rq, CMD_SRC_WEB, CMD_WAIT_MS, &d);
	j = cJSON_CreateObject();
	if (res == CMD_OK || res == CMD_ERR_LINK) {
		cJSON_AddStringToObject(j, "cycle", cycle_get(rq.start.sel.id)->key);
		cJSON_AddNumberToObject(j, "duration", cycle_duration_s(&rq.start.sel));
	}
	if ((res == CMD_OK && !d.held) || res == CMD_ERR_LINK) {
		cJSON_AddStringToObject(j, "cassette_use", cart_use_str(d.start.use));
		cJSON_AddBoolToObject(j, "dosing", d.start.dosing);
		cJSON_AddNumberToObject(j, "detergent_percent", d.start.dose_pct[0]);
		cJSON_AddNumberToObject(j, "rinse_aid_percent", d.start.dose_pct[1]);
	}
	return send_result(req, res, &d, j);
}

// Delayed start: {"cycle": key, "minutes": n, "temp": n (custom), "start_unix": n} or {"cycle": key,
// "finish_unix": n}
static esp_err_t schedule_post(httpd_req_t *req)
{
	struct cmd_req rq = { .type = CMD_SCHEDULE };
	struct cmd_done d;
	const cJSON *cyc, *su, *fu, *ch;
	cJSON *b, *j;
	struct tm tm;
	bool ok, cheapest;
	int res, id;

	b = api_recv_json(req);
	cyc = b ? cJSON_GetObjectItemCaseSensitive(b, "cycle") : NULL;
	su = b ? cJSON_GetObjectItemCaseSensitive(b, "start_unix") : NULL;
	fu = b ? cJSON_GetObjectItemCaseSensitive(b, "finish_unix") : NULL;
	ch = b ? cJSON_GetObjectItemCaseSensitive(b, "cheapest") : NULL;
	cheapest = cJSON_IsTrue(ch);
	id = cJSON_IsString(cyc) ? cycle_find(cyc->valuestring) : -1;
	ok = id >= 0 && (cJSON_IsNumber(su) != cJSON_IsNumber(fu));
	if (ok && cheapest && !cJSON_IsNumber(fu))
		ok = false;
	if (ok) {
		double v = cJSON_IsNumber(su) ? su->valuedouble : fu->valuedouble;

		rq.schedule.sel.id = id;
		rq.schedule.mode = cheapest ? SCHEDULE_CHEAPEST :
				   cJSON_IsNumber(su) ? SCHEDULE_START : SCHEDULE_FINISH;
		ok = v > 0 && v <= 4294967295.0;
		rq.schedule.target = (time_t)v;
	}
	if (ok && id == CYC_CUSTOM) {
		int min = json_u8(b, "minutes"), temp = json_u8(b, "temp");

		ok = min >= 0 && temp >= 0;
		rq.schedule.sel.minutes = min;
		rq.schedule.sel.temp_c = temp;
	}
	cJSON_Delete(b);
	if (!ok)
		return api_send_error(req, "400 Bad Request",
			"body {\"cycle\": key, \"minutes\": n, \"temp\": n (custom), \"start_unix\": n}, "
			"{\"cycle\": key, \"finish_unix\": n} or {\"cycle\": key, \"finish_unix\": n, \"cheapest\": true}");
	res = cmd_run(&rq, CMD_SRC_WEB, CMD_WAIT_MS, &d);
	j = cJSON_CreateObject();
	if (d.held) {
		unsigned dur = cycle_duration_s(&rq.schedule.sel);
		time_t start;

		if (rq.schedule.mode == SCHEDULE_CHEAPEST) {
			static struct tariff_plan plan;	// too large for the httpd stack

			tariff_state_plan(&plan);
			if (!tariff_cheapest_start(&plan, time(NULL), rq.schedule.target, dur, &start))
				start = rq.schedule.target;
		} else {
			start = sched_planned_start(rq.schedule.mode, rq.schedule.target, dur);
		}
		time_t finish = sched_planned_finish(start, dur);
		char t[8];

		if (wallclock_local(start, &tm)) {
			snprintf(t, sizeof(t), "%02d:%02d", tm.tm_hour, tm.tm_min);
			cJSON_AddStringToObject(j, "start", t);
		}
		if (wallclock_local(finish, &tm)) {
			snprintf(t, sizeof(t), "%02d:%02d", tm.tm_hour, tm.tm_min);
			cJSON_AddStringToObject(j, "finish", t);
		}
	}
	return send_result(req, res, &d, j);
}

// ---- dosing pumps ----

static esp_err_t pumps_get_handler(httpd_req_t *req)
{
	cJSON *j = cJSON_CreateObject(), *arr = cJSON_AddArrayToObject(j, "pumps");

	cJSON_AddBoolToObject(j, "check", settings_get(SET_PUMP_CHECK));
	for (unsigned p = 0; p < PUMPS; p++) {
		struct pump_info pi;
		cJSON *o = cJSON_CreateObject(), *m = cJSON_AddArrayToObject(o, "doses");

		pumps_get(p, &pi);
		cJSON_AddStringToObject(o, "name", status_pump_names[p]);
		cJSON_AddBoolToObject(o, "warning", pi.warning);
		for (int i = pi.n - 1; i >= 0; i--) {
			cJSON *d = cJSON_CreateObject();

			if (pi.m[i].unix)
				cJSON_AddNumberToObject(d, "unix", pi.m[i].unix);
			cJSON_AddNumberToObject(d, "edges", pi.m[i].edges);
			cJSON_AddNumberToObject(d, "last_ms", pi.m[i].last_01ms / 10.0);
			cJSON_AddBoolToObject(d, "incomplete", pi.m[i].incomplete);
			cJSON_AddItemToArray(m, d);
		}
		cJSON_AddItemToArray(arr, o);
	}
	return api_send_json(req, j, NULL);
}

// ---- cassette ----

static esp_err_t cassette_get(httpd_req_t *req)
{
	struct cmd_req rq = { .type = CMD_CART_READ };
	struct app_state a;
	struct cmd_done d;
	cJSON *j;
	int res;

	if (query_int(req, "read", 0)) {
		res = cmd_run(&rq, CMD_SRC_WEB, CMD_WAIT_MS, &d);
		j = res == CMD_OK ? status_cart_json(&d.ci) : cJSON_CreateObject();
		return send_result(req, res, &d, j);
	}
	app_get(&a);
	j = a.cart_valid ? status_cart_json(&a.cart) : cJSON_CreateObject();
	cJSON_AddBoolToObject(j, "valid", a.cart_valid);
	cJSON_AddItemToObject(j, "reservoir", status_reservoir_json(&a));
	return api_send_json(req, j, NULL);
}

static esp_err_t rewind_post(httpd_req_t *req)
{
	struct cmd_req rq = { .type = CMD_CART_REWIND };
	struct cmd_done d;
	cJSON *j;
	int res;

	res = cmd_run(&rq, CMD_SRC_WEB, CMD_WAIT_MS, &d);
	j = cJSON_CreateObject();
	if (res == CMD_OK)
		cJSON_AddNumberToObject(j, "count", settings_get(SET_RESERVOIR) ? settings_reservoir_left() : d.ci.count);
	return send_result(req, res, &d, j);
}

// ---- sound ----

// {"melody": "<name>"|"<rtttl>"} plays it once, e.g. an unsaved finish melody
static esp_err_t sound_post(httpd_req_t *req)
{
	cJSON *b, *m, *j;
	bool ok;

	b = api_recv_json(req);
	m = cJSON_GetObjectItem(b, "melody");
	ok = cJSON_IsString(m) && ui_sound(m->valuestring);
	cJSON_Delete(b);
	if (!ok)
		return api_send_error(req, "400 Bad Request", "body {\"melody\": fill|start|finish|fault|attention|<rtttl>}");
	j = cJSON_CreateObject();
	cJSON_AddStringToObject(j, "result", "OK");
	return api_send_json(req, j, NULL);
}

// ---- settings ----

static void add_flags(cJSON *o, uint8_t access)
{
	static const char *const names[] = { "device", "remote", "confirm", "boot", "internal", "secret" };
	cJSON *f = cJSON_AddArrayToObject(o, "flags");

	for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); i++)
		if (access & 1u << i)
			cJSON_AddItemToArray(f, cJSON_CreateString(names[i]));
}

// Hidden cycles setting: menu order; the keys carry the bit positions. The Maintenance submenu
// programs are listed separately for the web Maintenance card (Drain is an action, not a cycle).
static void add_cycle_names(cJSON *o)
{
	cJSON *keys = cJSON_AddArrayToObject(o, "names");
	cJSON *labels = cJSON_AddArrayToObject(o, "labels");
	cJSON *descs = cJSON_AddArrayToObject(o, "descs");
	cJSON *mkeys = cJSON_AddArrayToObject(o, "maint_names");
	cJSON *mlabels = cJSON_AddArrayToObject(o, "maint_labels");
	cJSON *mdescs = cJSON_AddArrayToObject(o, "maint_descs");
	static const uint8_t maint[] = { CYC_MAINTENANCE, CYC_FLUSH };

	for (int p = 0; p < CYC_COUNT; p++) {
		uint8_t c = cycle_at(p);
		const struct cycle_def *d = cycle_get(c);

		if (cycle_is_maintenance(c))
			continue;
		cJSON_AddItemToArray(keys, cJSON_CreateString(d->key));
		cJSON_AddItemToArray(labels, cJSON_CreateString(cycle_name(c)));
		cJSON_AddItemToArray(descs, cJSON_CreateString(cycle_desc(c)));
	}
	for (unsigned i = 0; i < sizeof(maint) / sizeof(maint[0]); i++) {
		cJSON_AddItemToArray(mkeys, cJSON_CreateString(cycle_get(maint[i])->key));
		cJSON_AddItemToArray(mlabels, cJSON_CreateString(cycle_name(maint[i])));
		cJSON_AddItemToArray(mdescs, cJSON_CreateString(cycle_desc(maint[i])));
	}
	cJSON_AddItemToArray(mkeys, cJSON_CreateString("drain"));
	cJSON_AddItemToArray(mlabels, cJSON_CreateString(str(S_CYC_DRAIN)));
	cJSON_AddItemToArray(mdescs, cJSON_CreateString(str(S_CYC_DRAIN_DESC)));
}

static void add_enum_names(cJSON *o, const struct setting_def *d)
{
	cJSON *labels;

	cJSON_AddItemToObject(o, "names", cJSON_CreateStringArray(d->names, d->max + 1));
	labels = cJSON_AddArrayToObject(o, "labels");
	for (unsigned i = 0; i <= d->max; i++)
		cJSON_AddItemToArray(labels, cJSON_CreateString(d->labels[i] != S_NONE ? str(d->labels[i]) : d->names[i]));
}

static cJSON *setting_json(enum setting_id id)
{
	const struct setting_def *d = settings_def(id);
	char v[SETTING_STR_MAX + 1];
	cJSON *o = cJSON_CreateObject();

	settings_format(id, v, sizeof(v));
	cJSON_AddStringToObject(o, "name", d->name);
	cJSON_AddStringToObject(o, "type", NAME(type_names, d->type));
	cJSON_AddStringToObject(o, "value", v);
	cJSON_AddStringToObject(o, "label", str(d->label));
	cJSON_AddStringToObject(o, "hint", d->hint != S_NONE ? str(d->hint) : "");
	cJSON_AddStringToObject(o, "group", str(d->group));
	if (d->type == SETTING_ENUM) {
		add_enum_names(o, d);
	} else if (d->type != SETTING_BOOL) {
		cJSON_AddNumberToObject(o, "min", d->min);
		cJSON_AddNumberToObject(o, "max", d->max);
	}
	if (id == SET_HIDDEN_CYCLES)
		add_cycle_names(o);
	add_flags(o, d->access);
	if (d->access & SETTING_RESERVOIR)
		cJSON_AddStringToObject(o, "when", settings_def(SET_RESERVOIR)->name);
	return o;
}

static esp_err_t settings_get_handler(httpd_req_t *req)
{
	struct stream st = { .req = req };

	for (int id = 0; id < SET_COUNT; id++)
		if (!(settings_def(id)->access & SETTING_INTERNAL))
			stream_elem(&st, setting_json(id));
	return stream_end(&st);
}

static esp_err_t settings_post(httpd_req_t *req)
{
	cJSON *b, *it, *out;
	bool all_ok = true, confirm = false;

	b = api_recv_json(req);
	if (!cJSON_IsObject(b)) {
		cJSON_Delete(b);
		return api_send_error(req, "400 Bad Request", "body {\"<name>\": \"<text>\", ...}");
	}
	out = cJSON_CreateObject();
	cJSON_ArrayForEach(it, b) {
		int id = settings_find(it->string);
		int err = id < 0 ? SETTINGS_ERR_ID :
			  !cJSON_IsString(it) ? SETTINGS_ERR_VALUE : settings_parse(id, it->valuestring, SETTING_SRC_NETWORK);

		all_ok &= err == SETTINGS_OK || err == SETTINGS_ERR_CONFIRM;
		confirm |= err == SETTINGS_ERR_CONFIRM;
		cJSON_AddStringToObject(out, it->string, settings_err_str(err));
	}
	cJSON_Delete(b);
	return api_send_json(req, out, !all_ok ? "400 Bad Request" : confirm ? "202 Accepted" : NULL);
}


static void add_time(cJSON *o, const char *key, time_t t)
{
	struct tm tm;
	char buf[24] = "";

	if (wallclock_local(t, &tm))
		strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M", &tm);
	cJSON_AddStringToObject(o, key, buf);
}

// ---- history / maintenance / health ----

static void add_maintenance_json(cJSON *o, const struct hist_stats *st, uint16_t interval, bool due)
{
	cJSON_AddNumberToObject(o, "cycles", st->maint_count);
	cJSON_AddNumberToObject(o, "interval", interval);
	cJSON_AddBoolToObject(o, "due", due);
	cJSON_AddNumberToObject(o, "last_reset_unix", st->maint_reset_unix);
}

static void add_health_json(cJSON *o, const struct health_result *hr)
{
	cJSON_AddBoolToObject(o, "warning", hr->warn != 0);
	cJSON_AddNumberToObject(o, "issues", hr->warn);
	if (hr->heat_rate_c != HIST_UNKNOWN_U16)
		cJSON_AddNumberToObject(o, "heat_rate_c", hr->heat_rate_c);
	if (hr->heat_baseline_c != HIST_UNKNOWN_U16)
		cJSON_AddNumberToObject(o, "baseline_heat_rate_c", hr->heat_baseline_c);
	if (hr->prefill_s != HIST_UNKNOWN_U16)
		cJSON_AddNumberToObject(o, "prefill_s", hr->prefill_s);
	if (hr->prefill_baseline_c != HIST_UNKNOWN_U16)
		cJSON_AddNumberToObject(o, "baseline_prefill_s", hr->prefill_baseline_c);
	cJSON_AddNumberToObject(o, "faults", hr->faults);
}

static const char *hist_result_name(uint8_t r)
{
	switch (r) {
	case LINK_END_DONE: return "done";
	case LINK_END_CANCELLED: return "cancelled";
	case LINK_END_ABORTED: return "aborted";
	case LINK_END_START_FAILED: return "start_failed";
	default: return "unknown";
	}
}

static esp_err_t history_get(httpd_req_t *req)
{
	struct hist_stats st;
	struct health_result hr;
	uint16_t interval;
	bool due;
	int n = query_int(req, "n", 20);
	struct hist_rec *recs;
	cJSON *j, *tot, *maint, *health, *arr;
	unsigned got;

	if (n < 1)
		n = 1;
	if (n > 100)
		n = 100;
	monitor_snapshot(&st, &hr, &interval, &due);
	recs = malloc((size_t)n * sizeof(*recs));
	if (!recs)
		return api_send_error(req, "500 Internal Server Error", "out of memory");
	got = monitor_latest(recs, (unsigned)n);
	j = cJSON_CreateObject();
	tot = cJSON_AddObjectToObject(j, "totals");
	cJSON_AddNumberToObject(tot, "cycles", st.cycles);
	cJSON_AddNumberToObject(tot, "water_ml", st.water_ml);
	cJSON_AddNumberToObject(tot, "energy_wh", st.energy_wh);
	cJSON_AddNumberToObject(tot, "cost_e4", st.cost_e4);
	maint = cJSON_AddObjectToObject(j, "maintenance");
	add_maintenance_json(maint, &st, interval, due);
	health = cJSON_AddObjectToObject(j, "health");
	add_health_json(health, &hr);
	arr = cJSON_AddArrayToObject(j, "records");
	for (unsigned i = 0; i < got; i++) {
		const struct hist_rec *r = &recs[i];
		cJSON *o = cJSON_CreateObject();
		const struct cycle_def *d = r->cycle_id < CYC_COUNT ? cycle_get(r->cycle_id) : NULL;

		cJSON_AddNumberToObject(o, "seq", r->seq);
		if (r->start_unix) {
			add_time(o, "start", (time_t)r->start_unix);
			cJSON_AddNumberToObject(o, "start_unix", (double)r->start_unix);
		}
		cJSON_AddNumberToObject(o, "duration_s", r->duration_s);
		cJSON_AddStringToObject(o, "cycle", d ? d->key : "unknown");
		if (r->cycle_id == CYC_CUSTOM) {
			cJSON_AddNumberToObject(o, "minutes", r->minutes);
			cJSON_AddNumberToObject(o, "temp", r->temp_c);
		}
		if (r->end_reason != 0xff)
			cJSON_AddStringToObject(o, "result", hist_result_name(r->end_reason));
		if (r->end_reason == LINK_END_ABORTED)
			cJSON_AddNumberToObject(o, "fault", r->fault);
		cJSON_AddNumberToObject(o, "energy_wh", r->energy_wh);
		cJSON_AddNumberToObject(o, "water_ml", r->water_ml);
		cJSON_AddNumberToObject(o, "cost_e4", r->cost_e4);
		if (r->heat_rate_c != HIST_UNKNOWN_U16 && r->heat_rate_c != 0)
			cJSON_AddNumberToObject(o, "heat_rate_c", r->heat_rate_c);
		if (r->prefill_s != HIST_UNKNOWN_U16 && r->prefill_s > 1)
			cJSON_AddNumberToObject(o, "prefill_s", r->prefill_s);
		cJSON_AddItemToArray(arr, o);
	}
	free(recs);
	return api_send_json(req, j, NULL);
}

static esp_err_t history_clear_post(httpd_req_t *req)
{
	cJSON *j = cJSON_CreateObject();
	(void)req;

	monitor_history_clear(CMD_SRC_WEB);
	cJSON_AddBoolToObject(j, "ok", true);
	return api_send_json(req, j, NULL);
}

// ---- presets ----

static void add_presets_json(cJSON *j)
{
	struct presets p;
	char buf[PRESETS_BUF_MAX + 1];
	cJSON *arr = cJSON_AddArrayToObject(j, "presets");

	settings_get_str(SET_CUSTOM_PRESETS, buf, sizeof(buf));
	if (!presets_decode(buf, &p))
		presets_clear(&p);
	for (unsigned i = 0; i < p.count; i++) {
		cJSON *o = cJSON_CreateObject();
		cJSON_AddStringToObject(o, "name", p.p[i].name);
		cJSON_AddNumberToObject(o, "minutes", p.p[i].minutes);
		cJSON_AddNumberToObject(o, "temp", p.p[i].temp_c);
		cJSON_AddItemToArray(arr, o);
	}
}

static esp_err_t presets_get(httpd_req_t *req)
{
	cJSON *j = cJSON_CreateObject();
	add_presets_json(j);
	return api_send_json(req, j, NULL);
}

static esp_err_t presets_post(httpd_req_t *req)
{
	cJSON *b = api_recv_json(req), *j = cJSON_CreateObject();
	const cJSON *act = b ? cJSON_GetObjectItemCaseSensitive(b, "action") : NULL;
	const char *err = NULL;
	struct presets p;
	char buf[PRESETS_BUF_MAX + 1];

	settings_get_str(SET_CUSTOM_PRESETS, buf, sizeof(buf));
	if (!presets_decode(buf, &p))
		presets_clear(&p);
	if (!b || !cJSON_IsString(act)) {
		err = "body must be {\"action\":\"save\",\"name\":...,\"minutes\":n,\"temp\":n} or {\"action\":\"delete\",\"index\":n}";
	} else if (!strcmp(act->valuestring, "delete")) {
		const cJSON *ix = cJSON_GetObjectItemCaseSensitive(b, "index");
		int idx = cJSON_IsNumber(ix) ? (int)ix->valuedouble : -1;

		if (!presets_delete(&p, idx))
			err = "invalid index";
	} else if (!strcmp(act->valuestring, "save")) {
		const cJSON *nm = cJSON_GetObjectItemCaseSensitive(b, "name");
		const cJSON *ix = cJSON_GetObjectItemCaseSensitive(b, "index");
		int idx = cJSON_IsNumber(ix) ? (int)ix->valuedouble : -1;
		int min = json_u8(b, "minutes"), temp = json_u8(b, "temp");

		if (!cJSON_IsString(nm) || min < 0 || temp < 0) {
			err = "name, minutes and temp are required";
		} else if (presets_upsert(&p, idx, nm->valuestring, (uint8_t)min, (uint8_t)temp) < 0) {
			err = "invalid preset or list full";
		} else if (!presets_encode(&p, buf, sizeof(buf))) {
			err = "presets too long";
		} else if (settings_set_str(SET_CUSTOM_PRESETS, buf, SETTING_SRC_INTERNAL) != SETTINGS_OK) {
			err = "could not store";
		} else {
			evlog_esp(EV_PRESETS_CHANGE, p.count, CMD_SRC_WEB);
		}
	} else {
		err = "unknown action";
	}
	cJSON_Delete(b);
	if (err) {
		cJSON_Delete(j);
		return api_send_error(req, "400 Bad Request", err);
	}
	add_presets_json(j);
	return api_send_json(req, j, NULL);
}

// ---- tariff diagnostics ----

static esp_err_t tariff_get(httpd_req_t *req)
{
	struct tariff_plan plan;
	cJSON *j = cJSON_CreateObject(), *slots;
	char hex[TARIFF_MASK_HEX + 1];
	time_t now = time(NULL);

	tariff_state_plan(&plan);
	tariff_mask_format(plan.mask, hex);
	cJSON_AddNumberToObject(j, "source", plan.source);
	cJSON_AddStringToObject(j, "cheap_hours", hex);
	cJSON_AddNumberToObject(j, "updated_unix", plan.fc.updated_unix);
	slots = cJSON_AddArrayToObject(j, "slots");
	for (unsigned i = 0; i < plan.fc.count; i++) {
		const struct tariff_slot *sl = &plan.fc.slots[i];
		cJSON *o;

		if ((time_t)sl->end <= now)
			continue;
		o = cJSON_CreateObject();
		cJSON_AddNumberToObject(o, "start_unix", sl->start);
		cJSON_AddNumberToObject(o, "end_unix", sl->end);
		cJSON_AddNumberToObject(o, "price_eur", sl->price_e4 / 10000.0);
		cJSON_AddItemToArray(slots, o);
	}
	return api_send_json(req, j, NULL);
}

// ---- password ----

// {"password": "<new>"} sets or changes it, "" removes it; a set password is checked by the route auth
static esp_err_t password_post(httpd_req_t *req)
{
	cJSON *b, *p;
	const char *err = NULL;
	size_t n;

	b = api_recv_json(req);
	p = cJSON_GetObjectItem(b, "password");
	if (!cJSON_IsString(p)) {
		err = "body {\"password\": \"<new>\"}, empty removes it";
	} else if (!(n = strlen(p->valuestring))) {
		auth_clear();
	} else if (n < AUTH_PASS_MIN || n > AUTH_PASS_MAX) {
		err = "password length 8..63";
	} else if (!auth_set(p->valuestring)) {
		err = "password not stored";
	}
	if (cJSON_IsString(p))
		mbedtls_platform_zeroize(p->valuestring, strlen(p->valuestring));
	cJSON_Delete(b);
	if (err)
		return api_send_error(req, "400 Bad Request", err);
	b = cJSON_CreateObject();
	cJSON_AddBoolToObject(b, "ok", true);
	cJSON_AddBoolToObject(b, "password_set", auth_is_set());
	return api_send_json(req, b, NULL);
}

// ---- log ----

static void log_rec(const struct evlog_rec *r, void *arg)
{
	char text[200];
	size_t n = evlog_format(r, text, sizeof(text));
	cJSON *o = cJSON_CreateObject();

	if (n && n < sizeof(text) && text[n - 1] == '\n')
		text[n - 1] = 0;
	cJSON_AddNumberToObject(o, "seq", r->seq);
	cJSON_AddNumberToObject(o, "boot", r->esp_boot);
	if (r->flags & EVLOG_TIME_UNIX)
		cJSON_AddNumberToObject(o, "unix", r->time);
	else
		cJSON_AddNumberToObject(o, "up_ms", r->time);
	cJSON_AddStringToObject(o, "src", NAME(src_names, r->src));
	cJSON_AddNumberToObject(o, "code", r->code);
	cJSON_AddNumberToObject(o, "a", r->a);
	cJSON_AddNumberToObject(o, "b", r->b);
	cJSON_AddStringToObject(o, "text", text);
	stream_elem(arg, o);
}

static esp_err_t log_get(httpd_req_t *req)
{
	struct stream st = { .req = req };
	int n = query_int(req, "n", LOG_DEFAULT);

	evlog_each_latest(n > 0 && n <= LOG_MAX ? n : LOG_DEFAULT, log_rec, &st);
	return stream_end(&st);
}

// ---- web UI ----

esp_err_t api_send_page(httpd_req_t *req, const char *gz, size_t len)
{
	httpd_resp_set_type(req, "text/html");
	httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
	httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
	return httpd_resp_send(req, gz, len);
}

static esp_err_t page_get(httpd_req_t *req)
{
	if (portal_redirect_ap(req))
		return ESP_OK;
	return api_send_page(req, page_start, page_end - page_start);
}

void api_register(void)
{
	web_register("/", HTTP_GET, page_get, WEB_AUTH);
	web_register("/api/status", HTTP_GET, status_get, WEB_AUTH);
	web_register("/api/start", HTTP_POST, start_post, WEB_AUTH | WEB_JSON);
	web_register("/api/schedule", HTTP_POST, schedule_post, WEB_AUTH | WEB_JSON);
	for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
		static char uris[sizeof(commands) / sizeof(commands[0])][32];

		snprintf(uris[i], sizeof(uris[i]), "/api/%s", commands[i].name);
		web_register(uris[i], HTTP_POST, command_post, WEB_AUTH | WEB_JSON);
	}
	web_register("/api/settings", HTTP_GET, settings_get_handler, WEB_AUTH);
	web_register("/api/settings", HTTP_POST, settings_post, WEB_AUTH | WEB_JSON);
	web_register("/api/log", HTTP_GET, log_get, WEB_AUTH);
	web_register("/api/password", HTTP_POST, password_post, WEB_AUTH | WEB_JSON);
	web_register("/api/cassette", HTTP_GET, cassette_get, WEB_AUTH);
	web_register("/api/cassette/rewind", HTTP_POST, rewind_post, WEB_AUTH | WEB_JSON);
	web_register("/api/sound", HTTP_POST, sound_post, WEB_AUTH | WEB_JSON);
	web_register("/api/pumps", HTTP_GET, pumps_get_handler, WEB_AUTH);
	web_register("/api/history", HTTP_GET, history_get, WEB_AUTH);
	web_register("/api/history/clear", HTTP_POST, history_clear_post, WEB_AUTH | WEB_JSON);
	web_register("/api/presets", HTTP_GET, presets_get, WEB_AUTH);
	web_register("/api/presets", HTTP_POST, presets_post, WEB_AUTH | WEB_JSON);
	web_register("/api/tariff", HTTP_GET, tariff_get, WEB_AUTH);
	debug_register();
}
