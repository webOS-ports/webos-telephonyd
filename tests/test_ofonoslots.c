/* @@@LICENSE
*
* Copyright (c) 2026 Herman van Hazendonk <github.com@herrie.org>
*
* Licensed under the Apache License, Version 2.0 (the "License");
* you may not use this file except in compliance with the License.
* You may obtain a copy of the License at
*
* http://www.apache.org/licenses/LICENSE-2.0
*
* Unless required by applicable law or agreed to in writing, software
* distributed under the License is distributed on an "AS IS" BASIS,
* WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
* See the License for the specific language governing permissions and
* limitations under the License.
*
* LICENSE@@@ */

/*
 * The ofono telephony driver keeping its SIM slots in step with the modems
 * of a fake ofono on a private bus.
 *
 * The driver numbers its slots in modem path order, so a modem that shows
 * up late with a lower path moves the others up. On a Mi A1 /ril_1 came up
 * first and was switched on as SIM 0; a minute later /ril_0 appeared, took
 * SIM 0 and was never switched on: the service had SIM 0 down as already
 * set up. The driver has to tell the service that a slot lost its modem
 * before it reports the new one, so that the service sets the new one up.
 *
 * The fake's modems are powered and offline and have no other interfaces
 * but, where a test gives it one, the SIM phonebook. It runs on a thread of
 * its own, as ofono is a process of its own.
 *
 * The luna side (telephonyservice.c) is replaced by the functions the
 * driver calls on it. Availability is recorded, and handled the way
 * telephonyservice.c does: a slot that becomes available and wasn't set up
 * yet is switched on through the driver's power_set.
 */

#include <stdlib.h>
#include <string.h>

#include <glib.h>
#include <gio/gio.h>

#include "telephonyservice.h"
#include "telephonydriver.h"

extern struct telephony_driver ofono_telephony_driver;

static const gchar fake_ofono_xml[] =
	"<node>"
	"  <interface name='org.ofono.Manager'>"
	"    <method name='GetModems'><arg type='a(oa{sv})' direction='out'/></method>"
	"    <signal name='ModemAdded'><arg type='o'/><arg type='a{sv}'/></signal>"
	"    <signal name='ModemRemoved'><arg type='o'/></signal>"
	"  </interface>"
	"  <interface name='org.ofono.Modem'>"
	"    <method name='GetProperties'><arg type='a{sv}' direction='out'/></method>"
	"    <method name='SetProperty'><arg type='s' direction='in'/><arg type='v' direction='in'/></method>"
	"    <signal name='PropertyChanged'><arg type='s'/><arg type='v'/></signal>"
	"  </interface>"
	"  <interface name='org.ofono.Phonebook'>"
	"    <method name='GetProperties'><arg type='a{sv}' direction='out'/></method>"
	"    <method name='GetEntries'><arg type='aa{sv}' direction='out'/></method>"
	"    <method name='AddEntry'><arg type='s' direction='in'/><arg type='s' direction='in'/>"
	"      <arg type='u' direction='out'/></method>"
	"    <method name='UpdateEntry'><arg type='u' direction='in'/><arg type='s' direction='in'/>"
	"      <arg type='s' direction='in'/></method>"
	"    <method name='DeleteEntry'><arg type='u' direction='in'/></method>"
	"  </interface>"
	"</node>";

#define N_MODEMS 2

struct fake_ofono {
	GMutex lock;
	GThread *thread;
	GMainContext *context;
	GMainLoop *loop;
	GDBusConnection *conn;
	GDBusNodeInfo *node;
	GArray *objects;		/* guint registration ids */

	gboolean listed[N_MODEMS];	/* in GetModems */
	gboolean online[N_MODEMS];	/* set through SetProperty */
	gboolean phonebook[N_MODEMS];	/* has org.ofono.Phonebook */
	/* the phonebook's last write: "method index name number" */
	gchar *last_write;
};

static struct fake_ofono fake;

/* n of /ril_<n>, or -1 for any other path */
static int modem_index(const gchar *path)
{
	if (g_str_equal(path, "/ril_0"))
		return 0;
	if (g_str_equal(path, "/ril_1"))
		return 1;
	return -1;
}

static GVariant *modem_interfaces(int n)
{
	static const gchar *const phonebook[] = { "org.ofono.Phonebook", NULL };

	return g_variant_new_strv(fake.phonebook[n] ? phonebook : NULL, fake.phonebook[n] ? 1 : 0);
}

/* org.ofono.Phonebook, on a modem that has one: one entry, Alice at 2;
 * AddEntry puts a new one at 5, and there is no entry 9 */
static void phonebook_method_call(const gchar *method, GVariant *params, GDBusMethodInvocation *invocation)
{
	GVariantBuilder b, entry;
	guint32 index = 0;
	const gchar *name = "", *number = "";

	if (g_str_equal(method, "GetProperties")) {
		g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
		g_variant_builder_add(&b, "{sv}", "Used", g_variant_new_uint32(1));
		g_variant_builder_add(&b, "{sv}", "Capacity", g_variant_new_uint32(250));
		g_variant_builder_add(&b, "{sv}", "NameLength", g_variant_new_uint32(14));
		g_variant_builder_add(&b, "{sv}", "NumberLength", g_variant_new_uint32(20));
		g_dbus_method_invocation_return_value(invocation, g_variant_new("(@a{sv})", g_variant_builder_end(&b)));
		return;
	}

	if (g_str_equal(method, "GetEntries")) {
		g_variant_builder_init(&b, G_VARIANT_TYPE("aa{sv}"));
		g_variant_builder_init(&entry, G_VARIANT_TYPE("a{sv}"));
		g_variant_builder_add(&entry, "{sv}", "Index", g_variant_new_uint32(2));
		g_variant_builder_add(&entry, "{sv}", "Name", g_variant_new_string("Alice"));
		g_variant_builder_add(&entry, "{sv}", "Number", g_variant_new_string("+31612345678"));
		g_variant_builder_add(&entry, "{sv}", "Email", g_variant_new_string("alice@example.org"));
		g_variant_builder_add_value(&b, g_variant_builder_end(&entry));
		g_dbus_method_invocation_return_value(invocation, g_variant_new("(@aa{sv})", g_variant_builder_end(&b)));
		return;
	}

	if (g_str_equal(method, "AddEntry"))
		g_variant_get(params, "(&s&s)", &name, &number);
	else if (g_str_equal(method, "UpdateEntry"))
		g_variant_get(params, "(u&s&s)", &index, &name, &number);
	else
		g_variant_get(params, "(u)", &index);

	g_free(fake.last_write);
	fake.last_write = g_strdup_printf("%s %u %s %s", method, index, name, number);

	if (index == 9)
		g_dbus_method_invocation_return_dbus_error(invocation, "org.ofono.Error.NotFound", "no entry 9");
	else if (g_str_equal(method, "AddEntry"))
		g_dbus_method_invocation_return_value(invocation, g_variant_new("(u)", 5));
	else
		g_dbus_method_invocation_return_value(invocation, NULL);
}

static GVariant *modem_properties(int n)
{
	GVariantBuilder b;

	g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
	g_variant_builder_add(&b, "{sv}", "Powered", g_variant_new_boolean(TRUE));
	g_variant_builder_add(&b, "{sv}", "Online", g_variant_new_boolean(fake.online[n]));
	g_variant_builder_add(&b, "{sv}", "Interfaces", modem_interfaces(n));
	return g_variant_builder_end(&b);
}

static void fake_method_call(GDBusConnection *conn, const gchar *sender, const gchar *path,
                             const gchar *iface, const gchar *method, GVariant *params,
                             GDBusMethodInvocation *invocation, gpointer user_data)
{
	GVariantBuilder b;
	int n = modem_index(path);

	g_mutex_lock(&fake.lock);

	if (g_str_equal(iface, "org.ofono.Phonebook")) {
		g_assert_true(n >= 0 && fake.phonebook[n]);
		phonebook_method_call(method, params, invocation);
	}
	else if (g_str_equal(iface, "org.ofono.Manager") && g_str_equal(method, "GetModems")) {
		int i;

		g_variant_builder_init(&b, G_VARIANT_TYPE("a(oa{sv})"));
		for (i = 0; i < N_MODEMS; i++) {
			gchar *modem;

			if (!fake.listed[i])
				continue;
			modem = g_strdup_printf("/ril_%d", i);
			g_variant_builder_add(&b, "(o@a{sv})", modem, modem_properties(i));
			g_free(modem);
		}
		g_dbus_method_invocation_return_value(invocation, g_variant_new("(a(oa{sv}))", &b));
	}
	else if (g_str_equal(method, "GetProperties")) {
		g_assert_true(n >= 0);
		g_dbus_method_invocation_return_value(invocation, g_variant_new("(@a{sv})", modem_properties(n)));
	}
	else if (g_str_equal(method, "SetProperty")) {
		const gchar *name = NULL;
		GVariant *value = NULL;

		g_assert_true(n >= 0);
		g_variant_get(params, "(&sv)", &name, &value);
		if (g_str_equal(name, "Online"))
			fake.online[n] = g_variant_get_boolean(value);
		g_dbus_connection_emit_signal(fake.conn, NULL, path, "org.ofono.Modem", "PropertyChanged",
			g_variant_new("(sv)", name, value), NULL);
		g_variant_unref(value);
		g_dbus_method_invocation_return_value(invocation, NULL);
	}
	else {
		g_dbus_method_invocation_return_dbus_error(invocation, "org.freedesktop.DBus.Error.UnknownMethod", method);
	}

	g_mutex_unlock(&fake.lock);
}

static const GDBusInterfaceVTable fake_vtable = { fake_method_call, NULL, NULL, { 0 } };

static gpointer fake_thread(gpointer data)
{
	g_main_context_push_thread_default(fake.context);
	g_main_loop_run(fake.loop);
	g_main_context_pop_thread_default(fake.context);
	return NULL;
}

/* data: the modem's listed entry, which says which modem it is */
static gboolean modem_added_idle(gpointer data)
{
	int n = (int) ((gboolean *) data - fake.listed);
	gchar *path = g_strdup_printf("/ril_%d", n);

	g_mutex_lock(&fake.lock);
	fake.listed[n] = TRUE;
	g_dbus_connection_emit_signal(fake.conn, NULL, "/", "org.ofono.Manager", "ModemAdded",
		g_variant_new("(o@a{sv})", path, modem_properties(n)), NULL);
	g_mutex_unlock(&fake.lock);
	g_free(path);
	return G_SOURCE_REMOVE;
}

static void fake_add_modem(int n)
{
	g_main_context_invoke(fake.context, modem_added_idle, &fake.listed[n]);
}

/* data: the modem's phonebook entry, which says which modem it is */
static gboolean interfaces_changed_idle(gpointer data)
{
	int n = (int) ((gboolean *) data - fake.phonebook);
	gchar *path = g_strdup_printf("/ril_%d", n);

	g_mutex_lock(&fake.lock);
	g_dbus_connection_emit_signal(fake.conn, NULL, path, "org.ofono.Modem", "PropertyChanged",
		g_variant_new("(sv)", "Interfaces", modem_interfaces(n)), NULL);
	g_mutex_unlock(&fake.lock);
	g_free(path);
	return G_SOURCE_REMOVE;
}

/* The SIM phonebook of modem n comes, as once its SIM is read, or goes */
static void fake_set_phonebook(int n, gboolean phonebook)
{
	g_mutex_lock(&fake.lock);
	fake.phonebook[n] = phonebook;
	g_mutex_unlock(&fake.lock);
	g_main_context_invoke(fake.context, interfaces_changed_idle, &fake.phonebook[n]);
}

static gboolean fake_online(int n)
{
	gboolean online;

	g_mutex_lock(&fake.lock);
	online = fake.online[n];
	g_mutex_unlock(&fake.lock);
	return online;
}

/* --- what telephonyservice.c would be ------------------------------------ */

#define MAX_EVENTS 32

struct telephony_service {
	void *data;
	int sim_count;
	gboolean initialized[TELEPHONY_MAX_SIMS];
	/* availability reports in order, as sim_id + 1, negative for "not available" */
	int events[MAX_EVENTS];
	int n_events;
	/* the SIM phonebook reports: how many, and the last */
	int simbook_reports[TELEPHONY_MAX_SIMS];
	bool simbook_ready[TELEPHONY_MAX_SIMS];
};

static int power_set_done(const struct telephony_error *error, void *data)
{
	return 0;
}

void telephony_service_set_data(struct telephony_service *service, void *data)
{
	service->data = data;
}

void *telephony_service_get_data(struct telephony_service *service)
{
	return service->data;
}

void telephony_service_sim_count_changed_notify(struct telephony_service *service, int sim_count)
{
	int n;

	/* the service drops the state of the slots that went away */
	for (n = sim_count; n < service->sim_count && n < TELEPHONY_MAX_SIMS; n++)
		service->initialized[n] = FALSE;
	service->sim_count = sim_count;
}

void telephony_service_availability_changed_notify(struct telephony_service *service, int sim_id, bool available)
{
	g_assert_cmpint(sim_id, >=, 0);
	g_assert_cmpint(sim_id, <, TELEPHONY_MAX_SIMS);
	/* as telephonyservice.c: a slot it doesn't count yet has no state */
	if (sim_id >= service->sim_count)
		return;
	g_assert_cmpint(service->n_events, <, MAX_EVENTS);
	service->events[service->n_events++] = available ? sim_id + 1 : -(sim_id + 1);

	if (!service->initialized[sim_id] && available)
		ofono_telephony_driver.power_set(service, sim_id, true, power_set_done, service);
	service->initialized[sim_id] = available;
}

void telephony_service_sim_info_changed_notify(struct telephony_service *service, int sim_id,
                                               struct telephony_sim_info *info) { }
void telephony_service_power_status_notify(struct telephony_service *service, int sim_id, bool power) { }
void telephony_service_pin1_status_changed_notify(struct telephony_service *service, int sim_id,
                                                  struct telephony_pin_status *pin_status) { }
void telephony_service_sim_status_notify(struct telephony_service *service, int sim_id,
                                         enum telephony_sim_status sim_status) { }
void telephony_service_network_status_changed_notify(struct telephony_service *service, int sim_id,
                                                     struct telephony_network_status *net_status) { }
void telephony_service_signal_strength_changed_notify(struct telephony_service *service, int sim_id, int bars) { }
void telephony_service_incoming_message_notify(struct telephony_service *service, int sim_id,
                                               struct telephony_message *message) { }
void telephony_service_sms_status_report(struct telephony_service *service, const char *ref, bool delivered) { }
void telephony_service_stk_menu_changed_notify(struct telephony_service *service, int sim_id,
                                               const struct stk_menu *menu) { }
void telephony_service_stk_request_notify(struct telephony_service *service, struct stk_request *request,
                                          stk_reply_fn reply_fn, void *token) { }
void telephony_service_stk_cancel_notify(struct telephony_service *service, int sim_id, bool session,
                                         bool released) { }

void telephony_service_simbook_status_notify(struct telephony_service *service, int sim_id, bool ready)
{
	g_assert_cmpint(sim_id, >=, 0);
	g_assert_cmpint(sim_id, <, TELEPHONY_MAX_SIMS);
	service->simbook_reports[sim_id]++;
	service->simbook_ready[sim_id] = ready;
}

/* --- helpers ------------------------------------------------------------- */

static void spin(guint ms)
{
	gint64 end = g_get_monotonic_time() + (gint64) ms * 1000;

	while (g_get_monotonic_time() < end)
		g_main_context_iteration(NULL, FALSE);
}

#define RUN_UNTIL(cond) do { \
	gint64 _end = g_get_monotonic_time() + (gint64) 10 * G_USEC_PER_SEC; \
	while (!(cond) && g_get_monotonic_time() < _end) \
		g_main_context_iteration(NULL, FALSE); \
	g_assert_true(cond); \
} while (0)

/* index of the first report equal to event at or after from, or -1 */
static int find_event(const struct telephony_service *service, int from, int event)
{
	int i;

	for (i = from; i < service->n_events; i++) {
		if (service->events[i] == event)
			return i;
	}
	return -1;
}

/* --- tests --------------------------------------------------------------- */

/*
 * The Mi A1 boot of 2026-11-30 17:27-17:28: /ril_1 alone, switched on as
 * SIM 0, then /ril_0 turns up. Both end up online, and SIM 0 is reported
 * gone before it is reported back with /ril_0.
 */
static void test_late_lower_modem(void)
{
	struct telephony_service service;
	int first, gone, back;

	memset(&service, 0, sizeof(service));
	g_mutex_lock(&fake.lock);
	fake.listed[0] = FALSE;
	fake.listed[1] = TRUE;
	fake.online[0] = FALSE;
	fake.online[1] = FALSE;
	g_mutex_unlock(&fake.lock);

	g_assert_cmpint(ofono_telephony_driver.probe(&service), ==, 0);
	RUN_UNTIL(fake_online(1));
	first = find_event(&service, 0, 1);
	g_assert_cmpint(first, >=, 0);
	g_assert_cmpint(service.sim_count, ==, 1);

	fake_add_modem(0);
	RUN_UNTIL(service.sim_count == 2 && fake_online(0));
	gone = find_event(&service, first + 1, -1);
	g_assert_cmpint(gone, >, first);
	back = find_event(&service, gone + 1, 1);
	g_assert_cmpint(back, >, gone);
	/* and /ril_1, now SIM 1, set up again */
	g_assert_cmpint(find_event(&service, first + 1, 2), >, first);
	g_assert_true(fake_online(1));

	ofono_telephony_driver.remove(&service);
	spin(50);
}

/* Both there from the start: nothing is reported gone */
static void test_both_from_start(void)
{
	struct telephony_service service;
	int i;

	memset(&service, 0, sizeof(service));
	g_mutex_lock(&fake.lock);
	fake.listed[0] = TRUE;
	fake.listed[1] = TRUE;
	fake.online[0] = FALSE;
	fake.online[1] = FALSE;
	g_mutex_unlock(&fake.lock);

	g_assert_cmpint(ofono_telephony_driver.probe(&service), ==, 0);
	RUN_UNTIL(fake_online(0) && fake_online(1));
	spin(100);
	g_assert_cmpint(service.sim_count, ==, 2);
	for (i = 0; i < service.n_events; i++)
		g_assert_cmpint(service.events[i], >, 0);

	ofono_telephony_driver.remove(&service);
	spin(50);
}

/* --- the SIM phonebook through the driver -------------------------------- */

/* What the last simbook callback said; code -1 for no error */
static struct {
	int calls;
	int code;
	bool ready;
	struct telephony_simbook_capacity capacity;
	unsigned int index;
	gchar *entries;
} simbook;

static void simbook_result(const struct telephony_error *error)
{
	simbook.calls++;
	simbook.code = error ? error->code : -1;
}

static int simbook_status_done(const struct telephony_error *error, bool ready, void *data)
{
	simbook_result(error);
	simbook.ready = ready;
	return 0;
}

static int simbook_capacity_done(const struct telephony_error *error,
								 const struct telephony_simbook_capacity *capacity, void *data)
{
	simbook_result(error);
	if (capacity)
		simbook.capacity = *capacity;
	return 0;
}

static int simbook_read_done(const struct telephony_error *error, const struct telephony_simbook_entry *entries,
							 unsigned int count, void *data)
{
	GString *out = g_string_new(NULL);
	unsigned int i;

	simbook_result(error);
	for (i = 0; i < count; i++)
		g_string_append_printf(out, "%s%u %s %s %s", i ? "|" : "", entries[i].index, entries[i].name,
							   entries[i].number, entries[i].email ? entries[i].email : "-");
	g_free(simbook.entries);
	simbook.entries = g_string_free(out, FALSE);
	return 0;
}

static int simbook_write_done(const struct telephony_error *error, unsigned int index, void *data)
{
	simbook_result(error);
	simbook.index = index;
	return 0;
}

static int simbook_delete_done(const struct telephony_error *error, void *data)
{
	simbook_result(error);
	return 0;
}

#define SIMBOOK_WAIT(n) RUN_UNTIL(simbook.calls == (n))

/*
 * The phonebook comes once ofono has the SIM read and goes with it; the
 * service hears of both, and the driver reads and writes it in between.
 */
static void test_simbook(void)
{
	struct telephony_service service;
	gchar *last;

	memset(&service, 0, sizeof(service));
	memset(&simbook, 0, sizeof(simbook));
	g_mutex_lock(&fake.lock);
	fake.listed[0] = TRUE;
	fake.listed[1] = FALSE;
	fake.online[0] = FALSE;
	fake.phonebook[0] = FALSE;
	g_mutex_unlock(&fake.lock);

	g_assert_cmpint(ofono_telephony_driver.probe(&service), ==, 0);
	RUN_UNTIL(fake_online(0));

	ofono_telephony_driver.simbook_status_query(&service, 0, simbook_status_done, NULL);
	g_assert_cmpint(simbook.calls, ==, 1);
	g_assert_cmpint(simbook.code, ==, -1);
	g_assert_false(simbook.ready);
	/* not there: answered at once */
	ofono_telephony_driver.simbook_read(&service, 0, simbook_read_done, NULL);
	g_assert_cmpint(simbook.calls, ==, 2);
	g_assert_cmpint(simbook.code, ==, TELEPHONY_ERROR_NOT_AVAILABLE);
	/* nor is a slot there is no modem for */
	ofono_telephony_driver.simbook_status_query(&service, 3, simbook_status_done, NULL);
	g_assert_cmpint(simbook.code, ==, TELEPHONY_ERROR_NOT_AVAILABLE);
	g_assert_cmpint(service.simbook_reports[0], ==, 0);

	fake_set_phonebook(0, TRUE);
	RUN_UNTIL(service.simbook_reports[0] == 1);
	g_assert_true(service.simbook_ready[0]);
	ofono_telephony_driver.simbook_status_query(&service, 0, simbook_status_done, NULL);
	g_assert_true(simbook.ready);
	simbook.calls = 0;

	ofono_telephony_driver.simbook_read(&service, 0, simbook_read_done, NULL);
	SIMBOOK_WAIT(1);
	g_assert_cmpint(simbook.code, ==, -1);
	g_assert_cmpstr(simbook.entries, ==, "2 Alice +31612345678 alice@example.org");

	ofono_telephony_driver.simbook_capacity_query(&service, 0, simbook_capacity_done, NULL);
	SIMBOOK_WAIT(2);
	g_assert_cmpint(simbook.capacity.used, ==, 1);
	g_assert_cmpint(simbook.capacity.capacity, ==, 250);
	g_assert_cmpint(simbook.capacity.name_length, ==, 14);
	g_assert_cmpint(simbook.capacity.number_length, ==, 20);

	/* index 0 adds, in the record ofono picks */
	ofono_telephony_driver.simbook_write(&service, 0, 0, "Bob", "0123", simbook_write_done, NULL);
	SIMBOOK_WAIT(3);
	g_assert_cmpint(simbook.code, ==, -1);
	g_assert_cmpuint(simbook.index, ==, 5);
	g_mutex_lock(&fake.lock);
	last = g_strdup(fake.last_write);
	g_mutex_unlock(&fake.lock);
	g_assert_cmpstr(last, ==, "AddEntry 0 Bob 0123");
	g_free(last);

	/* another sets that entry */
	ofono_telephony_driver.simbook_write(&service, 0, 2, "Alice B", "", simbook_write_done, NULL);
	SIMBOOK_WAIT(4);
	g_assert_cmpint(simbook.code, ==, -1);
	g_assert_cmpuint(simbook.index, ==, 2);
	g_mutex_lock(&fake.lock);
	last = g_strdup(fake.last_write);
	g_mutex_unlock(&fake.lock);
	g_assert_cmpstr(last, ==, "UpdateEntry 2 Alice B ");
	g_free(last);

	ofono_telephony_driver.simbook_delete(&service, 0, 2, simbook_delete_done, NULL);
	SIMBOOK_WAIT(5);
	g_assert_cmpint(simbook.code, ==, -1);

	/* ofono's errors keep their meaning */
	ofono_telephony_driver.simbook_delete(&service, 0, 9, simbook_delete_done, NULL);
	SIMBOOK_WAIT(6);
	g_assert_cmpint(simbook.code, ==, TELEPHONY_ERROR_NOT_FOUND);
	ofono_telephony_driver.simbook_write(&service, 0, 9, "X", "1", simbook_write_done, NULL);
	SIMBOOK_WAIT(7);
	g_assert_cmpint(simbook.code, ==, TELEPHONY_ERROR_NOT_FOUND);
	g_assert_cmpuint(simbook.index, ==, 0);

	/* The SIM goes, and its phonebook */
	fake_set_phonebook(0, FALSE);
	RUN_UNTIL(service.simbook_reports[0] == 2);
	g_assert_false(service.simbook_ready[0]);
	ofono_telephony_driver.simbook_write(&service, 0, 0, "Bob", "0123", simbook_write_done, NULL);
	g_assert_cmpint(simbook.calls, ==, 8);
	g_assert_cmpint(simbook.code, ==, TELEPHONY_ERROR_NOT_AVAILABLE);

	/* With the phonebook back, the driver going tells the service too */
	fake_set_phonebook(0, TRUE);
	RUN_UNTIL(service.simbook_reports[0] == 3);
	ofono_telephony_driver.remove(&service);
	spin(50);
	g_assert_cmpint(service.simbook_reports[0], ==, 4);
	g_assert_false(service.simbook_ready[0]);

	g_mutex_lock(&fake.lock);
	fake.phonebook[0] = FALSE;
	g_mutex_unlock(&fake.lock);
	g_free(simbook.entries);
	simbook.entries = NULL;
}

int main(int argc, char **argv)
{
	GTestDBus *bus;
	GError *error = NULL;
	GVariant *result;
	const gchar *paths[] = { "/", "/ril_0", "/ril_1" };
	guint i, j;
	int ret;

	g_test_init(&argc, &argv, NULL);

	bus = g_test_dbus_new(G_TEST_DBUS_NONE);
	g_test_dbus_up(bus);
	/* the code under test uses G_BUS_TYPE_SYSTEM */
	g_setenv("DBUS_SYSTEM_BUS_ADDRESS", g_test_dbus_get_bus_address(bus), TRUE);

	g_mutex_init(&fake.lock);
	fake.context = g_main_context_new();
	fake.loop = g_main_loop_new(fake.context, FALSE);
	fake.objects = g_array_new(FALSE, FALSE, sizeof(guint));
	/* what the connection and the objects do runs on the fake's thread */
	g_main_context_push_thread_default(fake.context);
	fake.conn = g_dbus_connection_new_for_address_sync(g_test_dbus_get_bus_address(bus),
		G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT | G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION,
		NULL, NULL, &error);
	g_assert_no_error(error);

	fake.node = g_dbus_node_info_new_for_xml(fake_ofono_xml, &error);
	g_assert_no_error(error);

	for (i = 0; i < G_N_ELEMENTS(paths); i++) {
		for (j = 0; fake.node->interfaces[j]; j++) {
			gboolean manager = g_str_equal(fake.node->interfaces[j]->name, "org.ofono.Manager");
			guint id;

			/* the Manager on /, the Modem and the Phonebook on the modems */
			if (manager != g_str_equal(paths[i], "/"))
				continue;
			id = g_dbus_connection_register_object(fake.conn, paths[i], fake.node->interfaces[j],
												   &fake_vtable, NULL, NULL, &error);
			g_assert_no_error(error);
			g_array_append_val(fake.objects, id);
		}
	}

	result = g_dbus_connection_call_sync(fake.conn, "org.freedesktop.DBus", "/org/freedesktop/DBus",
										 "org.freedesktop.DBus", "RequestName",
										 g_variant_new("(su)", "org.ofono", 0x4), G_VARIANT_TYPE("(u)"),
										 G_DBUS_CALL_FLAGS_NONE, -1, NULL, &error);
	g_assert_no_error(error);
	g_variant_unref(result);
	g_main_context_pop_thread_default(fake.context);
	fake.thread = g_thread_new("fake-ofono", fake_thread, NULL);

	g_test_add_func("/ofonoslots/late-lower-modem", test_late_lower_modem);
	g_test_add_func("/ofonoslots/both-from-start", test_both_from_start);
	g_test_add_func("/ofonoslots/simbook", test_simbook);

	ret = g_test_run();

	g_main_loop_quit(fake.loop);
	g_thread_join(fake.thread);
	for (i = 0; i < fake.objects->len; i++)
		g_dbus_connection_unregister_object(fake.conn, g_array_index(fake.objects, guint, i));
	g_array_free(fake.objects, TRUE);
	g_free(fake.last_write);
	g_dbus_node_info_unref(fake.node);
	g_dbus_connection_close_sync(fake.conn, NULL, NULL);
	g_object_unref(fake.conn);
	/* let the connection's last sources go */
	while (g_main_context_iteration(fake.context, FALSE))
		;
	g_main_loop_unref(fake.loop);
	g_main_context_unref(fake.context);
	g_mutex_clear(&fake.lock);
	g_test_dbus_down(bus);
	g_object_unref(bus);

	return ret;
}

// vim:ts=4:sw=4:noexpandtab
