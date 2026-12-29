// Command layer: the single entry for machine commands from the device UI, web UI and MQTT.
// Permission rules are applied here; commands run one at a time in the commands task (link transactions, cassette
// EEPROM access, recipe upload).
//
// Rules:
// - CMD_START and CMD_START_NOW from a network source only with SET_REMOTE_START on.
// - CMD_FILL only when SET_FILL is fixed supply and the machine is idle with no held start; runs the tank-only
//   recipe (LINK_RCP_TANK) to fill the tank before a cycle.
// - CMD_START inside a do-not-disturb time (SET_DND, valid wall time, STM32 idle) is held and sent when the time
//   has ended. The tank is filled when the start is held (LINK_RCP_TANK; refused: not held): the held start is
//   sent only with the tank full, and a refusal (tank, door open, fault) ends the wait. While a start is held: a
//   further CMD_START is refused, CMD_START_NOW sends it, CMD_CANCEL drops it and cancels a running tank fill
//   or drain, CMD_REBOOT, CMD_FW_SWITCH and ESP updates are refused.
// - CMD_SCHEDULE (delayed start; remote: needs SET_REMOTE_START) needs valid wall time (CMD_ERR_TIME), STM32
//   idle, no held start and the door closed; the planned start must be in the future. The tank is filled when
//   the schedule is set (tank_fill; refused: not scheduled), then the start is held until the planned time and
//   stored in SET_SCHEDULE_CYCLE / SET_SCHEDULE_START, restored after a restart. At the planned time it is
//   launched when idle with the door closed and the tank full; otherwise it keeps waiting. A new fault ends
//   the hold (WAIT_END_FAULT). Do not disturb does not delay or refuse it.
// - All commands except CMD_CART_READ refused while the STM32 is being updated or an ESP image is written.
// - All commands except CMD_CART_READ, CMD_STM32_UPDATE and CMD_REBOOT refused while the STM32 is incompatible.
// - CMD_STM32_UPDATE and CMD_REBOOT refused while a cycle runs; CMD_REBOOT also during an STM32 update.
// - Pause, resume, cancel, door release, drain and LED are allowed from every source.
// - CMD_AUTH_RESET from the device only, in every state.
// - CMD_FW_SWITCH from the device only, as CMD_REBOOT otherwise.
// - SETTING_CONFIRM settings from network sources need a device confirmation (settings.c); ESP updates: update.h.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

#include "cart.h"
#include "cycles.h"
#include "link_msg.h"
#include "schedule.h"

// Stored in the event log: append only
enum cmd_src {
	CMD_SRC_DEVICE,
	CMD_SRC_WEB,
	CMD_SRC_MQTT,
};

#define CMD_SRC_REMOTE(src)	((src) != CMD_SRC_DEVICE)

enum cmd_type {
	CMD_START,
	CMD_PAUSE,
	CMD_RESUME,
	CMD_CANCEL,
	CMD_DOOR_RELEASE,		// 600 ms pulse (stock)
	CMD_DRAIN,			// built-in drain recipe, offered after an interrupted cycle
	CMD_CART_READ,
	CMD_CART_REWIND,
	CMD_LED,
	CMD_STM32_UPDATE,		// embedded image
	CMD_REBOOT,			// ESP restart
	CMD_AUTH_RESET,			// web password deleted (NVS write in the commands task)
	CMD_FW_SWITCH,			// ESP restart with the image in the other OTA slot
	CMD_START_NOW,			// starts the held CMD_START
	CMD_FILL,			// fixed supply: fill the tank only (LINK_RCP_TANK)
	CMD_SCHEDULE,			// delayed start: fill the tank if needed, hold the start until the planned time
	CMD_MAINT_RESET,		// clear the filter/heating pad cycle counter
	CMD_COUNT
};

#define CMD_FILL_SETTING	0xff	// CMD_START: fill mode from SET_FILL

struct cmd_req {
	uint8_t type;			// enum cmd_type
	union {
		struct {
			struct cycle_sel sel;
			uint8_t fill;	// LINK_FILL_NV, LINK_FILL_YV or CMD_FILL_SETTING
		} start;
		struct {
			struct cycle_sel sel;
			time_t target;	// start time or finish time (Unix time)
			uint8_t mode;	// enum schedule_mode
		} schedule;
		struct link_led led;
	};
};

enum cmd_res {
	CMD_OK = 0,
	CMD_ERR_REMOTE_START,		// network start with SET_REMOTE_START off
	CMD_ERR_BUSY,			// queue full
	CMD_ERR_STATE,			// not allowed in the current state (see rules)
	CMD_ERR_PARAM,
	CMD_ERR_INCOMPATIBLE,		// STM32 protocol differs
	CMD_ERR_LINK,			// STM32 refused or did not reply; detail in link_res
	CMD_ERR_CART,			// cassette access failed; detail in cart_res
	CMD_ERR_UPDATE,			// STM32 updater or ESP image switch refused; detail in upd_err
	CMD_ERR_TIMEOUT,		// cmd_run: no result within the caller's timeout
	CMD_ERR_SOURCE,			// not allowed from this source
	CMD_ERR_TANK,			// held start: tank not full when the do-not-disturb time ended
	CMD_ERR_FILL,			// CMD_FILL: fill mode is not fixed supply
	CMD_ERR_TIME,			// CMD_SCHEDULE: wall time not valid (NTP)
	CMD_ERR_TARIFF,			// no tariff source/price slot for the requested window
};

// Why a start is held
enum cmd_wait_kind {
	WAIT_KIND_DND,			// do not disturb: released when the DND time ends; RAM only
	WAIT_KIND_SCHEDULE,		// delayed start: released at the planned time; persisted (SET_SCHEDULE_*)
};

// Held start
struct cmd_wait {
	bool active;
	uint8_t kind;			// enum cmd_wait_kind
	struct cycle_sel sel;
	time_t start;			// planned start; 0: as soon as the STM32 is idle
};

// Stored in the event log: append only
enum cmd_wait_end {
	WAIT_END_TIME,			// started
	WAIT_END_NOW,			// started by CMD_START_NOW; b: enum cmd_src
	WAIT_END_CANCEL,		// b: enum cmd_src
	WAIT_END_REFUSED,		// start refused; b: enum cmd_res
	WAIT_END_FAULT,			// fault raised while waiting; b: code
};

struct cmd_done {
	uint32_t ticket;
	uint8_t type;
	uint8_t src;
	uint8_t res;			// enum cmd_res
	int8_t link_res;		// enum link_result or LINKM_ERR_*
	uint8_t cart_res;		// enum cart_res
	uint8_t upd_err;		// enum stm32_upd_err, CMD_FW_SWITCH: enum update_err
	bool held;			// CMD_START: waiting (cmd_waiting), nothing sent
	struct cart_start start;	// CMD_START
	struct cart_info ci;		// CMD_CART_READ, CMD_CART_REWIND
};

void cmd_init(void);

// Checks the rules and queues the command; does not block. Returns CMD_OK and the ticket, or the refusal. The
// result is reported through cmd_last_src().
int cmd_submit(const struct cmd_req *rq, enum cmd_src src, uint32_t *ticket);

// Submits and waits for the result (network tasks only)
int cmd_run(const struct cmd_req *rq, enum cmd_src src, int timeout_ms, struct cmd_done *out);

// Held start; w optional. A refusal of the held start is reported as a CMD_START result of its source
bool cmd_waiting(struct cmd_wait *w);

// Last completed command of one source: not replaced by commands of other sources
void cmd_last_src(enum cmd_src src, struct cmd_done *d);

// ok, result, link and cassette fields of a command result (HTTP API, MQTT)
struct cJSON;
void cmd_result_json(struct cJSON *j, int res, const struct cmd_done *d);
const char *cmd_res_str(int res);
const char *cmd_type_str(int type);
