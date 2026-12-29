#include <string.h>

#include "cJSON.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include "app.h"
#include "auth.h"
#include "board.h"
#include "commands.h"
#include "evlog.h"
#include "link_master.h"
#include "monitor.h"
#include "tariff_state.h"
#include "lock.h"
#include "settings.h"
#include "stm32_update.h"
#include "update.h"
#include "wallclock.h"

#define QUEUE_LEN		4
#define DONE_RING		8
#define SRC_COUNT		(CMD_SRC_MQTT + 1)
#define LINK_TIMEOUT_MS		1000
#define DOOR_RELEASE_MS		600	// stock
#define REBOOT_DELAY_MS		300	// lets the caller send its reply
#define CART_POLL_MS		3000	// no presence input: the cassette is detected by reading its EEPROM

struct item {
	struct cmd_req rq;
	uint8_t src;
	uint32_t ticket;
};

static QueueHandle_t q;
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static uint32_t next_ticket;
static struct cmd_done last_src[SRC_COUNT];
static struct cmd_done ring[DONE_RING];
static struct item held;		// commands task only
static uint8_t held_fault;		// STATUS fault code when the start was held
static struct cmd_wait waiting;

static bool idle(const struct linkm_snapshot *s);

// Resolves a schedule target to the planned start epoch. CHEAPEST uses the configured tariff source/forecast.
static int schedule_plan(const struct cmd_req *rq, time_t now, time_t *plan)
{
	unsigned dur = cycle_duration_s(&rq->schedule.sel);

	if (rq->schedule.mode == SCHEDULE_START) {
		*plan = rq->schedule.target;
		return CMD_OK;
	}
	if (rq->schedule.mode == SCHEDULE_FINISH) {
		*plan = sched_planned_start(SCHEDULE_FINISH, rq->schedule.target, dur);
		return CMD_OK;
	}
	if (rq->schedule.mode == SCHEDULE_CHEAPEST) {
		static struct tariff_plan tplan;	// too large for the task stack

		tariff_state_plan(&tplan);
		if (tplan.source == TARIFF_SOURCE_OFF)
			return CMD_ERR_TARIFF;
		if (!tariff_cheapest_start(&tplan, now, rq->schedule.target, dur, plan))
			return CMD_ERR_TARIFF;
		return CMD_OK;
	}
	return CMD_ERR_PARAM;
}

static int check(const struct cmd_req *rq, enum cmd_src src)
{
	struct linkm_snapshot s;

	bool start = rq->type == CMD_START || rq->type == CMD_START_NOW || rq->type == CMD_SCHEDULE;

	struct cmd_wait w = { 0 };

	if (start && CMD_SRC_REMOTE(src) && !settings_get(SET_REMOTE_START)) {
		cmd_waiting(&w);
		evlog_esp(EV_REMOTE_REFUSED, rq->type == CMD_START_NOW ? w.sel.id : rq->start.sel.id, 0);
		return CMD_ERR_REMOTE_START;
	}
	if (rq->type == CMD_AUTH_RESET)
		return src == CMD_SRC_DEVICE ? CMD_OK : CMD_ERR_SOURCE;
	if (rq->type == CMD_MAINT_RESET)
		return CMD_OK;
	if (rq->type == CMD_FW_SWITCH && src != CMD_SRC_DEVICE)
		return CMD_ERR_SOURCE;
	if (rq->type == CMD_CART_READ)
		return CMD_OK;
	if (stm32_update_busy() || update_busy())
		return CMD_ERR_STATE;
	linkm_get(&s);
	if (rq->type == CMD_FILL) {
		if (settings_get(SET_FILL) != LINK_FILL_YV)
			return CMD_ERR_FILL;
		if (!idle(&s) || cmd_waiting(NULL))
			return CMD_ERR_STATE;
	}
	if (rq->type == CMD_SCHEDULE) {
		time_t plan;
		int res;

		if (!wallclock_valid())
			return CMD_ERR_TIME;
		if (!idle(&s) || cmd_waiting(NULL) || (s.st.inputs & LINK_IN_DOOR_OPEN))
			return CMD_ERR_STATE;
		res = schedule_plan(rq, time(NULL), &plan);
		if (res != CMD_OK)
			return res;
		if (plan <= time(NULL))
			return CMD_ERR_PARAM;
	}
	if (rq->type == CMD_REBOOT || rq->type == CMD_FW_SWITCH)
		return linkm_snap_running(&s) || cmd_waiting(NULL) ? CMD_ERR_STATE : CMD_OK;
	if (rq->type == CMD_STM32_UPDATE)
		return linkm_snap_running(&s) ? CMD_ERR_STATE : CMD_OK;
	return s.incompatible ? CMD_ERR_INCOMPATIBLE : CMD_OK;
}

static bool params_valid(const struct cmd_req *rq)
{
	const struct cycle_sel *sel = &rq->start.sel;
	uint8_t fill = rq->start.fill;

	if (rq->type >= CMD_COUNT)
		return false;
	if (rq->type == CMD_SCHEDULE) {
		const struct cycle_sel *sel = &rq->schedule.sel;

		if (sel->id >= CYC_COUNT || (sel->id == CYC_CUSTOM && !custom_valid(sel->minutes, sel->temp_c)))
			return false;
		return rq->schedule.mode <= SCHEDULE_CHEAPEST;
	}
	if (rq->type != CMD_START)
		return true;
	if (sel->id >= CYC_COUNT || (sel->id == CYC_CUSTOM && !custom_valid(sel->minutes, sel->temp_c)))
		return false;
	return fill == LINK_FILL_NV || fill == LINK_FILL_YV || fill == CMD_FILL_SETTING;
}

static uint8_t link_res(int res)
{
	if (res == LINK_RES_OK)
		return CMD_OK;
	return res == LINKM_ERR_INCOMPATIBLE ? CMD_ERR_INCOMPATIBLE : CMD_ERR_LINK;
}

static void link_cmd(struct cmd_done *d, uint8_t type, const uint8_t *p, uint8_t len)
{
	d->link_res = linkm_command(type, p, len, LINK_TIMEOUT_MS);
	d->res = link_res(d->link_res);
}

bool cmd_waiting(struct cmd_wait *w)
{
	bool active;

	LOCKED(active = waiting.active; if (w) *w = waiting);
	return active;
}

static void wait_set(const struct cmd_wait *w)
{
	LOCKED(waiting = *w);
	app_changed();
}

static void wait_end(uint8_t reason, uint32_t detail)
{
	struct cmd_wait w, none = { 0 };

	if (cmd_waiting(&w) && w.kind == WAIT_KIND_SCHEDULE) {
		struct cycle_sel none_sel = { .id = CYC_COUNT };

		settings_schedule_set(&none_sel);
		settings_set(SET_SCHEDULE_START, 0, SETTING_SRC_INTERNAL);
	}
	evlog_esp(EV_WAIT_END, reason, detail);
	wait_set(&none);
}

static bool idle(const struct linkm_snapshot *s)
{
	return s->up && s->status_valid && !s->incompatible && s->st.state == LINK_ST_IDLE;
}

static void launch(struct cmd_done *d, const struct cmd_req *rq, uint8_t src)
{
	uint8_t fill = rq->start.fill == CMD_FILL_SETTING ? settings_get(SET_FILL) : rq->start.fill;
	struct cart_dose dose = {
		.reservoir = settings_get(SET_RESERVOIR),
		.pct = { settings_get(SET_DOSE_DETERGENT_PCT), settings_get(SET_DOSE_RINSE_PCT) },
		.descaler = settings_get(SET_DESCALER),
	};
	enum cart_res cres;

	// cart_start() drops the pending counter update of the running cycle before the STM32 refuses
	if (linkm_cycle_running()) {
		d->link_res = LINK_RES_BAD_STATE;
		d->res = CMD_ERR_LINK;
		return;
	}
	cres = cart_start(&rq->start.sel, fill, &dose, &d->start);
	d->cart_res = cres;
	d->ci = d->start.ci;
	if (cres != CART_OK) {
		d->res = CMD_ERR_CART;
		return;
	}
	d->link_res = d->start.link_res;
	d->res = link_res(d->link_res);
	if (d->res == CMD_OK) {
		settings_set_recent_cycle(&rq->start.sel);
		monitor_note_start(&rq->start.sel, src);
	}
}

// The tank is filled when a held start is requested, not by the unattended start
static bool tank_fill(struct cmd_done *d, uint8_t fill, const struct linkm_snapshot *s)
{
	struct link_start ls = { .recipe = LINK_RCP_TANK, .fill = fill };
	uint8_t p[LINK_PAYLOAD_MAX];

	if (s->st.inputs & LINK_IN_TANK_FULL)
		return true;
	link_cmd(d, LINK_START, p, link_enc_start(&ls, p));
	return d->res == CMD_OK;
}

static void start(struct cmd_done *d, const struct item *it)
{
	const struct cmd_req *rq = &it->rq;
	uint8_t fill = rq->start.fill == CMD_FILL_SETTING ? settings_get(SET_FILL) : rq->start.fill;
	struct linkm_snapshot s;
	time_t end = wallclock_dnd_end();

	if (cmd_waiting(NULL)) {
		d->res = CMD_ERR_STATE;
		return;
	}
	linkm_get(&s);
	if (!end || !idle(&s)) {
		launch(d, rq, it->src);
		return;
	}
	if (!tank_fill(d, fill, &s))
		return;
	held = *it;
	held_fault = s.st.fault;
	wait_set(&(struct cmd_wait){ .active = true, .kind = WAIT_KIND_DND, .sel = rq->start.sel, .start = end });
	evlog_esp(EV_WAIT_START, rq->start.sel.id, it->src);
	d->held = true;
}

// Delayed start: fill the tank now if it is not full, then hold the start until the planned time
static void schedule_start(struct cmd_done *d, const struct item *it)
{
	const struct cmd_req *rq = &it->rq;
	struct linkm_snapshot s;
	time_t start;
	int pres = schedule_plan(rq, time(NULL), &start);

	if (pres != CMD_OK) {
		d->res = pres;
		return;
	}
	linkm_get(&s);
	if (!tank_fill(d, settings_get(SET_FILL), &s))
		return;
	held = *it;
	held.rq.type = CMD_START;
	held.rq.start.sel = rq->schedule.sel;
	held.rq.start.fill = CMD_FILL_SETTING;
	held_fault = s.st.fault;
	wait_set(&(struct cmd_wait){ .active = true, .kind = WAIT_KIND_SCHEDULE, .sel = rq->schedule.sel,
				     .start = start });
	settings_schedule_set(&rq->schedule.sel);
	settings_set(SET_SCHEDULE_START, (uint32_t)start, SETTING_SRC_INTERNAL);
	evlog_esp(EV_SCHEDULE_SET, rq->schedule.sel.id, it->src);
	d->held = true;
}

static void start_now(struct cmd_done *d, uint8_t src)
{
	if (!cmd_waiting(NULL)) {
		d->res = CMD_ERR_STATE;
		return;
	}
	launch(d, &held.rq, held.src);
	if (d->res == CMD_OK)
		wait_end(WAIT_END_NOW, src);
}

static void publish(const struct cmd_done *d)
{
	LOCKED(last_src[d->src] = *d; ring[d->ticket % DONE_RING] = *d);
	app_changed();
}

// Do not disturb: the held start is sent once the local time is outside SET_DND
static void dnd_tick(struct cmd_done *d, struct cmd_wait *w, const struct linkm_snapshot *s)
{
	time_t end = wallclock_dnd_end();

	if (end != w->start) {
		w->start = end;
		wait_set(w);
	}
	if (end || !idle(s) || stm32_update_busy() || update_busy())
		return;
	memset(d, 0, sizeof(*d));
	d->type = CMD_START;
	d->src = held.src;
	d->link_res = LINK_RES_OK;
	// The start is unattended: it must not fill the tank
	if (s->st.inputs & LINK_IN_TANK_FULL)
		launch(d, &held.rq, held.src);
	else
		d->res = CMD_ERR_TANK;
	if (d->res == CMD_OK) {
		wait_end(WAIT_END_TIME, 0);
		return;
	}
	wait_end(WAIT_END_REFUSED, d->res);
	LOCKED(d->ticket = ++next_ticket; if (!d->ticket) d->ticket = ++next_ticket);
	publish(d);
}

// Delayed start: launched at the planned time when the machine is idle, the door is closed and the tank is full;
// otherwise it keeps waiting
static void sched_tick(struct cmd_done *d, const struct cmd_wait *w, const struct linkm_snapshot *s)
{
	if (!idle(s) || stm32_update_busy() || update_busy())
		return;
	if (!w->start || time(NULL) < w->start)
		return;
	if ((s->st.inputs & LINK_IN_DOOR_OPEN) || !(s->st.inputs & LINK_IN_TANK_FULL))
		return;
	memset(d, 0, sizeof(*d));
	d->type = CMD_START;
	d->src = held.src;
	d->link_res = LINK_RES_OK;
	launch(d, &held.rq, held.src);
	if (d->res == CMD_OK) {
		wait_end(WAIT_END_TIME, 0);
		return;
	}
	wait_end(WAIT_END_REFUSED, d->res);
	LOCKED(d->ticket = ++next_ticket; if (!d->ticket) d->ticket = ++next_ticket);
	publish(d);
}

static void wait_tick(struct cmd_done *d)
{
	struct linkm_snapshot s;
	struct cmd_wait w;

	if (!cmd_waiting(&w))
		return;
	linkm_get(&s);
	if (s.up && s.status_valid && s.st.fault && s.st.fault != held_fault) {
		wait_end(WAIT_END_FAULT, s.st.fault);
		return;
	}
	if (w.kind == WAIT_KIND_SCHEDULE)
		sched_tick(d, &w, &s);
	else
		dnd_tick(d, &w, &s);
}

static void cancel(struct cmd_done *d, uint8_t src)
{
	bool wait = cmd_waiting(NULL);

	if (wait)
		wait_end(WAIT_END_CANCEL, src);
	if (!wait || linkm_cycle_running())
		link_cmd(d, LINK_CANCEL, NULL, 0);
}

static void cart_op(struct cmd_done *d, enum cart_res cres)
{
	d->cart_res = cres;
	d->res = cres == CART_OK ? CMD_OK : CMD_ERR_CART;
}

static void execute(const struct item *it, struct cmd_done *d)
{
	const struct cmd_req *rq = &it->rq;
	uint8_t p[LINK_PAYLOAD_MAX];

	switch (rq->type) {
	case CMD_START:
		start(d, it);
		break;
	case CMD_START_NOW:
		start_now(d, it->src);
		break;
	case CMD_PAUSE:
		link_cmd(d, LINK_PAUSE, NULL, 0);
		break;
	case CMD_RESUME:
		link_cmd(d, LINK_RESUME, NULL, 0);
		break;
	case CMD_CANCEL:
		cancel(d, it->src);
		break;
	case CMD_DOOR_RELEASE: {
		struct link_door_release dr = { .ms = DOOR_RELEASE_MS };

		link_cmd(d, LINK_DOOR_RELEASE, p, link_enc_door_release(&dr, p));
		break;
	}
	case CMD_DRAIN: {
		struct link_start ls = { .recipe = LINK_RCP_DRAIN };

		link_cmd(d, LINK_START, p, link_enc_start(&ls, p));
		break;
	}
	case CMD_FILL: {
		struct link_start ls = { .recipe = LINK_RCP_TANK, .fill = LINK_FILL_YV };

		link_cmd(d, LINK_START, p, link_enc_start(&ls, p));
		break;
	}
	case CMD_SCHEDULE:
		schedule_start(d, it);
		break;
	case CMD_MAINT_RESET:
		monitor_maintenance_reset(it->src);
		d->res = CMD_OK;
		break;
	case CMD_CART_READ:
		if (!settings_get(SET_RESERVOIR) && !settings_get(SET_IGNORE_CASSETTE))
			cart_op(d, cart_read(&d->ci));
		break;
	case CMD_CART_REWIND:
		if (settings_get(SET_RESERVOIR))
			cart_reservoir_reset(it->src);
		else if (!settings_get(SET_IGNORE_CASSETTE))
			cart_op(d, cart_rewind(&d->ci, it->src));
		break;
	case CMD_LED:
		link_cmd(d, LINK_LED, p, link_enc_led(&rq->led, p));
		break;
	case CMD_STM32_UPDATE:
		d->upd_err = stm32_update_request(true);
		d->res = d->upd_err == UPD_OK ? CMD_OK : CMD_ERR_UPDATE;
		break;
	case CMD_REBOOT:
		d->res = stm32_update_busy() || cmd_waiting(NULL) ? CMD_ERR_STATE : CMD_OK;
		break;
	case CMD_AUTH_RESET:
		auth_clear();
		break;
	case CMD_FW_SWITCH:
		if (cmd_waiting(NULL)) {
			d->res = CMD_ERR_STATE;
			break;
		}
		d->upd_err = update_switch_other();
		d->res = d->upd_err == UPDATE_OK ? CMD_OK : CMD_ERR_UPDATE;
		break;
	}
}

static void cart_poll(void)
{
	struct linkm_snapshot s;
	struct cart_info ci;

	linkm_get(&s);
	if (settings_get(SET_RESERVOIR) || settings_get(SET_IGNORE_CASSETTE))
		return;
	if (s.up && s.status_valid && s.st.state == LINK_ST_IDLE && !s.incompatible && !stm32_update_busy())
		cart_read(&ci);
}

static void cmd_task(void *arg)
{
	TickType_t polled = xTaskGetTickCount();
	struct item it;

	for (;;) {
		struct cmd_done d;
		TickType_t since = xTaskGetTickCount() - polled;
		TickType_t wait = since < pdMS_TO_TICKS(CART_POLL_MS) ? pdMS_TO_TICKS(CART_POLL_MS) - since : 0;

		// by time, not by idle queue: periodic commands (LED fades) would hold the poll off
		if (xQueueReceive(q, &it, wait) != pdTRUE) {
			cart_tick();
			cart_poll();
			wait_tick(&d);
			polled = xTaskGetTickCount();
			continue;
		}
		memset(&d, 0, sizeof(d));
		d.ticket = it.ticket;
		d.type = it.rq.type;
		d.src = it.src;
		d.link_res = LINK_RES_OK;
		execute(&it, &d);
		publish(&d);
		cart_tick();
		if ((d.type == CMD_REBOOT || d.type == CMD_FW_SWITCH) && d.res == CMD_OK) {
			vTaskDelay(pdMS_TO_TICKS(REBOOT_DELAY_MS));
			esp_restart();
		}
	}
}

void cmd_init(void)
{
	uint32_t sched = settings_get(SET_SCHEDULE_START);
	struct cycle_sel sel;

	settings_schedule_get(&sel);
	q = xQueueCreate(QUEUE_LEN, sizeof(struct item));
	// A delayed start set before the restart: held again, released at once when the time has passed
	if (sched && sel.id < CYC_COUNT && (sel.id != CYC_CUSTOM || custom_valid(sel.minutes, sel.temp_c))) {
		memset(&held, 0, sizeof(held));
		held.src = CMD_SRC_DEVICE;
		held.rq.type = CMD_START;
		held.rq.start.sel = sel;
		held.rq.start.fill = CMD_FILL_SETTING;
		waiting = (struct cmd_wait){ .active = true, .kind = WAIT_KIND_SCHEDULE, .sel = sel,
					     .start = (time_t)sched };
	}
	xTaskCreatePinnedToCore(cmd_task, "cmd", 4096, NULL, PRIO_CMD, NULL, CORE_APP);
}

int cmd_submit(const struct cmd_req *rq, enum cmd_src src, uint32_t *ticket)
{
	struct item it = { .rq = *rq, .src = src };
	int res;

	if ((unsigned)src >= SRC_COUNT || !params_valid(rq))
		return CMD_ERR_PARAM;
	res = check(rq, src);
	if (res != CMD_OK)
		return res;
	LOCKED(it.ticket = ++next_ticket; if (!it.ticket) it.ticket = ++next_ticket);
	if (xQueueSend(q, &it, 0) != pdTRUE)
		return CMD_ERR_BUSY;
	if (ticket)
		*ticket = it.ticket;
	return CMD_OK;
}

static bool find_done(uint32_t ticket, struct cmd_done *out)
{
	bool found;

	LOCKED(found = ring[ticket % DONE_RING].ticket == ticket; if (found) *out = ring[ticket % DONE_RING]);
	return found;
}

int cmd_run(const struct cmd_req *rq, enum cmd_src src, int timeout_ms, struct cmd_done *out)
{
	TickType_t t0 = xTaskGetTickCount(), limit = pdMS_TO_TICKS(timeout_ms);
	uint32_t ticket, seq = 0;
	int res = cmd_submit(rq, src, &ticket);

	memset(out, 0, sizeof(*out));
	out->type = rq->type;
	out->src = src;
	out->res = res;
	if (res != CMD_OK)
		return res;
	for (;;) {
		TickType_t used = xTaskGetTickCount() - t0;

		if (find_done(ticket, out))
			return out->res;
		if (used >= limit)
			break;
		app_wait(&seq, pdTICKS_TO_MS(limit - used));
	}
	out->res = CMD_ERR_TIMEOUT;
	return CMD_ERR_TIMEOUT;
}

void cmd_last_src(enum cmd_src src, struct cmd_done *d)
{
	if ((unsigned)src >= SRC_COUNT) {
		memset(d, 0, sizeof(*d));
		return;
	}
	LOCKED(*d = last_src[src]);
}

void cmd_result_json(struct cJSON *j, int res, const struct cmd_done *d)
{
	cJSON_AddBoolToObject(j, "ok", res == CMD_OK);
	cJSON_AddStringToObject(j, "result", d && d->held ? "waiting" : cmd_res_str(res));
	if (d && !d->held && (res == CMD_OK || res == CMD_ERR_LINK))
		cJSON_AddStringToObject(j, "link", linkm_result_str(d->link_res));
	if (d && res == CMD_ERR_CART)
		cJSON_AddStringToObject(j, "cassette", cart_res_str(d->cart_res));
}

const char *cmd_res_str(int res)
{
	static const enum str_id ids[] = {
		[CMD_OK]		= S_NONE,
		[CMD_ERR_REMOTE_START]	= S_ERR_REMOTE_START,
		[CMD_ERR_BUSY]		= S_ERR_BUSY,
		[CMD_ERR_STATE]		= S_ERR_STATE,
		[CMD_ERR_PARAM]		= S_ERR_PARAM,
		[CMD_ERR_INCOMPATIBLE]	= S_ERR_INCOMPATIBLE,
		[CMD_ERR_LINK]		= S_ERR_LINK,
		[CMD_ERR_CART]		= S_ERR_CART,
		[CMD_ERR_UPDATE]	= S_ERR_UPDATE,
		[CMD_ERR_TIMEOUT]	= S_ERR_TIMEOUT,
		[CMD_ERR_SOURCE]	= S_ERR_SOURCE,
		[CMD_ERR_TANK]		= S_ERR_TANK,
		[CMD_ERR_FILL]		= S_ERR_FILL,
		[CMD_ERR_TIME]		= S_ERR_TIME,
		[CMD_ERR_TARIFF]	= S_ERR_TARIFF,
	};

	if (res == CMD_OK)
		return "OK";
	return res > 0 && res < (int)(sizeof(ids) / sizeof(ids[0])) ? str(ids[res]) : "?";
}

const char *cmd_type_str(int type)
{
	static const char *const names[] = {
		[CMD_START]		= "start",
		[CMD_PAUSE]		= "pause",
		[CMD_RESUME]		= "resume",
		[CMD_CANCEL]		= "cancel",
		[CMD_DOOR_RELEASE]	= "door_release",
		[CMD_DRAIN]		= "drain",
		[CMD_CART_READ]		= "cart_read",
		[CMD_CART_REWIND]	= "cart_rewind",
		[CMD_LED]		= "led",
		[CMD_STM32_UPDATE]	= "stm32_update",
		[CMD_REBOOT]		= "reboot",
		[CMD_AUTH_RESET]	= "auth_reset",
		[CMD_FW_SWITCH]		= "fw_switch",
		[CMD_START_NOW]		= "start_now",
		[CMD_FILL]		= "fill",
		[CMD_SCHEDULE]		= "schedule",
		[CMD_MAINT_RESET]	= "maintenance_reset",
	};

	return type >= 0 && type < (int)(sizeof(names) / sizeof(names[0])) ? names[type] : "?";
}
