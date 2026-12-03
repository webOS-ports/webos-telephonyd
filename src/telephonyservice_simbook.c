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
 * The SIM phonebook, with legacy webOS's simbook* methods, which
 * com.palm.service.contacts.sim calls to keep the contacts on the SIM in
 * step with the Contacts app's. Only the ADN phonebook ("type": "adn", or
 * no type) is there.
 *
 * Every reply has "errorCode" and "errorText". Legacy clients take errorCode 0
 * for success, and TELEPHONY_ERROR_NOT_IMPLEMENTED is 0, so a failed request's
 * errorCode is its TELEPHONY_ERROR_* plus one:
 *
 *   1 not supported (only "adn" is there)   5 busy
 *   2 internal error                        6 failed
 *   3 invalid argument                      7 no entry at that index
 *   4 not available (no SIM phonebook)      8 no free record
 */

/* The errorCode of a failed request with that error */
#define SIMBOOK_ERROR_CODE(error) ((error) + 1)

#include <string.h>

#include <glib.h>
#include <pbnjson.h>
#include <luna-service2/lunaservice.h>

#include "telephonydriver.h"
#include "telephonyservice.h"
#include "telephonyservice_internal.h"
#include "utils.h"
#include "luna_service_utils.h"

/* The largest index a request can name: ofono's are 32 bit */
#define SIMBOOK_INDEX_MAX	G_MAXINT32

static const char* simbook_error_text(int code)
{
	switch (code) {
	case TELEPHONY_ERROR_NOT_AVAILABLE:
		return "The SIM phonebook is not available";
	case TELEPHONY_ERROR_ALREADY_INPROGRESS:
		return "The SIM phonebook is busy";
	case TELEPHONY_ERROR_INVALID_ARGUMENT:
		return "The name or number does not fit the SIM";
	case TELEPHONY_ERROR_NOT_IMPLEMENTED:
		return "Not supported by the SIM";
	case TELEPHONY_ERROR_NOT_FOUND:
		return "No such entry";
	case TELEPHONY_ERROR_NO_SPACE:
		return "The SIM phonebook is full";
	default:
		break;
	}

	return "The SIM phonebook failed";
}

static jvalue_ref reply_new(const struct luna_service_req_data *req_data, const struct telephony_error *error)
{
	jvalue_ref reply_obj = jobject_create();

	jobject_put(reply_obj, J_CSTR_TO_JVAL("returnValue"), jboolean_create(error == NULL));
	telephony_service_add_sim_id(reply_obj, req_data->sim_id);
	jobject_put(reply_obj, J_CSTR_TO_JVAL("errorCode"),
				jnumber_create_i32(error ? SIMBOOK_ERROR_CODE(error->code) : 0));
	jobject_put(reply_obj, J_CSTR_TO_JVAL("errorText"),
				jstring_create(error ? simbook_error_text(error->code) : "success"));

	if (req_data->subscribed)
		jobject_put(reply_obj, J_CSTR_TO_JVAL("subscribed"), jboolean_create(true));

	return reply_obj;
}

/* Sends reply_obj, releases it and req_data */
static void reply_send(struct luna_service_req_data *req_data, jvalue_ref reply_obj)
{
	if (!luna_service_message_validate_and_send(req_data->handle, req_data->message, reply_obj))
		luna_service_message_reply_error_internal(req_data->handle, req_data->message);

	j_release(&reply_obj);
	luna_service_req_data_free(req_data);
}

static int simbook_result_finish(const struct telephony_error *error, void *data)
{
	struct luna_service_req_data *req_data = data;

	reply_send(req_data, reply_new(req_data, error));
	return 0;
}

/*
 * Parses the request: -> NULL after answering it, when it is not one for
 * the ADN phonebook or not well formed. *params is the parsed payload,
 * jinvalid() for an empty one; the caller releases it.
 */
static struct luna_service_req_data* begin_simbook_request(struct telephony_service *service, LSHandle *handle,
														   LSMessage *message, const char *method,
														   bool subscribable, jvalue_ref *params)
{
	struct luna_service_req_data *req_data;
	jvalue_ref type_obj = NULL;
	raw_buffer type;

	req_data = telephony_service_begin_request(service, handle, message, method, TELEPHONY_SIM_ROLE_VOICE,
											   !subscribable, subscribable, params);
	if (!req_data)
		return NULL;

	if (jis_object(*params) && jobject_get_exists(*params, J_CSTR_TO_BUF("type"), &type_obj)) {
		if (!jis_string(type_obj)) {
			luna_service_message_reply_error_invalid_params(handle, message);
			goto failed;
		}

		type = jstring_get_fast(type_obj);
		if (type.m_len != 3 || strncmp(type.m_str, "adn", 3) != 0) {
			struct telephony_error error = { .code = TELEPHONY_ERROR_NOT_IMPLEMENTED };

			simbook_result_finish(&error, req_data);
			return NULL;
		}
	}

	return req_data;

failed:
	luna_service_req_data_free(req_data);
	return NULL;
}

/*
 * An index of the request: -> false when it has one that is not an integer
 * from 0 to SIMBOOK_INDEX_MAX. Without one *index is 0.
 */
static bool get_index(jvalue_ref params, const char *key, unsigned int *index)
{
	jvalue_ref index_obj = NULL;
	int64_t value;

	*index = 0;

	if (!jis_object(params) || !jobject_get_exists(params, j_cstr_to_buffer(key), &index_obj))
		return true;

	if (!jis_number(index_obj) || jnumber_get_i64(index_obj, &value) != CONV_OK ||
			value < 0 || value > SIMBOOK_INDEX_MAX)
		return false;

	*index = (unsigned int) value;
	return true;
}

/* A string of the request: -> false when it has one that is not a string.
 * Without one *value is NULL; the caller frees it. */
static bool get_string(jvalue_ref params, const char *key, gchar **value)
{
	jvalue_ref string_obj = NULL;
	raw_buffer buf;

	*value = NULL;

	if (!jis_object(params) || !jobject_get_exists(params, j_cstr_to_buffer(key), &string_obj))
		return true;

	if (!jis_string(string_obj))
		return false;

	buf = jstring_get_fast(string_obj);
	*value = g_strndup(buf.m_str, buf.m_len);
	return true;
}

/* has_op: the driver has the method's operation */
static bool check_driver(LSHandle *handle, LSMessage *message, bool has_op, const char *method)
{
	if (has_op)
		return true;

	g_warning("No implementation available for service %s API method", method);
	luna_service_message_reply_error_not_implemented(handle, message);
	return false;
}

/* ------------------------------------------------------------------------
 * simbookStatusQuery
 * ------------------------------------------------------------------------ */

/*
 * The slot's simbookStatusQuery _rev, a new one when bump. Legacy clients keep
 * an activity on simbookStatusQuery that fires when _rev is not the one they
 * last saw, and read the phonebook again then. It goes up by one, but never
 * below the time in seconds: a value from before a restart is not seen again.
 */
static gint64 simbook_rev(struct telephony_service *service, int sim_id, bool bump)
{
	struct telephony_sim_state *sim = telephony_service_sim_state(service, sim_id);
	gint64 now = g_get_real_time() / G_USEC_PER_SEC;

	if (!sim)
		return -1;

	if (bump || sim->simbook_rev == 0)
		sim->simbook_rev = MAX(sim->simbook_rev + 1, now);

	return sim->simbook_rev;
}

static void put_status(jvalue_ref reply_obj, bool ready, gint64 rev)
{
	jvalue_ref extended_obj = jobject_create();

	jobject_put(reply_obj, J_CSTR_TO_JVAL("_rev"), jnumber_create_i64(rev));

	jobject_put(extended_obj, J_CSTR_TO_JVAL("ready"), jboolean_create(ready));
	/* legacy webOS: an ADN or SDN phonebook is ready when this is not -1 */
	jobject_put(extended_obj, J_CSTR_TO_JVAL("adnReady"), jnumber_create_i32(ready ? 0 : -1));
	jobject_put(extended_obj, J_CSTR_TO_JVAL("sdnReady"), jnumber_create_i32(-1));
	jobject_put(reply_obj, J_CSTR_TO_JVAL("extended"), extended_obj);
}

void telephony_service_simbook_status_notify(struct telephony_service *service, int sim_id, bool ready)
{
	struct luna_service_req_data req_data;
	jvalue_ref reply_obj;

	if (!telephony_service_sim_state(service, sim_id))
		return;

	memset(&req_data, 0, sizeof(req_data));
	req_data.sim_id = sim_id;

	reply_obj = reply_new(&req_data, NULL);
	put_status(reply_obj, ready, simbook_rev(service, sim_id, true));
	telephony_service_post_sim_subscription(service, "simbookStatusQuery", sim_id,
											TELEPHONY_SIM_ROLE_VOICE, reply_obj);
	j_release(&reply_obj);
}

static int simbook_status_query_finish(const struct telephony_error *error, bool ready, void *data)
{
	struct luna_service_req_data *req_data = data;
	jvalue_ref reply_obj = reply_new(req_data, error);

	if (!error)
		put_status(reply_obj, ready, simbook_rev(req_data->user_data, req_data->sim_id, false));

	reply_send(req_data, reply_obj);
	return 0;
}

/**
 * @brief Whether the SIM phonebook can be read and written
 *
 * JSON format:
 *  request:
 *    { "subscribe": <boolean, optional>, "simId": <integer, optional> }
 *  response, and on each change for a subscriber:
 *    {
 *       "returnValue": true, "errorCode": 0, "errorText": "success",
 *       "_rev": <integer: a new one each time the phonebook comes or goes>,
 *       "extended": { "ready": <boolean>, "adnReady": <0 or -1>, "sdnReady": -1 }
 *    }
 **/
bool _service_simbook_status_query_cb(LSHandle *handle, LSMessage *message, void *user_data)
{
	struct telephony_service *service = user_data;
	struct luna_service_req_data *req_data;
	jvalue_ref params = NULL;

	if (!check_driver(handle, message, service->driver && service->driver->simbook_status_query,
					  "simbookStatusQuery"))
		return true;

	req_data = begin_simbook_request(service, handle, message, "simbookStatusQuery", true, &params);
	if (!jis_null(params))
		j_release(&params);
	if (!req_data)
		return true;

	service->driver->simbook_status_query(service, req_data->sim_id, simbook_status_query_finish, req_data);
	return true;
}

/* ------------------------------------------------------------------------
 * simbookCapacityQuery, simbookEntryMaxLengthQuery
 * ------------------------------------------------------------------------ */

static void put_known(jvalue_ref obj, const char *key, int value)
{
	if (value >= 0)
		jobject_put(obj, jstring_create(key), jnumber_create_i32(value));
}

static int simbook_capacity_query_finish(const struct telephony_error *error,
										 const struct telephony_simbook_capacity *capacity, void *data)
{
	struct luna_service_req_data *req_data = data;
	jvalue_ref reply_obj = reply_new(req_data, error);

	if (!error) {
		jvalue_ref extended_obj = jobject_create();
		put_known(extended_obj, "used", capacity->used);
		put_known(extended_obj, "capacity", capacity->capacity);
		put_known(extended_obj, "nameLength", capacity->name_length);
		put_known(extended_obj, "numberLength", capacity->number_length);
		jobject_put(reply_obj, J_CSTR_TO_JVAL("extended"), extended_obj);
	}

	reply_send(req_data, reply_obj);
	return 0;
}

static int simbook_max_length_query_finish(const struct telephony_error *error,
										   const struct telephony_simbook_capacity *capacity, void *data)
{
	struct luna_service_req_data *req_data = data;
	jvalue_ref reply_obj = reply_new(req_data, error);

	if (!error) {
		jvalue_ref extended_obj = jobject_create();
		put_known(extended_obj, "name", capacity->name_length);
		put_known(extended_obj, "number", capacity->number_length);
		jobject_put(reply_obj, J_CSTR_TO_JVAL("extended"), extended_obj);
	}

	reply_send(req_data, reply_obj);
	return 0;
}

static bool capacity_request(struct telephony_service *service, LSHandle *handle, LSMessage *message,
							 const char *method, telephony_simbook_capacity_query_cb finish)
{
	struct luna_service_req_data *req_data;
	jvalue_ref params = NULL;

	if (!check_driver(handle, message, service->driver && service->driver->simbook_capacity_query,
					  method))
		return true;

	req_data = begin_simbook_request(service, handle, message, method, false, &params);
	if (!jis_null(params))
		j_release(&params);
	if (!req_data)
		return true;

	service->driver->simbook_capacity_query(service, req_data->sim_id, finish, req_data);
	return true;
}

/**
 * @brief How many entries the SIM phonebook has and can have
 *
 * JSON format:
 *  request:
 *    { "type": "adn" (optional), "simId": <integer, optional> }
 *  response:
 *    {
 *       "returnValue": true, "errorCode": 0, "errorText": "success",
 *       "extended": { "used": <integer>, "capacity": <integer>,
 *                     "nameLength": <integer>, "numberLength": <integer> }
 *    }
 *  A value the SIM did not give is left out.
 **/
bool _service_simbook_capacity_query_cb(LSHandle *handle, LSMessage *message, void *user_data)
{
	return capacity_request(user_data, handle, message, "simbookCapacityQuery", simbook_capacity_query_finish);
}

/**
 * @brief The longest name and number an entry takes
 *
 * JSON format:
 *  request:
 *    { "type": "adn" (optional), "simId": <integer, optional> }
 *  response:
 *    {
 *       "returnValue": true, "errorCode": 0, "errorText": "success",
 *       "extended": { "name": <integer>, "number": <integer> }
 *    }
 *  "name" counts characters of the GSM alphabet; others take about two.
 **/
bool _service_simbook_entry_max_length_query_cb(LSHandle *handle, LSMessage *message, void *user_data)
{
	return capacity_request(user_data, handle, message, "simbookEntryMaxLengthQuery",
							simbook_max_length_query_finish);
}

/* ------------------------------------------------------------------------
 * simbookRead
 * ------------------------------------------------------------------------ */

struct simbook_read_data {
	struct luna_service_req_data *req_data;
	unsigned int first;
	unsigned int last;	/* 0 for no end */
};

static void put_string(jvalue_ref obj, const char *key, const char *value)
{
	if (value)
		jobject_put(obj, jstring_create(key), jstring_create(value));
}

static int simbook_read_finish(const struct telephony_error *error, const struct telephony_simbook_entry *entries,
							   unsigned int count, void *data)
{
	struct simbook_read_data *rd = data;
	jvalue_ref reply_obj = reply_new(rd->req_data, error);

	if (!error) {
		jvalue_ref entries_obj = jarray_create(NULL);
		unsigned int i;

		for (i = 0; i < count; i++) {
			const struct telephony_simbook_entry *entry = &entries[i];
			jvalue_ref entry_obj;

			if (entry->index < rd->first || (rd->last && entry->index > rd->last))
				continue;

			entry_obj = jobject_create();
			jobject_put(entry_obj, J_CSTR_TO_JVAL("index"), jnumber_create_i64(entry->index));
			put_string(entry_obj, "name", entry->name ? entry->name : "");
			put_string(entry_obj, "number", entry->number ? entry->number : "");
			put_string(entry_obj, "additionalNumber", entry->additional_number);
			put_string(entry_obj, "secondName", entry->second_name);
			put_string(entry_obj, "email", entry->email);
			jarray_append(entries_obj, entry_obj);
		}

		jobject_put(reply_obj, J_CSTR_TO_JVAL("entries"), entries_obj);
	}

	reply_send(rd->req_data, reply_obj);
	g_free(rd);
	return 0;
}

/**
 * @brief The entries of the SIM phonebook
 *
 * JSON format:
 *  request:
 *    { "type": "adn" (optional), "index": <first index, optional>,
 *      "indexEnd": <last index, optional, 0 for all>, "simId": <integer, optional> }
 *  response:
 *    {
 *       "returnValue": true, "errorCode": 0, "errorText": "success",
 *       "entries": [ { "index": <integer>, "name": <string>, "number": <string>,
 *                      "additionalNumber", "secondName", "email": <string, if the SIM has one> } ]
 *    }
 *  The first read after the SIM came up reads the SIM, which takes a while.
 **/
bool _service_simbook_read_cb(LSHandle *handle, LSMessage *message, void *user_data)
{
	struct telephony_service *service = user_data;
	struct luna_service_req_data *req_data;
	struct simbook_read_data *rd;
	jvalue_ref params = NULL;
	unsigned int first, last;

	if (!check_driver(handle, message, service->driver && service->driver->simbook_read,
					  "simbookRead"))
		return true;

	req_data = begin_simbook_request(service, handle, message, "simbookRead", false, &params);
	if (!req_data)
		goto cleanup;

	if (!get_index(params, "index", &first) || !get_index(params, "indexEnd", &last) ||
			(last && last < first)) {
		luna_service_message_reply_error_invalid_params(handle, message);
		luna_service_req_data_free(req_data);
		goto cleanup;
	}

	rd = g_new0(struct simbook_read_data, 1);
	rd->req_data = req_data;
	rd->first = first;
	rd->last = last;
	service->driver->simbook_read(service, req_data->sim_id, simbook_read_finish, rd);

cleanup:
	if (!jis_null(params))
		j_release(&params);
	return true;
}

/* ------------------------------------------------------------------------
 * simbookWrite, simbookDelete
 * ------------------------------------------------------------------------ */

static int simbook_write_finish(const struct telephony_error *error, unsigned int index, void *data)
{
	struct luna_service_req_data *req_data = data;
	jvalue_ref reply_obj = reply_new(req_data, error);

	if (!error) {
		jvalue_ref extended_obj = jobject_create();
		jobject_put(extended_obj, J_CSTR_TO_JVAL("newIndex"), jnumber_create_i64(index));
		jobject_put(reply_obj, J_CSTR_TO_JVAL("extended"), extended_obj);
	}

	reply_send(req_data, reply_obj);
	return 0;
}

/**
 * @brief Write an entry of the SIM phonebook
 *
 * JSON format:
 *  request:
 *    { "type": "adn" (optional), "index": <integer: 0 or none for a new entry>,
 *      "name": <string>, "number": <string>, "simId": <integer, optional> }
 *  response:
 *    {
 *       "returnValue": true, "errorCode": 0, "errorText": "success",
 *       "extended": { "newIndex": <the entry's index> }
 *    }
 *  A name or a number is needed. A number is digits, '*', '#', ',' and '?',
 *  after a '+' for an international one, and up to "number" of
 *  simbookEntryMaxLengthQuery of them; the name up to "name" characters.
 *  Writing an entry sets its name and number; what else the SIM has for
 *  it, such as an e-mail address, stays.
 **/
bool _service_simbook_write_cb(LSHandle *handle, LSMessage *message, void *user_data)
{
	struct telephony_service *service = user_data;
	struct luna_service_req_data *req_data;
	jvalue_ref params = NULL;
	gchar *name = NULL, *number = NULL;
	unsigned int index;

	if (!check_driver(handle, message, service->driver && service->driver->simbook_write,
					  "simbookWrite"))
		return true;

	req_data = begin_simbook_request(service, handle, message, "simbookWrite", false, &params);
	if (!req_data)
		goto cleanup;

	if (!get_index(params, "index", &index) || !get_string(params, "name", &name) ||
			!get_string(params, "number", &number) ||
			((!name || !name[0]) && (!number || !number[0]))) {
		luna_service_message_reply_error_invalid_params(handle, message);
		luna_service_req_data_free(req_data);
		goto cleanup;
	}

	service->driver->simbook_write(service, req_data->sim_id, index, name ? name : "", number ? number : "",
								   simbook_write_finish, req_data);

cleanup:
	g_free(name);
	g_free(number);
	if (!jis_null(params))
		j_release(&params);
	return true;
}

/**
 * @brief Delete an entry of the SIM phonebook
 *
 * JSON format:
 *  request:
 *    { "type": "adn" (optional), "index": <integer>, "simId": <integer, optional> }
 *  response:
 *    { "returnValue": true, "errorCode": 0, "errorText": "success" }
 *  What else the SIM has for the entry, such as an e-mail address, goes too.
 **/
bool _service_simbook_delete_cb(LSHandle *handle, LSMessage *message, void *user_data)
{
	struct telephony_service *service = user_data;
	struct luna_service_req_data *req_data;
	jvalue_ref params = NULL;
	unsigned int index;

	if (!check_driver(handle, message, service->driver && service->driver->simbook_delete,
					  "simbookDelete"))
		return true;

	req_data = begin_simbook_request(service, handle, message, "simbookDelete", false, &params);
	if (!req_data)
		goto cleanup;

	if (!get_index(params, "index", &index) || index == 0) {
		luna_service_message_reply_error_invalid_params(handle, message);
		luna_service_req_data_free(req_data);
		goto cleanup;
	}

	service->driver->simbook_delete(service, req_data->sim_id, index, simbook_result_finish, req_data);

cleanup:
	if (!jis_null(params))
		j_release(&params);
	return true;
}

// vim:ts=4:sw=4:noexpandtab
