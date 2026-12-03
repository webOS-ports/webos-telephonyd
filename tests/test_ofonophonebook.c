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
 * The SIM phonebook against a fake ofono on a private bus.
 *
 * The fake implements org.ofono.Phonebook on /ril_0 as ofono's
 * src/phonebook.c does with the LuneOS patches: GetProperties, GetEntries,
 * AddEntry, UpdateEntry and DeleteEntry, with ofono's error names.
 */

#include <string.h>

#include <glib.h>
#include <gio/gio.h>

#include "ofonophonebook.h"

#define MODEM_PATH "/ril_0"

static const gchar fake_ofono_xml[] =
	"<node>"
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

static struct {
	GDBusConnection *conn;
	/* the error name the next call fails with, NULL for none */
	const char *error;
	/* keep the next call unanswered in held */
	gboolean hold;
	GDBusMethodInvocation *held;
	/* without Capacity and the lengths, as a driver that does not know them */
	gboolean no_capacity;
	guint add_index;
	/* what the last call was asked: "method index name number" */
	gchar *last;
} fake;

/* What the code under test reported */
static struct {
	int calls;
	enum ofono_phonebook_error error;
	struct ofono_phonebook_properties properties;
	gboolean got_entries;
	GString *entries;
	guint index;
} seen;

static void add_entry(GVariantBuilder *array, guint index, const char *name, const char *number,
					  const char *email)
{
	GVariantBuilder dict;

	g_variant_builder_init(&dict, G_VARIANT_TYPE("a{sv}"));
	if (index)
		g_variant_builder_add(&dict, "{sv}", "Index", g_variant_new_uint32(index));
	if (name)
		g_variant_builder_add(&dict, "{sv}", "Name", g_variant_new_string(name));
	if (number)
		g_variant_builder_add(&dict, "{sv}", "Number", g_variant_new_string(number));
	if (email)
		g_variant_builder_add(&dict, "{sv}", "Email", g_variant_new_string(email));
	g_variant_builder_add_value(array, g_variant_builder_end(&dict));
}

static void fake_method_call(GDBusConnection *conn, const gchar *sender, const gchar *path,
                             const gchar *iface, const gchar *method, GVariant *params,
                             GDBusMethodInvocation *invocation, gpointer user_data)
{
	GVariantBuilder builder;
	guint32 index = 0;
	const gchar *name = "", *number = "";

	if (g_str_equal(method, "AddEntry"))
		g_variant_get(params, "(&s&s)", &name, &number);
	else if (g_str_equal(method, "UpdateEntry"))
		g_variant_get(params, "(u&s&s)", &index, &name, &number);
	else if (g_str_equal(method, "DeleteEntry"))
		g_variant_get(params, "(u)", &index);

	g_free(fake.last);
	fake.last = g_strdup_printf("%s %u %s %s", method, index, name, number);

	if (fake.hold) {
		fake.held = invocation;
		return;
	}

	if (fake.error) {
		g_dbus_method_invocation_return_dbus_error(invocation, fake.error, "fake error");
		return;
	}

	if (g_str_equal(method, "GetProperties")) {
		g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
		g_variant_builder_add(&builder, "{sv}", "Used", g_variant_new_uint32(3));
		if (!fake.no_capacity) {
			g_variant_builder_add(&builder, "{sv}", "Capacity", g_variant_new_uint32(250));
			g_variant_builder_add(&builder, "{sv}", "NameLength", g_variant_new_uint32(14));
			g_variant_builder_add(&builder, "{sv}", "NumberLength", g_variant_new_uint32(20));
		}
		g_dbus_method_invocation_return_value(invocation, g_variant_new("(@a{sv})",
											  g_variant_builder_end(&builder)));
	}
	else if (g_str_equal(method, "GetEntries")) {
		g_variant_builder_init(&builder, G_VARIANT_TYPE("aa{sv}"));
		add_entry(&builder, 1, "Alice", "+31612345678", NULL);
		/* no Index: not an entry anyone can write */
		add_entry(&builder, 0, "Nobody", "1", NULL);
		add_entry(&builder, 4, "Carol", NULL, "carol@example.org");
		add_entry(&builder, 7, NULL, "112", NULL);
		g_dbus_method_invocation_return_value(invocation, g_variant_new("(@aa{sv})",
											  g_variant_builder_end(&builder)));
	}
	else if (g_str_equal(method, "AddEntry")) {
		g_dbus_method_invocation_return_value(invocation, g_variant_new("(u)", fake.add_index));
	}
	else {
		g_dbus_method_invocation_return_value(invocation, NULL);
	}
}

static const GDBusInterfaceVTable fake_vtable = { fake_method_call, NULL, NULL, { 0 } };

static void properties_cb(enum ofono_phonebook_error error, const struct ofono_phonebook_properties *properties,
						  void *data)
{
	g_assert_true(data == &seen);
	seen.calls++;
	seen.error = error;
	if (properties)
		seen.properties = *properties;
	else
		g_assert_cmpint(error, !=, OFONO_PHONEBOOK_ERROR_NONE);
}

static void entries_cb(enum ofono_phonebook_error error, GPtrArray *entries, void *data)
{
	guint i;

	g_assert_true(data == &seen);
	seen.calls++;
	seen.error = error;
	seen.got_entries = entries != NULL;

	if (!entries) {
		g_assert_cmpint(error, !=, OFONO_PHONEBOOK_ERROR_NONE);
		return;
	}

	for (i = 0; i < entries->len; i++) {
		const struct ofono_phonebook_entry *e = g_ptr_array_index(entries, i);

		g_string_append_printf(seen.entries, "%s%u '%s' '%s'%s%s", i ? "|" : "", e->index, e->name,
							   e->number, e->email ? " " : "", e->email ? e->email : "");
		g_assert_null(e->additional_number);
		g_assert_null(e->second_name);
	}
}

static void write_cb(enum ofono_phonebook_error error, guint index, void *data)
{
	g_assert_true(data == &seen);
	seen.calls++;
	seen.error = error;
	seen.index = index;
}

static gboolean timed_out(gpointer data)
{
	*(gboolean *) data = TRUE;
	return G_SOURCE_REMOVE;
}

/* Runs the main loop until there were this many callbacks, or for a while */
static void wait_for_calls(int calls)
{
	gboolean timeout = FALSE;
	guint id = g_timeout_add(3000, timed_out, &timeout);

	while (seen.calls < calls && !timeout)
		g_main_context_iteration(NULL, TRUE);

	if (!timeout)
		g_source_remove(id);
	g_assert_cmpint(seen.calls, ==, calls);
}

static struct ofono_phonebook* create_phonebook(void)
{
	struct ofono_phonebook *pb;

	if (seen.entries)
		g_string_free(seen.entries, TRUE);
	memset(&seen, 0, sizeof(seen));
	seen.entries = g_string_new(NULL);
	seen.index = 99;

	fake.error = NULL;
	fake.hold = FALSE;
	fake.no_capacity = FALSE;

	pb = ofono_phonebook_create(MODEM_PATH);
	g_assert_nonnull(pb);
	return pb;
}

static void test_error_names(void)
{
	static const struct {
		const char *name;
		enum ofono_phonebook_error error;
	} cases[] = {
		{ "org.ofono.Error.InProgress", OFONO_PHONEBOOK_ERROR_BUSY },
		{ "org.ofono.Error.NotAvailable", OFONO_PHONEBOOK_ERROR_FULL },
		{ "org.ofono.Error.NotFound", OFONO_PHONEBOOK_ERROR_NOT_FOUND },
		{ "org.ofono.Error.InvalidFormat", OFONO_PHONEBOOK_ERROR_INVALID },
		{ "org.ofono.Error.InvalidArguments", OFONO_PHONEBOOK_ERROR_INVALID },
		{ "org.ofono.Error.NotImplemented", OFONO_PHONEBOOK_ERROR_NOT_SUPPORTED },
		{ "org.ofono.Error.NotSupported", OFONO_PHONEBOOK_ERROR_NOT_SUPPORTED },
		{ "org.ofono.Error.Canceled", OFONO_PHONEBOOK_ERROR_GONE },
		{ "org.ofono.Error.Failed", OFONO_PHONEBOOK_ERROR_FAILED },
		{ "org.freedesktop.DBus.Error.UnknownMethod", OFONO_PHONEBOOK_ERROR_FAILED },
		{ "", OFONO_PHONEBOOK_ERROR_FAILED },
		{ NULL, OFONO_PHONEBOOK_ERROR_FAILED },
	};
	unsigned int i;

	for (i = 0; i < G_N_ELEMENTS(cases); i++)
		g_assert_cmpint(ofono_phonebook_error_from_name(cases[i].name), ==, cases[i].error);
}

static void test_properties(void)
{
	struct ofono_phonebook *pb = create_phonebook();

	ofono_phonebook_get_properties(pb, properties_cb, &seen);
	wait_for_calls(1);
	g_assert_cmpint(seen.error, ==, OFONO_PHONEBOOK_ERROR_NONE);
	g_assert_cmpint(seen.properties.used, ==, 3);
	g_assert_cmpint(seen.properties.capacity, ==, 250);
	g_assert_cmpint(seen.properties.name_length, ==, 14);
	g_assert_cmpint(seen.properties.number_length, ==, 20);

	/* What ofono does not say is -1, not 0 */
	fake.no_capacity = TRUE;
	ofono_phonebook_get_properties(pb, properties_cb, &seen);
	wait_for_calls(2);
	g_assert_cmpint(seen.properties.used, ==, 3);
	g_assert_cmpint(seen.properties.capacity, ==, -1);
	g_assert_cmpint(seen.properties.name_length, ==, -1);
	g_assert_cmpint(seen.properties.number_length, ==, -1);

	ofono_phonebook_free(pb);
}

static void test_entries(void)
{
	struct ofono_phonebook *pb = create_phonebook();

	ofono_phonebook_get_entries(pb, entries_cb, &seen);
	wait_for_calls(1);
	g_assert_cmpint(seen.error, ==, OFONO_PHONEBOOK_ERROR_NONE);
	/* in ofono's order; the one without an Index left out; a missing name
	 * or number is "" */
	g_assert_cmpstr(seen.entries->str, ==,
					"1 'Alice' '+31612345678'|4 'Carol' '' carol@example.org|7 '' '112'");

	ofono_phonebook_free(pb);
}

static void test_writes(void)
{
	struct ofono_phonebook *pb = create_phonebook();

	fake.add_index = 5;
	ofono_phonebook_add_entry(pb, "Dave", "0123", write_cb, &seen);
	wait_for_calls(1);
	g_assert_cmpint(seen.error, ==, OFONO_PHONEBOOK_ERROR_NONE);
	g_assert_cmpuint(seen.index, ==, 5);
	g_assert_cmpstr(fake.last, ==, "AddEntry 0 Dave 0123");

	/* A missing name or number goes as "" */
	ofono_phonebook_add_entry(pb, NULL, "112", write_cb, &seen);
	wait_for_calls(2);
	g_assert_cmpstr(fake.last, ==, "AddEntry 0  112");

	ofono_phonebook_update_entry(pb, 4, "Caroline", NULL, write_cb, &seen);
	wait_for_calls(3);
	g_assert_cmpint(seen.error, ==, OFONO_PHONEBOOK_ERROR_NONE);
	g_assert_cmpuint(seen.index, ==, 4);
	g_assert_cmpstr(fake.last, ==, "UpdateEntry 4 Caroline ");

	ofono_phonebook_delete_entry(pb, 7, write_cb, &seen);
	wait_for_calls(4);
	g_assert_cmpint(seen.error, ==, OFONO_PHONEBOOK_ERROR_NONE);
	g_assert_cmpuint(seen.index, ==, 7);
	g_assert_cmpstr(fake.last, ==, "DeleteEntry 7  ");

	ofono_phonebook_free(pb);
}

static void test_errors(void)
{
	struct ofono_phonebook *pb = create_phonebook();

	fake.error = "org.ofono.Error.NotAvailable";
	ofono_phonebook_add_entry(pb, "Eve", "1", write_cb, &seen);
	wait_for_calls(1);
	g_assert_cmpint(seen.error, ==, OFONO_PHONEBOOK_ERROR_FULL);
	g_assert_cmpuint(seen.index, ==, 0);

	fake.error = "org.ofono.Error.NotFound";
	ofono_phonebook_update_entry(pb, 9, "Eve", "1", write_cb, &seen);
	wait_for_calls(2);
	g_assert_cmpint(seen.error, ==, OFONO_PHONEBOOK_ERROR_NOT_FOUND);
	g_assert_cmpuint(seen.index, ==, 0);

	fake.error = "org.ofono.Error.InProgress";
	ofono_phonebook_delete_entry(pb, 1, write_cb, &seen);
	wait_for_calls(3);
	g_assert_cmpint(seen.error, ==, OFONO_PHONEBOOK_ERROR_BUSY);

	fake.error = "org.ofono.Error.Failed";
	ofono_phonebook_get_entries(pb, entries_cb, &seen);
	wait_for_calls(4);
	g_assert_cmpint(seen.error, ==, OFONO_PHONEBOOK_ERROR_FAILED);
	g_assert_false(seen.got_entries);

	ofono_phonebook_get_properties(pb, properties_cb, &seen);
	wait_for_calls(5);
	g_assert_cmpint(seen.error, ==, OFONO_PHONEBOOK_ERROR_FAILED);

	ofono_phonebook_free(pb);
}

/* The phonebook goes, as with the SIM, while ofono still reads it */
static void test_gone_while_waiting(void)
{
	struct ofono_phonebook *pb = create_phonebook();

	fake.hold = TRUE;
	ofono_phonebook_get_entries(pb, entries_cb, &seen);

	while (!fake.held)
		g_main_context_iteration(NULL, TRUE);

	ofono_phonebook_free(pb);
	/* answered after the free returned, not from inside it */
	g_assert_cmpint(seen.calls, ==, 0);

	wait_for_calls(1);
	g_assert_cmpint(seen.error, ==, OFONO_PHONEBOOK_ERROR_GONE);
	g_assert_false(seen.got_entries);

	/* ofono's late answer goes nowhere */
	g_dbus_method_invocation_return_dbus_error(fake.held, "org.ofono.Error.Canceled", "gone");
	fake.held = NULL;
	fake.hold = FALSE;
}

static void test_without_phonebook(void)
{
	ofono_phonebook_free(NULL);
}

int main(int argc, char **argv)
{
	GTestDBus *bus;
	GDBusNodeInfo *node;
	GError *error = NULL;
	GVariant *result;
	guint object_id;
	int ret;

	g_test_init(&argc, &argv, NULL);

	bus = g_test_dbus_new(G_TEST_DBUS_NONE);
	g_test_dbus_up(bus);
	/* the code under test uses G_BUS_TYPE_SYSTEM */
	g_setenv("DBUS_SYSTEM_BUS_ADDRESS", g_test_dbus_get_bus_address(bus), TRUE);

	fake.conn = g_dbus_connection_new_for_address_sync(g_test_dbus_get_bus_address(bus),
		G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT | G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION,
		NULL, NULL, &error);
	g_assert_no_error(error);

	node = g_dbus_node_info_new_for_xml(fake_ofono_xml, &error);
	g_assert_no_error(error);
	object_id = g_dbus_connection_register_object(fake.conn, MODEM_PATH, node->interfaces[0],
												  &fake_vtable, NULL, NULL, &error);
	g_assert_no_error(error);

	result = g_dbus_connection_call_sync(fake.conn, "org.freedesktop.DBus", "/org/freedesktop/DBus",
										 "org.freedesktop.DBus", "RequestName",
										 g_variant_new("(su)", "org.ofono", 0x4), G_VARIANT_TYPE("(u)"),
										 G_DBUS_CALL_FLAGS_NONE, -1, NULL, &error);
	g_assert_no_error(error);
	g_variant_unref(result);

	g_test_add_func("/ofonophonebook/error-names", test_error_names);
	g_test_add_func("/ofonophonebook/properties", test_properties);
	g_test_add_func("/ofonophonebook/entries", test_entries);
	g_test_add_func("/ofonophonebook/writes", test_writes);
	g_test_add_func("/ofonophonebook/errors", test_errors);
	g_test_add_func("/ofonophonebook/gone-while-waiting", test_gone_while_waiting);
	g_test_add_func("/ofonophonebook/without-phonebook", test_without_phonebook);

	ret = g_test_run();

	if (seen.entries)
		g_string_free(seen.entries, TRUE);
	g_free(fake.last);
	g_dbus_connection_unregister_object(fake.conn, object_id);
	g_dbus_node_info_unref(node);
	g_object_unref(fake.conn);
	g_test_dbus_down(bus);
	g_object_unref(bus);

	return ret;
}

// vim:ts=4:sw=4:noexpandtab
