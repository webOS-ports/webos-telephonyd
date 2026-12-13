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

#include <glib.h>
#include <errno.h>
#include <string.h>

#include "utils.h"

#include "wanservice.h"
#include "wandriver.h"
#include "datasimcore.h"

#include "ofonobase.h"
#include "ofonomanager.h"
#include "ofonodatasim.h"
#include "ofonomodem.h"
#include "ofonoconnectioncontext.h"
#include "ofonoconnectionmanager.h"
#include "ofononetworkregistration.h"
#include "ofonotechnology.h"

#define is_flag_set(flags, flag) \
	((((flags) & (flag))) == (flag))

struct ofono_wan_data {
	struct wan_service *service;
	guint service_watch;
	struct ofono_manager *manager;
	/**
	 * Packet data runs on one SIM at a time, so rather than tracking contexts
	 * for every modem we simply follow whichever slot the user picked as the
	 * data SIM.
	 */
	int data_sim_id;
	/*
	 * The IMSI of that SIM, handed on to ofono: on a multi-SIM modem ofono's
	 * slot manager decides which slot may attach for data, so following the
	 * slot here is not enough by itself.
	 */
	gchar *data_imsi;
	struct ofono_data_sim *data_sim;
	struct ofono_modem *modem;
	struct ofono_connection_manager *cm;
	struct ofono_network_registration *netreg;
	bool status_update_pending;
	/* something changed while that request was out */
	bool status_update_again;
	/*
	 * ofono_wan_remove() ran while that request was out. ofono answers it
	 * when the ConnectionManager goes, cancelled, and later than the
	 * removal: the data is freed with that answer, not before it.
	 */
	bool removed;
	guint connman_watch;
	GDBusProxy *connman_manager_proxy;
	gboolean wan_disabled;
	gboolean pending_wan_disabled;
	/* A roam guard asked for while no data connection was there (the data
	 * SIM still being read, or swapped): applied once one appears. */
	bool roamguard_deferred;
	bool deferred_roamguard;
	gchar *current_service_path;
	guint current_service_watch;
	GDBusProxy *current_service_proxy;
};

static void free_used_instances(struct ofono_wan_data *od)
{
	ofono_data_sim_free(od->data_sim);
	od->data_sim = NULL;

	if (od->manager) {
		ofono_manager_free(od->manager);
		od->manager = 0;
	}
}

/**
 * One in-flight configuration request. Requests used to share
 * od->pending_configuration, so a second com.palm.wan/set while the first was
 * still travelling through ConnMan rewrote the first one's values and whichever
 * chain finished first cleared the shared pointer under the other. Each request
 * now owns its copy for its whole life.
 */
struct wan_set_request {
	struct ofono_wan_data *od;
	/* NULL for the one off first time setup of a cellular service */
	struct wan_configuration *configuration;
	wan_result_cb cb;
	void *data;
};

static struct wan_set_request* wan_set_request_new(struct ofono_wan_data *od,
												   const struct wan_configuration *configuration,
												   wan_result_cb cb, void *data)
{
	struct wan_set_request *req;

	req = g_new0(struct wan_set_request, 1);
	req->od = od;
	req->cb = cb;
	req->data = data;

	if (configuration) {
		req->configuration = g_new0(struct wan_configuration, 1);
		*req->configuration = *configuration;
	}

	return req;
}

/*
 * Every path through set_configuration ends here exactly once: the caller in
 * wanservice.c is holding an LSMessage that has to be answered, so a branch
 * that quietly returns without calling back leaves the client waiting forever
 * and leaks the request data.
 */
static void finish_set_configuration(struct wan_set_request *req, const struct wan_error *error)
{
	if (req->cb)
		req->cb(error, req->data);

	g_free(req->configuration);
	g_free(req);
}

static void finish_set_configuration_ok(struct wan_set_request *req)
{
	finish_set_configuration(req, NULL);
}

static void finish_set_configuration_error(struct wan_set_request *req, int code)
{
	struct wan_error error;

	error.code = code;
	finish_set_configuration(req, &error);
}

static void apply_pending_roamguard(struct wan_set_request *req);

static void current_service_autoconnect_set_cb(GObject *source, GAsyncResult *res, gpointer user_data)
{
	struct wan_set_request *req = user_data;
	GError *error = 0;

	GVariant *result = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), res, &error);
	if (error) {
		g_warning("Failed to set auto connect field for cellular service %s: %s",
				  req->od->current_service_path, error->message);
		g_error_free(error);

		finish_set_configuration_error(req, WAN_ERROR_FAILED);
		return;
	}

	g_variant_unref(result);

	/* A single set may carry both halves of the configuration. */
	apply_pending_roamguard(req);
}

static void current_service_enabled_cb(GObject *source, GAsyncResult *res, gpointer user_data)
{
	struct wan_set_request *req = user_data;
	struct ofono_wan_data *od = req->od;
	/* No configuration means this is the one off connect that configures a
	 * cellular service the first time it shows up. */
	bool enable_wanted = !req->configuration || !req->configuration->disablewan;
	GError *error = 0;
	GDBusConnection *conn = G_DBUS_CONNECTION(source);

	GVariant *result = g_dbus_connection_call_finish(conn, res, &error);
	if (error) {
		g_warning("Failed to %s current cellular service %s: %s",
				  enable_wanted ? "enable" : "disable",
				  od->current_service_path, error->message);
		g_error_free(error);

		finish_set_configuration_error(req, WAN_ERROR_FAILED);

		return;
	}

	g_variant_unref(result);

	g_dbus_connection_call(conn, "net.connman", od->current_service_path,
						   "net.connman.Service", "SetProperty",
						   g_variant_new("(sv)", "AutoConnect", g_variant_new_boolean(enable_wanted)), NULL,
						   G_DBUS_CALL_FLAGS_NONE, -1, NULL,
						   current_service_autoconnect_set_cb, req);
}

/*
 * The request carries the callback the whole sequence has to end on, so it is
 * what gets passed down the chain; the callbacks below pick it up from there.
 */
static void switch_current_service_state(struct ofono_wan_data *od, bool enable,
										 struct wan_set_request *req)
{
	GDBusConnection *conn = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, NULL);

	if (!conn) {
		g_warning("[WAN] No system bus connection to reach ConnMan");
		finish_set_configuration_error(req, WAN_ERROR_INTERNAL);
		return;
	}

	g_message("[WAN] %s current cellular service", enable ? "enabling" : "disabling");

	g_dbus_connection_call(conn, "net.connman", od->current_service_path,
						   "net.connman.Service", enable ? "Connect" : "Disconnect", NULL, NULL,
						   G_DBUS_CALL_FLAGS_NONE, -1, NULL,
						   (GAsyncReadyCallback) current_service_enabled_cb, req);

	/* the in-flight call keeps its own reference */
	g_object_unref(conn);
}

static void context_prop_changed_cb(const char *name, void *data);

static void get_contexts_cb(const struct ofono_error *error, GSList *contexts, void *data)
{
	struct cb_data *cbd = data;
	wan_get_status_cb cb = cbd->cb;
	struct ofono_wan_data *od = cbd->user;
	struct wan_status status;
	struct ofono_connection_context *context;
	struct wan_connected_service *wanservice;
	struct wan_error werr;
	GSList *iter;

	if (error || !od->cm) {
		/* No modem or no data interface: report that instead of making
		 * up an enabled, empty status */
		werr.code = WAN_ERROR_NOT_AVAILABLE;
		cb(&werr, NULL, cbd->data);
		g_free(cbd);
		return;
	}

	memset(&status, 0, sizeof(struct wan_status));

	status.state = ofono_connection_manager_get_powered(od->cm);

	/* FIXME until we have voicecall functionality and can determine wether we have an active call
	 * this is true forever */
	status.dataaccess_usable = true;

	status.wan_status = WAN_STATUS_TYPE_ENABLE;
	status.disablewan = od->wan_disabled;

	status.roam_guard = !ofono_connection_manager_get_roaming_allowed(od->cm);
	status.network_attached = ofono_connection_manager_get_attached(od->cm);

	enum ofono_connection_bearer bearer = ofono_connection_manager_get_bearer(od->cm);
	enum ofono_network_technology tech = od->netreg ?
		ofono_network_registration_get_technology(od->netreg) : OFONO_NETWORK_TECHNOLOGY_UNKNOWN;
	status.network_type = select_wan_network_type(bearer, tech);

	for (iter = contexts; iter != NULL; iter = g_slist_next(iter)) {
		context = iter->data;

		ofono_connection_context_register_prop_changed_cb(context, context_prop_changed_cb, od);

		wanservice = g_new0(struct wan_connected_service, 1);

		switch (ofono_connection_context_get_type(context)) {
		case OFONO_CONNECTION_CONTEXT_TYPE_INTERNET:
			wanservice->services[WAN_SERVICE_TYPE_INTERNET] = true;
			break;
		case OFONO_CONNECTION_CONTEXT_TYPE_MMS:
			wanservice->services[WAN_SERVICE_TYPE_MMS] = true;
			break;
		default:
			break;
		}

		wanservice->ipaddress = ofono_connection_context_get_address(context);
		wanservice->connection_status = ofono_connection_context_get_active(context) ?
					WAN_CONNECTION_STATUS_ACTIVE : WAN_CONNECTION_STATUS_DISCONNECTED;

		/* FIXME to what we have to set the following field? */
		wanservice->req_status = WAN_REQUEST_STATUS_CONNECT_SUCCEEDED;

		/* If at least one service is active we report a active connection */
		if (wanservice->connection_status == WAN_CONNECTION_STATUS_ACTIVE)
			status.connection_status = WAN_CONNECTION_STATUS_ACTIVE;

		status.connected_services = g_slist_append(status.connected_services, wanservice);
	}

	cb(NULL, &status, cbd->data);

	g_slist_free_full(status.connected_services, g_free);
	g_free(cbd);
}

void ofono_wan_get_status(struct wan_service *service, wan_get_status_cb cb, void *data)
{
	struct ofono_wan_data *od = wan_service_get_data(service);
	struct cb_data *cbd = NULL;

	cbd = cb_data_new(cb, data);
	cbd->user = od;

	/* we need to retrieve all available connection contexts first */
	ofono_connection_manager_get_contexts(od->cm, get_contexts_cb, cbd);
}

/* Registered as an ofono_base_result_cb, so the error it gets is an ofono one:
 * it used to be declared taking a struct wan_error and passed that straight on
 * to the wan layer, which then read an ofono_error as if it were a wan_error. */
static void roamguard_set_cb(struct ofono_error *error, void *data)
{
	struct wan_set_request *req = data;

	if (error)
		finish_set_configuration_error(req, WAN_ERROR_FAILED);
	else
		finish_set_configuration_ok(req);
}

/*
 * Second half of a set: RoamingAllowed is a property of ofono's
 * ConnectionManager and has nothing to do with the ConnMan cellular service
 * the disablewan half drives, so it is applied on its own terms.
 */
static void apply_pending_roamguard(struct wan_set_request *req)
{
	struct ofono_wan_data *od = req->od;
	struct wan_configuration *configuration = req->configuration;

	if (!configuration ||
		!is_flag_set(configuration->flags, WAN_CONFIGURATION_TYPE_ROAMGUARD)) {
		finish_set_configuration_ok(req);
		return;
	}

	/* Whatever was waiting is overtaken by this request. */
	od->roamguard_deferred = false;

	switch (datasim_roamguard_action(od->cm != NULL, configuration->roamguard,
									 od->cm && ofono_connection_manager_get_roaming_allowed(od->cm))) {
	case DATASIM_ROAMGUARD_DEFER:
		/*
		 * Answering "not available" here dropped the setting, and the SIM
		 * that took data a moment later never got it.
		 */
		g_message("[WAN] No data connection yet, the roam guard is set once there is one");
		od->roamguard_deferred = true;
		od->deferred_roamguard = configuration->roamguard;
		finish_set_configuration_ok(req);
		return;
	case DATASIM_ROAMGUARD_NOTHING:
		/* Already where the caller wants it. Still an answered request. */
		finish_set_configuration_ok(req);
		return;
	case DATASIM_ROAMGUARD_APPLY:
		break;
	}

	ofono_connection_manager_set_roaming_allowed(od->cm, !configuration->roamguard,
												 roamguard_set_cb, req);
}

static void deferred_roamguard_set_cb(struct ofono_error *error, void *data)
{
	if (error)
		g_warning("[WAN] Failed to set the roam guard that was waiting for a data connection");
}

/*
 * The connection manager reports RoamingAllowed once its properties are read,
 * so that is when a waiting roam guard can be compared and written.
 */
static void apply_deferred_roamguard(struct ofono_wan_data *od)
{
	if (!od->roamguard_deferred || !od->cm)
		return;

	od->roamguard_deferred = false;

	if (datasim_roamguard_action(true, od->deferred_roamguard,
								 ofono_connection_manager_get_roaming_allowed(od->cm)) !=
		DATASIM_ROAMGUARD_APPLY)
		return;

	g_message("[WAN] Setting the roam guard that was waiting for a data connection");
	ofono_connection_manager_set_roaming_allowed(od->cm, !od->deferred_roamguard,
												 deferred_roamguard_set_cb, NULL);
}

void ofono_wan_set_configuration(struct wan_service *service, struct wan_configuration *configuration,
									   wan_result_cb cb, void *data)
{
	struct ofono_wan_data *od = wan_service_get_data(service);
	struct wan_set_request *req;

	req = wan_set_request_new(od, configuration, cb, data);

	if (is_flag_set(configuration->flags, WAN_CONFIGURATION_TYPE_DISABLEWAN) &&
		configuration->disablewan != od->wan_disabled) {
		/*
		 * Only this half needs a ConnMan cellular service: it connects and
		 * disconnects one. Refusing the whole call without it meant a plain
		 * roamguard write was answered "not available" whenever no cellular
		 * service was registered, which is most of the time on a device
		 * running off WiFi.
		 */
		if (!od->current_service_path) {
			finish_set_configuration_error(req, WAN_ERROR_NOT_AVAILABLE);
			return;
		}

		switch_current_service_state(od, !configuration->disablewan, req);
		return;
	}

	/* Nothing to do for disablewan, so go straight to the roamguard half;
	 * it answers the request whether or not it has anything to apply. */
	apply_pending_roamguard(req);
}

static void send_status_update_cb(void *data);

static void get_status_cb(const struct wan_error *error, struct wan_status *status, void *data)
{
	struct ofono_wan_data *od = data;

	if (od->removed) {
		g_free(od);
		return;
	}

	od->status_update_pending = false;

	if (!error) {
		wan_service_status_changed_notify(od->service, status);
	}

	/*
	 * Changes that came while the request was out were folded into it, but
	 * it may have answered before them, or failed: it is cancelled when
	 * packet data moves to the other SIM, which telephonyd does at every
	 * start, just as the new modem's properties come in. Without another
	 * round subscribers heard nothing more until something else changed.
	 */
	if (od->status_update_again) {
		od->status_update_again = false;
		send_status_update_cb(od);
	}
}

static void send_status_update_cb(void *data)
{
	struct ofono_wan_data *od = data;

	if (od->status_update_pending) {
		od->status_update_again = true;
		return;
	}

	od->status_update_pending = true;
	ofono_wan_get_status(od->service, get_status_cb, od);
}

static void manager_property_changed_cb(const gchar *name, void *data)
{
	if (g_str_equal(name, "RoamingAllowed"))
		apply_deferred_roamguard(data);

	send_status_update_cb(data);
}

static void context_prop_changed_cb(const char *name, void *data)
{
	send_status_update_cb(data);
}

static void network_prop_changed_cb(const gchar *name, void *data)
{
	send_status_update_cb(data);
}

static void modem_prop_changed_cb(const gchar *name, void *data)
{
	struct ofono_wan_data *od = data;
	const char *path = ofono_modem_get_path(od->modem);

	if (g_str_equal(name, "Interfaces")) {
		if (!od->cm && ofono_modem_is_interface_supported(od->modem, OFONO_MODEM_INTERFACE_CONNECTION_MANAGER)) {
			od->cm = ofono_connection_manager_create(path);
			ofono_connection_manager_register_prop_changed_cb(od->cm, manager_property_changed_cb, od);
			ofono_connection_manager_register_contexts_changed_cb(od->cm, send_status_update_cb, od);
		}
		else if (od->cm && !ofono_modem_is_interface_supported(od->modem, OFONO_MODEM_INTERFACE_CONNECTION_MANAGER)) {
			ofono_connection_manager_free(od->cm);
			od->cm = NULL;
		}
		if (!od->netreg && ofono_modem_is_interface_supported(od->modem, OFONO_MODEM_INTERFACE_NETWORK_REGISTRATION)) {
			od->netreg = ofono_network_registration_create(path);
			ofono_network_registration_register_prop_changed_handler(od->netreg, network_prop_changed_cb, od);
		}
		else if (od->netreg && !ofono_modem_is_interface_supported(od->modem, OFONO_MODEM_INTERFACE_NETWORK_REGISTRATION)) {
			ofono_network_registration_free(od->netreg);
			od->netreg = NULL;
			send_status_update_cb(od);
		}
	}
}

static void detach_from_modem(struct ofono_wan_data *od)
{
	if (od->cm) {
		ofono_connection_manager_free(od->cm);
		od->cm = NULL;
	}

	if (od->netreg) {
		ofono_network_registration_free(od->netreg);
		od->netreg = NULL;
	}

	if (od->modem) {
		ofono_modem_unref(od->modem);
		od->modem = NULL;
	}
}

static void select_data_modem(struct ofono_wan_data *data)
{
	const GList *modems = NULL;
	struct ofono_modem *modem = NULL;

	if (!data->manager)
		return;

	modems = ofono_manager_get_modems(data->manager);

	if (data->data_sim_id >= 0)
		modem = g_list_nth_data((GList*) modems, data->data_sim_id);

	/* fall back to the first modem when the configured slot is not there */
	if (!modem && modems)
		modem = modems->data;

	if (modem && data->modem &&
		g_strcmp0(ofono_modem_get_path(modem), ofono_modem_get_path(data->modem)) == 0)
		return;

	detach_from_modem(data);

	if (!modem) {
		send_status_update_cb(data);
		return;
	}

	ofono_modem_ref(modem);
	data->modem = modem;

	ofono_modem_register_prop_changed_handler(data->modem, modem_prop_changed_cb, data);

	/*
	 * The Interfaces property handler sets up the ConnectionManager and
	 * NetworkRegistration, but only runs when ofono reports a change. A
	 * modem that was already known (the other SIM's, when packet data moves
	 * to it) has its interfaces up already and reports no change, which
	 * left getstatus answering "Not available" for good. Apply what is
	 * known now; a later change still comes through the handler.
	 */
	modem_prop_changed_cb("Interfaces", data);

	send_status_update_cb(data);
}

static void modems_changed_cb(gpointer user_data)
{
	select_data_modem(user_data);
}

/**
 * The user (or the telephony service) moved packet data to another SIM: tell
 * ofono, drop the contexts of the old modem and follow the new one. imsi is
 * NULL while the SIM has not been read yet; the telephony service calls again
 * once it is known.
 */
void ofono_wan_set_data_sim(struct wan_service *service, int sim_id, const char *imsi)
{
	struct ofono_wan_data *od = wan_service_get_data(service);

	if (!od)
		return;

	if (imsi && g_strcmp0(od->data_imsi, imsi) != 0) {
		g_free(od->data_imsi);
		od->data_imsi = g_strdup(imsi);
		ofono_data_sim_set_imsi(od->data_sim, imsi);
	}

	if (od->data_sim_id == sim_id)
		return;

	g_message("[WAN] moving packet data to SIM %d", sim_id);

	od->data_sim_id = sim_id;

	select_data_modem(od);
}

int ofono_wan_get_data_sim(struct wan_service *service)
{
	struct ofono_wan_data *od = wan_service_get_data(service);

	return od ? od->data_sim_id : -1;
}

static void service_appeared_cb(GDBusConnection *conn, const gchar *name, const gchar *name_owner,
								gpointer user_data)
{
	struct ofono_wan_data *od = user_data;

	g_message("ofono dbus service available");

	if (od->manager)
		return;

	od->manager = ofono_manager_create();
	ofono_manager_set_modems_changed_callback(od->manager, modems_changed_cb, od);

	/* ofono may have restarted and lost track of it: say it again */
	od->data_sim = ofono_data_sim_create();
	ofono_data_sim_set_imsi(od->data_sim, od->data_imsi);
}

static void service_vanished_cb(GDBusConnection *conn, const gchar *name, gpointer user_data)
{
	struct ofono_wan_data *od = user_data;

	g_message("ofono dbus service disappeared");

	detach_from_modem(od);
	free_used_instances(od);
}

static void handle_current_service_property(struct ofono_wan_data *od, const gchar *name, GVariant *value)
{
	GVariant *state_v = 0;
	const gchar *state = 0;
	gboolean wan_disable_before = od->wan_disabled;

	if (g_strcmp0(name, "State") == 0) {
		state_v = g_variant_get_variant(value);
		state = g_variant_get_string(state_v, NULL);

		if (g_strcmp0(state, "ready") == 0 || g_strcmp0(state, "online") == 0)
			od->wan_disabled = FALSE;
		else
			od->wan_disabled = TRUE;

		g_variant_unref(state_v);
	}

	if (od->wan_disabled != wan_disable_before)
		send_status_update_cb(od);
}

static void current_service_signal_cb(GDBusProxy *proxy, gchar *sender_name, gchar *signal_name,
									  GVariant *parameters, gpointer user_data)
{
	struct ofono_wan_data *od = user_data;
	GVariant *prop_name = 0, *prop_value = 0;
	const gchar *name = 0;

	if (g_strcmp0(signal_name, "PropertyChanged") != 0)
		return;

	prop_name = g_variant_get_child_value(parameters, 0);
	prop_value = g_variant_get_child_value(parameters, 1);
	name = g_variant_get_string(prop_name, NULL);

	handle_current_service_property(od, name, prop_value);

	g_variant_unref(prop_name);
	g_variant_unref(prop_value);
}

static void cellular_service_setup_cb(const struct wan_error* error, void *data)
{
	if (error) {
		g_message("[WAN] Failed to connect to cellular service");
		return;
	}

	g_message("[WAN] Successfully connected to celluar service the first time");
}

static void release_current_cellular_service(struct ofono_wan_data *od)
{
	if (od->current_service_proxy) {
		if (od->current_service_watch)
			g_signal_handler_disconnect(od->current_service_proxy,
								od->current_service_watch);
		g_object_unref(od->current_service_proxy);
	}

	g_free(od->current_service_path);
	od->current_service_path = NULL;
	od->current_service_proxy = 0;
	od->current_service_watch = 0;
}

static void assign_current_cellular_service(struct ofono_wan_data *od, const gchar *path, GVariant *properties)
{
	GVariant *property = 0, *prop_name = 0, *prop_value = 0, *favorite_v = 0;
	gsize n = 0;
	const gchar *name = 0;
	GDBusProxy *proxy = NULL;

	/* Whatever was assigned before is gone or being replaced; a stale proxy
	 * left connected here kept feeding State changes of the old service
	 * into od->wan_disabled after every ConnMan restart. */
	release_current_cellular_service(od);

	if (!path)
		return;

	proxy = g_dbus_proxy_new_for_bus_sync(G_BUS_TYPE_SYSTEM,
										  G_DBUS_PROXY_FLAGS_DO_NOT_LOAD_PROPERTIES,
										  NULL, "net.connman",
										  path, "net.connman.Service",
										  NULL, NULL);
	if (!proxy) {
		g_warning("[WAN] Failed to create a proxy for cellular service %s", path);
		return;
	}

	od->current_service_path = g_strdup(path);
	od->current_service_proxy = proxy;
	od->current_service_watch = g_signal_connect(od->current_service_proxy, "g-signal",
												 G_CALLBACK(current_service_signal_cb), od);

	for (n = 0; n < g_variant_n_children(properties); n++) {
		property = g_variant_get_child_value(properties, n);

		prop_name = g_variant_get_child_value(property, 0);
		prop_value = g_variant_get_child_value(property, 1);

		name = g_variant_get_string(prop_name, NULL);

		if (g_strcmp0(name, "Favorite") == 0) {
			favorite_v = g_variant_get_variant(prop_value);

			if (!g_variant_get_boolean(favorite_v)) {
				g_message("[WAN] Found a not yet configured cellular service; connecting to it for the first time");

				switch_current_service_state(od, true,
					wan_set_request_new(od, NULL, cellular_service_setup_cb, NULL));
			}

			g_variant_unref(favorite_v);
		}

		handle_current_service_property(od, name, prop_value);

		g_variant_unref(prop_value);
		g_variant_unref(prop_name);
		g_variant_unref(property);
	}
}

static void update_from_service_list(struct ofono_wan_data *od, GVariant *service_list)
{
	GVariant *service = 0, *object_path = 0, *properties = 0;
	const gchar *path = 0;
	gboolean found = FALSE;
	gsize n = 0;

	for (n = 0; n < g_variant_n_children(service_list); n++) {
		service = g_variant_get_child_value(service_list, n);
		object_path = g_variant_get_child_value(service, 0);
		properties = g_variant_get_child_value(service, 1);
		path = g_variant_get_string(object_path, NULL);

		if (g_strrstr(path, "cellular") != 0) {
			g_message("[WAN] Found a cellular service %s", path);
			/* FIXME we assume here that we only have one cellular service. When
			 * we come to the point where we support multi-sim modems we have to
			 * revisit this decision */
			assign_current_cellular_service(od, path, properties);
			found = TRUE;
		}

		g_variant_unref(properties);
		g_variant_unref(object_path);
		g_variant_unref(service);

		if (found)
			break;
	}

	if (!found) {
		g_message("[WAN] Didn't find a cellular service");
		assign_current_cellular_service(od, NULL, NULL);
	}
}

static void update_from_changed_services(struct ofono_wan_data *od, GVariant *parameters)
{
	GVariant *services_added = 0;
	GVariant *services_removed = 0;
	gsize n = 0;
	gboolean done = FALSE;

	services_added = g_variant_get_child_value(parameters, 0);
	services_removed = g_variant_get_child_value(parameters, 1);

	if (!od->current_service_path)
		update_from_service_list(od, services_added);

	if (od->current_service_path) {
		for (n = 0; n < g_variant_n_children(services_removed); n++) {
			GVariant *service = g_variant_get_child_value(services_removed, n);
			const gchar *path = g_variant_get_string(service, NULL);

			if (g_strcmp0(od->current_service_path, path) == 0) {
				g_warning("[WAN] Current cellular service %s disappeared", path);

				/* current_service_watch is a signal handler id;
				 * g_source_remove() on it could kill an unrelated
				 * timeout or watch that happened to share the number */
				release_current_cellular_service(od);

				done = TRUE;
			}

			g_variant_unref(service);

			if (done)
				break;
		}
	}

	g_variant_unref(services_added);
	g_variant_unref(services_removed);
}

static void services_changed_cb(GDBusProxy *proxy, gchar *sender_name, gchar *signal_name,
									  GVariant *parameters, gpointer user_data)
{
	struct ofono_wan_data *od = user_data;

	if (g_strcmp0(signal_name, "ServicesChanged") != 0)
		return;

	update_from_changed_services(od, parameters);
}

static void connman_manager_get_services_cb(GObject *source, GAsyncResult *res, gpointer user_data)
{
	struct ofono_wan_data *od = user_data;
	GError *error = 0;
	GVariant *service_list = 0, *response = 0;

	response = g_dbus_proxy_call_finish(G_DBUS_PROXY(source), res, &error);
	if (error) {
		g_warning("Failed to list services from connman manager: %s", error->message);
		g_error_free(error);
		return;
	}

	service_list = g_variant_get_child_value(response, 0);

	g_message("[WAN] got %" G_GSIZE_FORMAT " services from connman", g_variant_n_children(service_list));

	update_from_service_list(od, service_list);

	g_variant_unref(service_list);
	g_variant_unref(response);
}

static void connman_manager_proxy_connect_cb(GObject *source, GAsyncResult *res, gpointer user_data)
{
	struct ofono_wan_data *od = user_data;
	GError *error = 0;

	if (od->connman_manager_proxy) {
		g_signal_handlers_disconnect_by_data(od->connman_manager_proxy, od);
		g_object_unref(od->connman_manager_proxy);
		od->connman_manager_proxy = 0;
	}

	od->connman_manager_proxy = g_dbus_proxy_new_finish(res, &error);
	if (error) {
		g_warning("Failed to create proxy for connman manager service: %s", error->message);
		g_error_free(error);
		return;
	}

	g_message("[WAN] successfully created proxy for connman manager");

	g_signal_connect(od->connman_manager_proxy, "g-signal", G_CALLBACK(services_changed_cb), od);

	g_dbus_proxy_call(od->connman_manager_proxy, "GetServices", NULL, G_DBUS_CALL_FLAGS_NONE,
					  -1, NULL, (GAsyncReadyCallback) connman_manager_get_services_cb, od);
}

static void connman_appeared_cb(GDBusConnection *conn, const gchar *name, const gchar *name_owner,
								gpointer user_data)
{
	struct ofono_wan_data *od = user_data;

	g_message("connman dbus service available");

	g_dbus_proxy_new_for_bus(G_BUS_TYPE_SYSTEM,
							 G_DBUS_PROXY_FLAGS_DO_NOT_LOAD_PROPERTIES,
							 NULL, "net.connman", "/", "net.connman.Manager",
							 NULL, (GAsyncReadyCallback) connman_manager_proxy_connect_cb,
							 od);
}

static void connman_vanished_cb(GDBusConnection *conn, const gchar *name, gpointer user_data)
{
	struct ofono_wan_data *od = user_data;

	g_message("connman dbus service disappeared");

	/* Its services are gone with it */
	release_current_cellular_service(od);

	if (od->connman_manager_proxy) {
		g_signal_handlers_disconnect_by_data(od->connman_manager_proxy, od);
		g_object_unref(od->connman_manager_proxy);
		od->connman_manager_proxy = 0;
	}
}

int ofono_wan_probe(struct wan_service *service)
{
	struct ofono_wan_data *data;

	data = g_try_new0(struct ofono_wan_data, 1);
	if (!data)
		return -ENOMEM;

	wan_service_set_data(service, data);
	data->service = service;
	data->data_sim_id = 0;

	data->service_watch = g_bus_watch_name(G_BUS_TYPE_SYSTEM, "org.ofono", G_BUS_NAME_WATCHER_FLAGS_NONE,
					 service_appeared_cb, service_vanished_cb, data, NULL);

	data->connman_watch = g_bus_watch_name(G_BUS_TYPE_SYSTEM, "net.connman", G_BUS_NAME_WATCHER_FLAGS_NONE,
					connman_appeared_cb, connman_vanished_cb, data, NULL);

	return 0;
}

void ofono_wan_remove(struct wan_service *service)
{
	struct ofono_wan_data *data;

	data = wan_service_get_data(service);
	if (!data)
		return;

	g_bus_unwatch_name(data->service_watch);
	g_bus_unwatch_name(data->connman_watch);

	release_current_cellular_service(data);

	if (data->connman_manager_proxy) {
		g_signal_handlers_disconnect_by_data(data->connman_manager_proxy, data);
		g_object_unref(data->connman_manager_proxy);
		data->connman_manager_proxy = 0;
	}

	detach_from_modem(data);
	free_used_instances(data);

	g_free(data->data_imsi);
	data->data_imsi = NULL;

	wan_service_set_data(service, NULL);

	/* the request still out holds it: get_status_cb() frees it */
	if (data->status_update_pending)
		data->removed = true;
	else
		g_free(data);
}

struct wan_driver ofono_wan_driver = {
	.probe =		ofono_wan_probe,
	.remove =		ofono_wan_remove,
	.get_status = 		ofono_wan_get_status,
	.set_data_sim =		ofono_wan_set_data_sim,
	.get_data_sim =		ofono_wan_get_data_sim,
	.set_configuration = 		ofono_wan_set_configuration,
};

// vim:ts=4:sw=4:noexpandtab
