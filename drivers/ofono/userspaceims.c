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

#include "ofonobase.h"
#include "userspaceims.h"

#define IMS_SERVICE   "org.webosports.Ims"
#define IMS_PATH      "/org/webosports/Ims"
#define IMS_REG_IFACE "org.webosports.Ims.Registration"

struct userspace_ims_info {
	GDBusProxy *proxy;
	ofono_property_changed_cb changed_cb;
	void *changed_data;
};

static void notify_changed(struct userspace_ims_info *info)
{
	if (info->changed_cb)
		info->changed_cb("Bearer", info->changed_data);
}

static void properties_changed_cb(GDBusProxy *proxy, GVariant *changed,
								   GStrv invalidated, gpointer user_data)
{
	(void) proxy;
	(void) changed;
	(void) invalidated;

	notify_changed(user_data);
}

/* imsd starting or stopping: its registration appears or vanishes with it */
static void name_owner_changed_cb(GObject *object, GParamSpec *pspec, gpointer user_data)
{
	(void) object;
	(void) pspec;

	notify_changed(user_data);
}

struct userspace_ims_info *userspace_ims_create(void)
{
	struct userspace_ims_info *info;
	GError *error = NULL;

	info = g_new0(struct userspace_ims_info, 1);

	/* Loads the properties and tracks the name owner: luneos-imsd may start
	 * after us, and the proxy picks up its registration when it does. */
	info->proxy = g_dbus_proxy_new_for_bus_sync(G_BUS_TYPE_SYSTEM, G_DBUS_PROXY_FLAGS_NONE,
								NULL, IMS_SERVICE, IMS_PATH, IMS_REG_IFACE, NULL, &error);
	if (error) {
		g_warning("Unable to initialize proxy for the %s interface: %s", IMS_REG_IFACE,
				  error->message);
		g_error_free(error);
		g_free(info);
		return NULL;
	}

	g_signal_connect(info->proxy, "g-properties-changed",
					 G_CALLBACK(properties_changed_cb), info);
	g_signal_connect(info->proxy, "notify::g-name-owner",
					 G_CALLBACK(name_owner_changed_cb), info);

	return info;
}

void userspace_ims_free(struct userspace_ims_info *info)
{
	if (!info)
		return;

	if (info->proxy)
		g_object_unref(info->proxy);

	g_free(info);
}

void userspace_ims_register_changed_handler(struct userspace_ims_info *info,
											 ofono_property_changed_cb cb, void *data)
{
	if (!info)
		return;

	info->changed_cb = cb;
	info->changed_data = data;
}

/* true while luneos-imsd is registered to IMS over the ePDG (Wi-Fi) */
static gboolean registered_over_wifi(struct userspace_ims_info *info)
{
	GVariant *state_v, *bearer_v;
	gboolean wifi = FALSE;

	if (!info || !info->proxy)
		return FALSE;

	/* No properties to read until luneos-imsd owns the name */
	if (!g_dbus_proxy_get_name_owner(info->proxy))
		return FALSE;

	state_v = g_dbus_proxy_get_cached_property(info->proxy, "State");
	bearer_v = g_dbus_proxy_get_cached_property(info->proxy, "Bearer");

	if (state_v && bearer_v)
		wifi = g_strcmp0(g_variant_get_string(state_v, NULL), "registered") == 0 &&
			   g_strcmp0(g_variant_get_string(bearer_v, NULL), "iwlan") == 0;

	if (state_v)
		g_variant_unref(state_v);
	if (bearer_v)
		g_variant_unref(bearer_v);

	return wifi;
}

void userspace_ims_fill_network_status(struct userspace_ims_info *info,
									   struct telephony_network_status *status)
{
	if (!registered_over_wifi(info))
		return;

	status->ims_registered = true;
	status->ims_voice_capable = true;
	status->volte = true;
	status->vowifi = true;
	status->ims_bearer = "wifi";
}

// vim:ts=4:sw=4:noexpandtab
