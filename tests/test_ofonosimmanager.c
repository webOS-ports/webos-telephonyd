/* @@@LICENSE
*
* Copyright (c) 2026 LuneOS project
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
 * The SIM manager proxy against a fake ofono on a private bus, replaying what
 * ofono 2.19 sent on a Brax3 when an eSIM profile was switched: the card goes
 * away (Present false), and comes back with only SubscriberIdentity and no
 * Present true, because a SIM refresh during the gap left ofono's SIM in its
 * "resetting" state.
 */

#include <string.h>

#include <glib.h>
#include <gio/gio.h>

#include "ofonosimmanager.h"
#include "datasimcore.h"

#define MODEM_PATH "/ril_1"
#define SIM_IFACE "org.ofono.SimManager"

#define ICCID "8933150000000000000"
#define IMSI "208150000000000"

static const gchar fake_ofono_xml[] =
	"<node>"
	"  <interface name='org.ofono.SimManager'>"
	"    <method name='GetProperties'><arg type='a{sv}' direction='out'/></method>"
	"    <signal name='PropertyChanged'><arg type='s'/><arg type='v'/></signal>"
	"  </interface>"
	"</node>";

/*
 * The fake runs on a thread of its own, as ofono is a process of its own:
 * ofono_sim_manager_create() loads the proxy's properties with a blocking
 * call, which a fake served from the test's main context could only answer
 * after that call timed out.
 */
struct fake_ofono {
	GThread *thread;
	GMainContext *context;
	GMainLoop *loop;
	gchar *address;
	GMutex lock;
	GCond cond;
	bool ready;
};

static struct fake_ofono fake;
static GDBusConnection *fake_conn;
static int changes;

static void fake_method_call(GDBusConnection *conn, const gchar *sender, const gchar *path,
                             const gchar *iface, const gchar *method, GVariant *params,
                             GDBusMethodInvocation *invocation, gpointer user_data)
{
	GVariantBuilder props;
	const gchar *numbers[] = { "+33600000000", NULL };

	g_assert_cmpstr(method, ==, "GetProperties");

	g_variant_builder_init(&props, G_VARIANT_TYPE("a{sv}"));
	g_variant_builder_add(&props, "{sv}", "Present", g_variant_new_boolean(TRUE));
	g_variant_builder_add(&props, "{sv}", "CardIdentifier", g_variant_new_string(ICCID));
	g_variant_builder_add(&props, "{sv}", "SubscriberIdentity", g_variant_new_string(IMSI));
	g_variant_builder_add(&props, "{sv}", "MobileCountryCode", g_variant_new_string("208"));
	g_variant_builder_add(&props, "{sv}", "MobileNetworkCode", g_variant_new_string("15"));
	g_variant_builder_add(&props, "{sv}", "SubscriberNumbers", g_variant_new_strv(numbers, -1));

	g_dbus_method_invocation_return_value(invocation,
		g_variant_new("(@a{sv})", g_variant_builder_end(&props)));
}

static const GDBusInterfaceVTable fake_vtable = { fake_method_call, NULL, NULL, { 0 } };

static void fake_emit(const char *name, GVariant *value)
{
	g_dbus_connection_emit_signal(fake_conn, NULL, MODEM_PATH, SIM_IFACE, "PropertyChanged",
								  g_variant_new("(sv)", name, value), NULL);
	g_dbus_connection_flush_sync(fake_conn, NULL, NULL);
}

static gboolean deadline_cb(gpointer data)
{
	*(gboolean *) data = TRUE;
	return G_SOURCE_REMOVE;
}

#define RUN_UNTIL(cond) \
	do { \
		gboolean expired_ = FALSE; \
		guint src_ = g_timeout_add(5000, deadline_cb, &expired_); \
		while (!(cond) && !expired_) \
			g_main_context_iteration(NULL, TRUE); \
		if (!expired_) \
			g_source_remove(src_); \
		g_assert_true(cond); \
	} while (0)

static void count_change(const gchar *name, void *data)
{
	changes++;
}

/* What the telephony driver hands up as "present" for this slot. */
static bool slot_present(struct ofono_sim_manager *sim)
{
	return datasim_slot_present(ofono_sim_manager_get_present(sim),
								ofono_sim_manager_get_subscriber_identity(sim));
}

static struct ofono_sim_manager* setup_sim(void)
{
	struct ofono_sim_manager *sim = ofono_sim_manager_create(MODEM_PATH);

	g_assert_nonnull(sim);
	ofono_sim_manager_register_prop_changed_handler(sim, count_change, NULL);

	RUN_UNTIL(ofono_sim_manager_get_subscriber_identity(sim) != NULL &&
			  ofono_sim_manager_get_subscriber_numbers(sim) != NULL);
	g_assert_true(ofono_sim_manager_get_present(sim));
	g_assert_cmpstr(ofono_sim_manager_get_card_identifier(sim), ==, ICCID);

	return sim;
}

static void test_removal_forgets_the_card(void)
{
	struct ofono_sim_manager *sim = setup_sim();
	int before = changes;

	fake_emit("Present", g_variant_new_boolean(FALSE));
	RUN_UNTIL(changes > before);

	g_assert_false(ofono_sim_manager_get_present(sim));
	g_assert_null(ofono_sim_manager_get_card_identifier(sim));
	g_assert_null(ofono_sim_manager_get_subscriber_identity(sim));
	g_assert_null(ofono_sim_manager_get_subscriber_numbers(sim));
	g_assert_false(slot_present(sim));

	ofono_sim_manager_free(sim);
}

static void test_card_back_without_present_signal(void)
{
	struct ofono_sim_manager *sim = setup_sim();
	int before = changes;

	fake_emit("Present", g_variant_new_boolean(FALSE));
	RUN_UNTIL(changes > before);
	g_assert_false(slot_present(sim));

	/* ofono reads the card again but never says Present true */
	before = changes;
	fake_emit("SubscriberIdentity", g_variant_new_string(IMSI));
	RUN_UNTIL(changes > before);

	g_assert_false(ofono_sim_manager_get_present(sim));
	g_assert_true(slot_present(sim));

	ofono_sim_manager_free(sim);
}

static void test_card_back_normally(void)
{
	struct ofono_sim_manager *sim = setup_sim();
	int before = changes;

	fake_emit("Present", g_variant_new_boolean(FALSE));
	RUN_UNTIL(changes > before);

	before = changes;
	fake_emit("Present", g_variant_new_boolean(TRUE));
	fake_emit("CardIdentifier", g_variant_new_string(ICCID));
	RUN_UNTIL(changes >= before + 2);

	g_assert_true(slot_present(sim));
	g_assert_cmpstr(ofono_sim_manager_get_card_identifier(sim), ==, ICCID);
	/* the IMSI is read later than the card is seen */
	g_assert_null(ofono_sim_manager_get_subscriber_identity(sim));

	ofono_sim_manager_free(sim);
}

static gpointer fake_thread(gpointer data)
{
	GDBusNodeInfo *node;
	GError *error = NULL;
	GVariant *result;
	guint object_id;

	g_main_context_push_thread_default(fake.context);

	fake_conn = g_dbus_connection_new_for_address_sync(fake.address,
		G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT | G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION,
		NULL, NULL, &error);
	g_assert_no_error(error);

	node = g_dbus_node_info_new_for_xml(fake_ofono_xml, &error);
	g_assert_no_error(error);
	object_id = g_dbus_connection_register_object(fake_conn, MODEM_PATH, node->interfaces[0],
												  &fake_vtable, NULL, NULL, &error);
	g_assert_no_error(error);

	result = g_dbus_connection_call_sync(fake_conn, "org.freedesktop.DBus", "/org/freedesktop/DBus",
										 "org.freedesktop.DBus", "RequestName",
										 g_variant_new("(su)", "org.ofono", 0x4), G_VARIANT_TYPE("(u)"),
										 G_DBUS_CALL_FLAGS_NONE, -1, NULL, &error);
	g_assert_no_error(error);
	g_variant_unref(result);

	g_mutex_lock(&fake.lock);
	fake.ready = true;
	g_cond_signal(&fake.cond);
	g_mutex_unlock(&fake.lock);

	g_main_loop_run(fake.loop);

	g_dbus_connection_unregister_object(fake_conn, object_id);
	g_dbus_node_info_unref(node);
	g_dbus_connection_flush_sync(fake_conn, NULL, NULL);
	g_object_unref(fake_conn);
	fake_conn = NULL;

	g_main_context_pop_thread_default(fake.context);

	return NULL;
}

int main(int argc, char **argv)
{
	GTestDBus *bus;
	int ret;

	g_test_init(&argc, &argv, NULL);
	g_log_set_always_fatal(G_LOG_FATAL_MASK | G_LOG_LEVEL_CRITICAL);

	bus = g_test_dbus_new(G_TEST_DBUS_NONE);
	g_test_dbus_up(bus);
	/* the code under test uses G_BUS_TYPE_SYSTEM */
	g_setenv("DBUS_SYSTEM_BUS_ADDRESS", g_test_dbus_get_bus_address(bus), TRUE);

	fake.address = g_strdup(g_test_dbus_get_bus_address(bus));
	fake.context = g_main_context_new();
	fake.loop = g_main_loop_new(fake.context, FALSE);
	g_mutex_init(&fake.lock);
	g_cond_init(&fake.cond);
	fake.thread = g_thread_new("fake-ofono", fake_thread, NULL);

	g_mutex_lock(&fake.lock);
	while (!fake.ready)
		g_cond_wait(&fake.cond, &fake.lock);
	g_mutex_unlock(&fake.lock);

	g_test_add_func("/ofonosimmanager/removal-forgets-the-card", test_removal_forgets_the_card);
	g_test_add_func("/ofonosimmanager/card-back-without-present-signal",
					test_card_back_without_present_signal);
	g_test_add_func("/ofonosimmanager/card-back-normally", test_card_back_normally);

	ret = g_test_run();

	g_main_loop_quit(fake.loop);
	g_thread_join(fake.thread);
	g_main_loop_unref(fake.loop);
	g_main_context_unref(fake.context);
	g_mutex_clear(&fake.lock);
	g_cond_clear(&fake.cond);
	g_free(fake.address);

	g_test_dbus_down(bus);
	g_object_unref(bus);

	return ret;
}

// vim:ts=4:sw=4:noexpandtab
