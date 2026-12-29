#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cycles.h"
#include "link_msg.h"
#include "mqtt_ha.h"

// Templates render "None" for missing values: Home Assistant shows those as unknown. Booleans render as
// "True"/"False".
#define STATE(tpl)	"\"stat_t\":\"~/state\",\"val_tpl\":\"" tpl "\""
#define STATSD(tpl)	"\"stat_t\":\"~/stats\",\"val_tpl\":\"" tpl "\""
#define ATTR(tpl)	",\"json_attr_t\":\"~/state\",\"json_attr_tpl\":\"{{ {" tpl "}|tojson }}\""
#define CMD(name)	"\"cmd_t\":\"~/cmd/" name "\""
#define BOOL		",\"pl_on\":\"True\",\"pl_off\":\"False\""
#define CLASS(c)	",\"dev_cla\":\"" c "\""
#define ICON(i)		",\"ic\":\"mdi:" i "\""
#define DIAG		",\"ent_cat\":\"diagnostic\""
#define CART		"value_json.cassette and value_json.cassette.present"

enum activity {
	ACT_IDLE,
	ACT_WAITING,
	ACT_RUNNING,
	ACT_PAUSED,
	ACT_DOOR_OPEN,
	ACT_TANK_NOT_FULL,
	ACT_CANCELLING,
	ACT_FAULT,
	ACT_NO_LINK,
	ACT_COUNT
};

static const char *const activities[ACT_COUNT] = {
	[ACT_IDLE] = "idle", [ACT_WAITING] = "waiting", [ACT_RUNNING] = "running", [ACT_PAUSED] = "paused", [ACT_DOOR_OPEN] = "door_open",
	[ACT_TANK_NOT_FULL] = "tank_not_full", [ACT_CANCELLING] = "cancelling", [ACT_FAULT] = "fault",
	[ACT_NO_LINK] = "no_link",
};

enum options {
	OPT_NONE,
	OPT_ACTIVITY,
	OPT_CYCLES,
};

struct entity {
	const char *comp;
	const char *obj;
	const char *name;
	const char *avail;		// second availability topic, NULL: device availability only
	enum options ops;
	const char *extra;
};

static const struct entity entities[] = {
	{ "sensor", "state", "State", NULL, OPT_ACTIVITY,
	  STATE("{{value_json.activity}}") CLASS("enum") ICON("dishwasher")
	  ATTR("'cycle':value_json.recipe|default(None),'phase':value_json.phase_type|default(None)") },
	{ "sensor", "remaining", "Remaining time", NULL, OPT_NONE,
	  STATE("{{((value_json.remaining|default(0))/60)|round(0,'ceil')|int}}") CLASS("duration")
	  ",\"unit_of_meas\":\"min\"" },
	{ "sensor", "finish", "Finish time", NULL, OPT_NONE,
	  STATE("{{value_json.finish_unix|int|timestamp_custom('%Y-%m-%dT%H:%M:%S+00:00',false)"
		" if value_json.finish_unix is defined else None}}") CLASS("timestamp") },
	{ "sensor", "temperature", "Water temperature", NULL, OPT_NONE,
	  STATE("{{value_json.temp|default(None)}}") CLASS("temperature")
	  ",\"unit_of_meas\":\"°C\",\"stat_cla\":\"measurement\"" DIAG },
	{ "sensor", "cassette", "Cassette type", NULL, OPT_NONE,
	  STATE("{{'reservoir' if value_json.reservoir else value_json.cassette.type if " CART " else 'none'}}") DIAG },
	{ "sensor", "cassette_remaining", "Cassette remaining", NULL, OPT_NONE,
	  STATE("{{value_json.reservoir.count if value_json.reservoir else value_json.cassette.count if " CART
		" else None}}") ICON("counter") },
	{ "binary_sensor", "door", "Door", NULL, OPT_NONE,
	  STATE("{{value_json.door_open|default(None)}}") BOOL CLASS("door") },
	{ "sensor", "water_tank", "Water tank", NULL, OPT_NONE,
	  STATE("{{('Full' if value_json.tank_full else 'Not full') if value_json.tank_full is defined else None}}")
	  ICON("water") },
	{ "sensor", "fault_text", "Fault", NULL, OPT_NONE,
	  STATE("{{value_json.fault_text|default('No fault')}}") ICON("alert-circle-outline")
	  ATTR("'code':value_json.fault|default(None)") },
	{ "select", "cycle_select", "Cycle", NULL, OPT_CYCLES, CMD("cycle") ",\"stat_t\":\"~/cycle\"" },
	{ "button", "start", "Start", MQTT_START_AVAIL, OPT_NONE, CMD("start") ICON("play") },
	{ "button", "cancel", "Cancel", MQTT_CANCEL_AVAIL, OPT_NONE, CMD("cancel") ICON("stop") },
	{ "button", "fill", "Fill tank", MQTT_FILL_AVAIL, OPT_NONE, CMD("fill") ICON("water") },
	{ "datetime", "scheduled_start", "Scheduled start", MQTT_SCHEDULE_AVAIL, OPT_NONE,
	  CMD("schedule_start")
	  "," STATE("{{(value_json.start_unix|int|timestamp_custom('%Y-%m-%dT%H:%M:%S+00:00',false))"
		   " if value_json.activity == 'waiting' and value_json.start_unix is defined else None}}")
	  ICON("calendar-clock") },
	{ "datetime", "scheduled_finish", "Scheduled finish", MQTT_SCHEDULE_AVAIL, OPT_NONE,
	  CMD("schedule_finish")
	  "," STATE("{{(value_json.finish_unix|int|timestamp_custom('%Y-%m-%dT%H:%M:%S+00:00',false))"
		   " if value_json.activity == 'waiting' and value_json.finish_unix is defined else None}}")
	  ICON("calendar-clock") },
	{ "update", "firmware", "Firmware", NULL, OPT_NONE,
	  "\"stat_t\":\"~/" MQTT_UPDATE_STATE "\"," CMD("update_install") ",\"pl_inst\":\"install\""
	  CLASS("firmware") ",\"tit\":\"openrinse\"" },
	{ "sensor", "cycles_total", "Total cycles", NULL, OPT_NONE,
	  STATSD("{{value_json.totals.cycles}}") ",\"stat_cla\":\"total_increasing\"" ICON("counter") },
	{ "sensor", "water_total", "Total water", NULL, OPT_NONE,
	  STATSD("{{(value_json.totals.water_ml|default(0))/1000}}") ",\"unit_of_meas\":\"L\",\"dev_cla\":\"water\",\"stat_cla\":\"total_increasing\"" ICON("water") },
	{ "sensor", "energy_total", "Total energy", NULL, OPT_NONE,
	  STATSD("{{(value_json.totals.energy_wh|default(0))/1000}}") ",\"unit_of_meas\":\"kWh\",\"dev_cla\":\"energy\",\"stat_cla\":\"total_increasing\"" ICON("flash") },
	{ "sensor", "cost_total", "Total cost", NULL, OPT_NONE,
	  STATSD("{{(value_json.totals.cost_e4|default(0))/10000}}") ",\"unit_of_meas\":\"EUR\",\"dev_cla\":\"monetary\",\"stat_cla\":\"total_increasing\"" ICON("currency-eur") },
	{ "sensor", "maintenance_cycles", "Cycles since cleaning", NULL, OPT_NONE,
	  STATSD("{{value_json.maintenance.cycles}}") ATTR("'interval':value_json.maintenance.interval|default(None),'last_reset':value_json.maintenance.last_reset_unix|default(None)") ICON("broom") },
	{ "binary_sensor", "maintenance_due", "Maintenance due", NULL, OPT_NONE,
	  STATSD("{{value_json.maintenance.due}}") BOOL ICON("broom") },
	{ "binary_sensor", "health_warning", "Health warning", NULL, OPT_NONE,
	  STATSD("{{value_json.health.warning}}") BOOL ATTR("'issues':value_json.health.issues|default(None)") ICON("stethoscope") },
	{ "sensor", "heating_rate", "Heating rate", NULL, OPT_NONE,
	  STATSD("{{value_json.health.heat_rate_c if value_json.health.heat_rate_c is defined else None}}")
	  ",\"unit_of_meas\":\"K/min\",\"stat_cla\":\"measurement\"" DIAG ICON("thermometer") },
	{ "sensor", "fill_time", "Fill time", NULL, OPT_NONE,
	  STATSD("{{value_json.health.prefill_s if value_json.health.prefill_s is defined else None}}")
	  ",\"unit_of_meas\":\"s\",\"stat_cla\":\"measurement\"" DIAG ICON("water") },
	{ "button", "maintenance_reset", "Reset maintenance", NULL, OPT_NONE,
	  CMD("maintenance_reset") ICON("broom") },
};

#define ENTITY_COUNT	(sizeof(entities) / sizeof(entities[0]))

struct out {
	char *buf;
	size_t len, n;
	bool overflow;
};

static void put(struct out *o, const char *fmt, ...)
{
	va_list ap;
	int r;

	if (o->overflow)
		return;
	va_start(ap, fmt);
	r = vsnprintf(o->buf + o->n, o->len - o->n, fmt, ap);
	va_end(ap);
	if (r < 0 || (size_t)r >= o->len - o->n)
		o->overflow = true;
	else
		o->n += r;
}

unsigned mqtt_ha_count(void)
{
	return ENTITY_COUNT;
}

bool mqtt_ha_uses_cycles(unsigned i)
{
	return i < ENTITY_COUNT && entities[i].ops == OPT_CYCLES;
}

static bool config_topic(const char *comp, const char *obj, const struct mqtt_dev *d, char *topic, size_t len)
{
	int n = snprintf(topic, len, "%s/%s/" MQTT_ROOT "_%s/%s/config", d->prefix, comp, d->id, obj);

	return n > 0 && (size_t)n < len;
}

bool mqtt_ha_topic(unsigned i, const struct mqtt_dev *d, char *topic, size_t len)
{
	return i < ENTITY_COUNT && config_topic(entities[i].comp, entities[i].obj, d, topic, len);
}

static void put_options(struct out *o, enum options ops, uint32_t hidden)
{
	bool first = true;

	put(o, ",\"ops\":[");
	if (ops == OPT_ACTIVITY)
		for (unsigned a = 0; a < ACT_COUNT; a++)
			put(o, "%s\"%s\"", a ? "," : "", activities[a]);
	else
		for (unsigned p = 0; p < CYC_COUNT; p++) {
			unsigned c = cycle_at(p);

			if ((hidden >> c & 1) || cycle_is_maintenance(c))
				continue;
			put(o, "%s\"%s\"", first ? "" : ",", cycle_get(c)->name);
			first = false;
		}
	put(o, "]");
}

static void put_availability(struct out *o, const char *avail)
{
	if (avail)
		put(o, "\"avty\":[{\"t\":\"~/availability\"},{\"t\":\"~/%s\"}],\"avty_mode\":\"all\",", avail);
	else
		put(o, "\"avty_t\":\"~/availability\",");
}

int mqtt_ha_config(unsigned i, const struct mqtt_dev *d, char *buf, size_t len)
{
	struct out o = { buf, len, 0, false };
	const struct entity *e;

	if (i >= ENTITY_COUNT || !len)
		return -1;
	e = &entities[i];
	put(&o, "{\"~\":\"" MQTT_ROOT "/%s\",\"name\":\"%s\",\"uniq_id\":\"" MQTT_ROOT "_%s_%s\",",
	    d->id, e->name, d->id, e->obj);
	put_availability(&o, e->avail);
	put(&o, "%s", e->extra);
	if (e->ops != OPT_NONE)
		put_options(&o, e->ops, d->hidden_cycles);
	put(&o, ",\"dev\":{\"ids\":[\"%s\"],\"name\":\"%s\",\"mf\":\"openrinse\",\"mdl\":\"Smart dishwasher\","
		"\"sw\":\"%s\",\"cu\":\"http://%s.local/\"}}", d->host, d->host, d->sw, d->host);
	return o.overflow ? -1 : (int)o.n;
}

const char *mqtt_ha_activity(const struct mqtt_machine *m)
{
	if (!m->valid)
		return activities[ACT_NO_LINK];
	switch (m->state) {
	case LINK_ST_IDLE:
		return activities[m->fault ? ACT_FAULT : m->waiting ? ACT_WAITING : ACT_IDLE];
	case LINK_ST_PREFILL:
	case LINK_ST_RUNNING:
		return activities[ACT_RUNNING];
	case LINK_ST_PAUSED:
		return activities[m->pause == LINK_PAUSE_DOOR ? ACT_DOOR_OPEN :
				  m->pause == LINK_PAUSE_WATER ? ACT_TANK_NOT_FULL : ACT_PAUSED];
	case LINK_ST_CANCELLING:
		return activities[ACT_CANCELLING];
	default:
		return activities[ACT_NO_LINK];
	}
}

// fault: unacknowledged fault other than the interrupted notice (mqtt.c)
const char *mqtt_ha_start_block(const struct mqtt_machine *m)
{
	if (!m->valid)
		return "no link";
	if (m->busy)
		return "update";
	if (m->state != LINK_ST_IDLE)
		return "cycle running";
	if (m->waiting)
		return "start waiting";
	if (m->fault)
		return "fault";
	if (!m->remote_start)
		return "remote start disabled";
	if (m->inputs & LINK_IN_DOOR_OPEN)
		return "door open";
	if (!m->supply && !(m->inputs & LINK_IN_TANK_FULL))
		return "tank not full";
	return NULL;
}

bool mqtt_ha_can_cancel(const struct mqtt_machine *m)
{
	return m->valid && (m->waiting || m->state == LINK_ST_PREFILL || m->state == LINK_ST_RUNNING ||
			    m->state == LINK_ST_PAUSED);
}

bool mqtt_ha_can_fill(const struct mqtt_machine *m)
{
	return m->valid && m->supply && m->state == LINK_ST_IDLE && !m->waiting && !m->busy && !m->fault &&
	       !(m->inputs & LINK_IN_DOOR_OPEN);
}

bool mqtt_ha_can_schedule(const struct mqtt_machine *m)
{
	return m->valid && m->time_valid && m->state == LINK_ST_IDLE && !m->waiting && !m->busy && !m->fault &&
	       m->remote_start && !(m->inputs & LINK_IN_DOOR_OPEN);
}

int mqtt_ha_cycle_find(const char *s)
{
	for (unsigned c = 0; c < CYC_COUNT; c++)
		if (!strcmp(s, cycle_get(c)->name))
			return c;
	return cycle_find(s);
}

static bool host_char(char c)
{
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-';
}

bool mqtt_uri_valid(const char *s)
{
	const char *p;
	char *end;
	unsigned long port;

	if (!*s)
		return true;
	if (!strncmp(s, "mqtt://", 7))
		p = s + 7;
	else if (!strncmp(s, "mqtts://", 8))
		p = s + 8;
	else
		return false;
	if (!host_char(*p))
		return false;
	while (host_char(*p))
		p++;
	if (!*p)
		return true;
	if (*p != ':' || p[1] < '0' || p[1] > '9')
		return false;
	port = strtoul(p + 1, &end, 10);
	return !*end && port >= 1 && port <= 65535;
}

static bool prefix_char(char c)
{
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
}

bool mqtt_prefix_valid(const char *s)
{
	size_t n = strlen(s);

	if (!n || n > MQTT_PREFIX_MAX || s[0] == '/' || s[n - 1] == '/')
		return false;
	for (size_t i = 0; i < n; i++)
		if (!prefix_char(s[i]) && !(s[i] == '/' && s[i + 1] != '/'))
			return false;
	return true;
}
