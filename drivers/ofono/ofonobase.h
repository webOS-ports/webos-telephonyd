/* @@@LICENSE
*
* Copyright (c) 2012 Simon Busch <morphis@gravedo.de>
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

#ifndef OFONO_BASE_H_
#define OFONO_BASE_H_

#include <glib.h>
#include <gio/gio.h>

struct ofono_base;

enum ofono_error_type {
	OFONO_ERROR_TYPE_NOT_IMPLEMENTED = 0,
	OFONO_ERROR_TYPE_IN_PROGRESS,
	OFONO_ERROR_TYPE_INVALID_ARGUMENTS,
	OFONO_ERROR_TYPE_INVALID_FORMAT,
	OFONO_ERROR_TYPE_FAILED
};

struct ofono_error {
	enum ofono_error_type type;
	const gchar *message;
};

typedef void (*ofono_base_cb)(void *data);
typedef void (*ofono_base_result_cb)(struct ofono_error *error, void *data);
typedef void (*ofono_property_changed_cb)(const gchar *name, void *data);

/* The slots take the proxy as void*. The generated gdbus-codegen functions
 * take their own proxy type, so they are not put in the slots directly:
 * calling a function through a pointer of another type is undefined, however
 * well it works on the ABIs we build for, and clang's -fsanitize=function
 * reports every call. The macros below make typed wrappers that fit. */
typedef gboolean (*ofono_base_set_property_finish_fn)(void *proxy, GAsyncResult *res,
	GError **error);
typedef void (*ofono_base_set_property_fn)(void *proxy, const gchar *arg_property,
	GVariant *arg_value, GCancellable *cancellable, GAsyncReadyCallback callback,
	gpointer user_data);
typedef void (*ofono_base_get_properties_fn)(void *proxy, GCancellable *cancellable,
	GAsyncReadyCallback callback, gpointer user_data);
typedef gboolean (*ofono_base_get_properties_finish_fn)(void *proxy,
	GVariant **out_unnamed_arg0, GAsyncResult *res, GError **error);
typedef gboolean (*ofono_base_get_properties_sync_fn)(void *proxy, GVariant **result,
	GCancellable *cancellable, GError **error);

/*
 * Wrappers with the slots' types around a generated proxy's calls: for
 * OFONO_BASE_PROXY_GET_PROPERTIES(radio_settings, OfonoInterfaceRadioSettings,
 * ofono_interface_radio_settings) the slots take radio_settings_get_properties
 * and radio_settings_get_properties_finish.
 */
#define OFONO_BASE_PROXY_GET_PROPERTIES(name, type, iface) \
static void name##_get_properties(void *proxy, GCancellable *cancellable, \
	GAsyncReadyCallback callback, gpointer user_data) \
{ \
	iface##_call_get_properties((type *) proxy, cancellable, callback, user_data); \
} \
static gboolean name##_get_properties_finish(void *proxy, GVariant **out_unnamed_arg0, \
	GAsyncResult *res, GError **error) \
{ \
	return iface##_call_get_properties_finish((type *) proxy, out_unnamed_arg0, res, error); \
}

#define OFONO_BASE_PROXY_SET_PROPERTY(name, type, iface) \
static void name##_set_property(void *proxy, const gchar *arg_property, GVariant *arg_value, \
	GCancellable *cancellable, GAsyncReadyCallback callback, gpointer user_data) \
{ \
	iface##_call_set_property((type *) proxy, arg_property, arg_value, cancellable, \
		callback, user_data); \
} \
static gboolean name##_set_property_finish(void *proxy, GAsyncResult *res, GError **error) \
{ \
	return iface##_call_set_property_finish((type *) proxy, res, error); \
}

#define OFONO_BASE_PROXY_GET_PROPERTIES_SYNC(name, type, iface) \
static gboolean name##_get_properties_sync(void *proxy, GVariant **result, \
	GCancellable *cancellable, GError **error) \
{ \
	return iface##_call_get_properties_sync((type *) proxy, result, cancellable, error); \
}

struct ofono_base_funcs {
	void (*update_property)(const gchar *name, GVariant *value, void *user_data);

	ofono_base_set_property_finish_fn set_property_finish;
	ofono_base_set_property_fn set_property;

	ofono_base_get_properties_fn get_properties;
	ofono_base_get_properties_finish_fn get_properties_finish;

	ofono_base_get_properties_sync_fn get_properties_sync;
};

struct ofono_base* ofono_base_create(struct ofono_base_funcs *funcs, void *remote, void *user_data);
void ofono_base_free(struct ofono_base *base);

void ofono_base_set_property(struct ofono_base *base, const gchar *name, GVariant *value,
						 ofono_base_result_cb cb, gpointer user_data);

#endif

// vim:ts=4:sw=4:noexpandtab
