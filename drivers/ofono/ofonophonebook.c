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

#include <glib.h>
#include <gio/gio.h>

#include "ofonophonebook.h"
#include "ofono-interface.h"

struct ofono_phonebook {
	gchar *path;
	OfonoInterfacePhonebook *remote;
	/* cancels what waits for ofono when the phonebook goes */
	GCancellable *cancellable;
};

/* A call waiting for ofono: its callback, whichever kind */
struct pb_call {
	ofono_phonebook_properties_cb properties_cb;
	ofono_phonebook_entries_cb entries_cb;
	ofono_phonebook_write_cb write_cb;
	void *data;
	guint index;
};

enum ofono_phonebook_error ofono_phonebook_error_from_name(const char *name)
{
	static const struct {
		const char *name;
		enum ofono_phonebook_error error;
	} known[] = {
		{ "org.ofono.Error.InProgress", OFONO_PHONEBOOK_ERROR_BUSY },
		{ "org.ofono.Error.NotAvailable", OFONO_PHONEBOOK_ERROR_FULL },
		{ "org.ofono.Error.NotFound", OFONO_PHONEBOOK_ERROR_NOT_FOUND },
		{ "org.ofono.Error.InvalidFormat", OFONO_PHONEBOOK_ERROR_INVALID },
		{ "org.ofono.Error.InvalidArguments", OFONO_PHONEBOOK_ERROR_INVALID },
		{ "org.ofono.Error.NotImplemented", OFONO_PHONEBOOK_ERROR_NOT_SUPPORTED },
		{ "org.ofono.Error.NotSupported", OFONO_PHONEBOOK_ERROR_NOT_SUPPORTED },
		{ "org.ofono.Error.Canceled", OFONO_PHONEBOOK_ERROR_GONE },
	};
	unsigned int i;

	if (!name)
		return OFONO_PHONEBOOK_ERROR_FAILED;

	for (i = 0; i < G_N_ELEMENTS(known); i++) {
		if (g_str_equal(name, known[i].name))
			return known[i].error;
	}

	return OFONO_PHONEBOOK_ERROR_FAILED;
}

/* A failed call's error, which it frees */
static enum ofono_phonebook_error take_error(GError *error, const char *method)
{
	enum ofono_phonebook_error result;
	gchar *name;

	if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
		g_error_free(error);
		return OFONO_PHONEBOOK_ERROR_GONE;
	}

	name = g_dbus_error_get_remote_error(error);
	result = ofono_phonebook_error_from_name(name);
	g_message("[Phonebook] %s failed: %s", method, error->message);

	g_free(name);
	g_error_free(error);
	return result;
}

static struct pb_call* call_new(void *data)
{
	struct pb_call *call = g_new0(struct pb_call, 1);

	call->data = data;
	return call;
}

static int lookup_int(GVariant *dict, const char *key)
{
	guint32 value;

	if (!g_variant_lookup(dict, key, "u", &value) || value > G_MAXINT)
		return -1;

	return (int) value;
}

static void get_properties_cb(GObject *source, GAsyncResult *res, gpointer user_data)
{
	struct pb_call *call = user_data;
	struct ofono_phonebook_properties properties;
	GVariant *dict = NULL;
	GError *error = NULL;

	if (!ofono_interface_phonebook_call_get_properties_finish(OFONO_INTERFACE_PHONEBOOK(source), &dict,
															  res, &error)) {
		call->properties_cb(take_error(error, "GetProperties"), NULL, call->data);
		g_free(call);
		return;
	}

	properties.used = lookup_int(dict, "Used");
	properties.capacity = lookup_int(dict, "Capacity");
	properties.name_length = lookup_int(dict, "NameLength");
	properties.number_length = lookup_int(dict, "NumberLength");
	g_variant_unref(dict);

	call->properties_cb(OFONO_PHONEBOOK_ERROR_NONE, &properties, call->data);
	g_free(call);
}

void ofono_phonebook_get_properties(struct ofono_phonebook *pb, ofono_phonebook_properties_cb cb, void *data)
{
	struct pb_call *call = call_new(data);

	call->properties_cb = cb;
	ofono_interface_phonebook_call_get_properties(pb->remote, pb->cancellable, get_properties_cb, call);
}

static void entry_free(gpointer data)
{
	struct ofono_phonebook_entry *entry = data;

	g_free(entry->name);
	g_free(entry->number);
	g_free(entry->additional_number);
	g_free(entry->second_name);
	g_free(entry->email);
	g_free(entry);
}

static gchar* lookup_string(GVariant *dict, const char *key)
{
	gchar *value = NULL;

	if (!g_variant_lookup(dict, key, "s", &value))
		return NULL;

	return value;
}

/* One dictionary of GetEntries: NULL without a valid Index */
static struct ofono_phonebook_entry* parse_entry(GVariant *dict)
{
	struct ofono_phonebook_entry *entry;
	guint32 index;

	if (!g_variant_is_of_type(dict, G_VARIANT_TYPE("a{sv}")) ||
			!g_variant_lookup(dict, "Index", "u", &index) || index == 0)
		return NULL;

	entry = g_new0(struct ofono_phonebook_entry, 1);
	entry->index = index;
	entry->name = lookup_string(dict, "Name");
	entry->number = lookup_string(dict, "Number");
	entry->additional_number = lookup_string(dict, "AdditionalNumber");
	entry->second_name = lookup_string(dict, "SecondName");
	entry->email = lookup_string(dict, "Email");

	if (!entry->name)
		entry->name = g_strdup("");
	if (!entry->number)
		entry->number = g_strdup("");

	return entry;
}

static void get_entries_cb(GObject *source, GAsyncResult *res, gpointer user_data)
{
	struct pb_call *call = user_data;
	GVariant *array = NULL;
	GVariant *dict;
	GVariantIter iter;
	GPtrArray *entries;
	GError *error = NULL;

	if (!ofono_interface_phonebook_call_get_entries_finish(OFONO_INTERFACE_PHONEBOOK(source), &array,
														   res, &error)) {
		call->entries_cb(take_error(error, "GetEntries"), NULL, call->data);
		g_free(call);
		return;
	}

	entries = g_ptr_array_new_with_free_func(entry_free);

	g_variant_iter_init(&iter, array);
	while ((dict = g_variant_iter_next_value(&iter))) {
		struct ofono_phonebook_entry *entry = parse_entry(dict);

		if (entry)
			g_ptr_array_add(entries, entry);

		g_variant_unref(dict);
	}

	g_variant_unref(array);

	call->entries_cb(OFONO_PHONEBOOK_ERROR_NONE, entries, call->data);
	g_ptr_array_free(entries, TRUE);
	g_free(call);
}

void ofono_phonebook_get_entries(struct ofono_phonebook *pb, ofono_phonebook_entries_cb cb, void *data)
{
	struct pb_call *call = call_new(data);

	call->entries_cb = cb;
	ofono_interface_phonebook_call_get_entries(pb->remote, pb->cancellable, get_entries_cb, call);
}

static void add_entry_cb(GObject *source, GAsyncResult *res, gpointer user_data)
{
	struct pb_call *call = user_data;
	GError *error = NULL;
	guint index = 0;

	if (!ofono_interface_phonebook_call_add_entry_finish(OFONO_INTERFACE_PHONEBOOK(source), &index,
														 res, &error))
		call->write_cb(take_error(error, "AddEntry"), 0, call->data);
	else
		call->write_cb(OFONO_PHONEBOOK_ERROR_NONE, index, call->data);

	g_free(call);
}

void ofono_phonebook_add_entry(struct ofono_phonebook *pb, const char *name, const char *number,
							   ofono_phonebook_write_cb cb, void *data)
{
	struct pb_call *call = call_new(data);

	call->write_cb = cb;
	ofono_interface_phonebook_call_add_entry(pb->remote, name ? name : "", number ? number : "",
											 pb->cancellable, add_entry_cb, call);
}

static void update_entry_cb(GObject *source, GAsyncResult *res, gpointer user_data)
{
	struct pb_call *call = user_data;
	GError *error = NULL;

	if (!ofono_interface_phonebook_call_update_entry_finish(OFONO_INTERFACE_PHONEBOOK(source), res, &error))
		call->write_cb(take_error(error, "UpdateEntry"), 0, call->data);
	else
		call->write_cb(OFONO_PHONEBOOK_ERROR_NONE, call->index, call->data);

	g_free(call);
}

void ofono_phonebook_update_entry(struct ofono_phonebook *pb, guint index, const char *name,
								  const char *number, ofono_phonebook_write_cb cb, void *data)
{
	struct pb_call *call = call_new(data);

	call->write_cb = cb;
	call->index = index;
	ofono_interface_phonebook_call_update_entry(pb->remote, index, name ? name : "", number ? number : "",
												pb->cancellable, update_entry_cb, call);
}

static void delete_entry_cb(GObject *source, GAsyncResult *res, gpointer user_data)
{
	struct pb_call *call = user_data;
	GError *error = NULL;

	if (!ofono_interface_phonebook_call_delete_entry_finish(OFONO_INTERFACE_PHONEBOOK(source), res, &error))
		call->write_cb(take_error(error, "DeleteEntry"), 0, call->data);
	else
		call->write_cb(OFONO_PHONEBOOK_ERROR_NONE, call->index, call->data);

	g_free(call);
}

void ofono_phonebook_delete_entry(struct ofono_phonebook *pb, guint index,
								  ofono_phonebook_write_cb cb, void *data)
{
	struct pb_call *call = call_new(data);

	call->write_cb = cb;
	call->index = index;
	ofono_interface_phonebook_call_delete_entry(pb->remote, index, pb->cancellable, delete_entry_cb, call);
}

struct ofono_phonebook* ofono_phonebook_create(const gchar *path)
{
	struct ofono_phonebook *pb;
	GError *error = NULL;

	pb = g_new0(struct ofono_phonebook, 1);

	pb->remote = ofono_interface_phonebook_proxy_new_for_bus_sync(G_BUS_TYPE_SYSTEM,
							G_DBUS_PROXY_FLAGS_DO_NOT_LOAD_PROPERTIES, "org.ofono", path, NULL, &error);
	if (error) {
		g_warning("Unable to initialize proxy for the org.ofono.Phonebook interface: %s", error->message);
		g_error_free(error);
		g_free(pb);
		return NULL;
	}

	/* The first read of the SIM can take long; ofono answers when done */
	g_dbus_proxy_set_default_timeout(G_DBUS_PROXY(pb->remote), 120 * 1000);

	pb->path = g_strdup(path);
	pb->cancellable = g_cancellable_new();

	return pb;
}

void ofono_phonebook_free(struct ofono_phonebook *pb)
{
	if (!pb)
		return;

	g_cancellable_cancel(pb->cancellable);
	g_object_unref(pb->cancellable);
	g_object_unref(pb->remote);
	g_free(pb->path);
	g_free(pb);
}

// vim:ts=4:sw=4:noexpandtab
