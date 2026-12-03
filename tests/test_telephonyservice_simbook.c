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
 * The SIM phonebook luna methods (src/telephonyservice_simbook.c) with the
 * luna bus replaced by recording stubs, and a driver that answers as the
 * test says: what the client gets back for each request, and what goes to
 * the simbookStatusQuery subscribers. The per-SIM request helpers of
 * telephonyservice.c are stubbed for a single slot 0; real pbnjson and
 * luna_service_utils.c are used.
 */

#include <stdio.h>
#include <string.h>

#include <glib.h>
#include <pbnjson.h>
#include <luna-service2/lunaservice.h>

#include "telephonyservice.h"
#include "telephonyservice_internal.h"
#include "luna_service_utils.h"
#include "utils.h"

bool _service_simbook_status_query_cb(LSHandle *handle, LSMessage *message, void *user_data);
bool _service_simbook_capacity_query_cb(LSHandle *handle, LSMessage *message, void *user_data);
bool _service_simbook_entry_max_length_query_cb(LSHandle *handle, LSMessage *message, void *user_data);
bool _service_simbook_read_cb(LSHandle *handle, LSMessage *message, void *user_data);
bool _service_simbook_write_cb(LSHandle *handle, LSMessage *message, void *user_data);
bool _service_simbook_delete_cb(LSHandle *handle, LSMessage *message, void *user_data);

/* ------------------------------------------------------------------------
 * luna-service2 stubs
 * ------------------------------------------------------------------------ */

struct LSHandle {
	const char *name;
};

struct LSMessage {
	gchar *payload;
	bool subscription;
	int refs;
	GPtrArray *replies;		/* gchar* */
};

/* subscription posts: "key payload" */
static GPtrArray *posts;

bool LSErrorInit(LSError *error)
{
	memset(error, 0, sizeof(*error));
	return true;
}

void LSErrorFree(LSError *error)
{
}

void LSErrorPrint(LSError *lserror, FILE *out)
{
}

void LSMessageRef(LSMessage *message)
{
	message->refs++;
}

void LSMessageUnref(LSMessage *message)
{
	message->refs--;
}

const char* LSMessageGetPayload(LSMessage *message)
{
	return message->payload;
}

bool LSMessageIsSubscription(LSMessage *message)
{
	return message->subscription;
}

bool LSMessageReply(LSHandle *sh, LSMessage *lsmsg, const char *payload, LSError *lserror)
{
	g_ptr_array_add(lsmsg->replies, g_strdup(payload));
	return true;
}

bool LSSubscriptionAdd(LSHandle *sh, const char *key, LSMessage *message, LSError *lserror)
{
	g_assert_not_reached();
	return false;
}

bool LSSubscriptionProcess(LSHandle *sh, LSMessage *message, bool *subscribed, LSError *lserror)
{
	*subscribed = message->subscription;
	return true;
}

bool LSSubscriptionReply(LSHandle *sh, const char *key, const char *payload, LSError *lserror)
{
	g_ptr_array_add(posts, g_strdup_printf("%s %s", key, payload));
	return true;
}

/* used by luna_service_utils.c, not by the SIM phonebook methods */
bool LSSubscriptionPost(LSHandle *sh, const char *category, const char *method, const char *payload,
                        LSError *lserror)
{
	g_assert_not_reached();
	return false;
}

unsigned int LSSubscriptionGetHandleSubscribersCount(LSHandle *sh, const char *key)
{
	return 0;
}

bool LSCallOneReply(LSHandle *sh, const char *uri, const char *payload, LSFilterFunc callback, void *ctx,
                    LSMessageToken *ret_token, LSError *lserror)
{
	g_assert_not_reached();
	return false;
}

static LSMessage* message_new(const char *payload, bool subscription)
{
	LSMessage *m = g_new0(LSMessage, 1);

	m->payload = g_strdup(payload);
	m->subscription = subscription;
	m->replies = g_ptr_array_new_with_free_func(g_free);

	return m;
}

static void message_free(LSMessage *m)
{
	g_assert_cmpint(m->refs, ==, 0);
	g_free(m->payload);
	g_ptr_array_free(m->replies, TRUE);
	g_free(m);
}

static const char* last_reply(LSMessage *m)
{
	g_assert_cmpuint(m->replies->len, >, 0);
	return g_ptr_array_index(m->replies, m->replies->len - 1);
}


/* ------------------------------------------------------------------------
 * telephonyservice.c stubs (one slot, sim 0)
 * ------------------------------------------------------------------------ */

static struct telephony_sim_state sim0;

struct telephony_sim_state* telephony_service_sim_state(struct telephony_service *service, int sim_id)
{
	return sim_id == 0 ? &sim0 : NULL;
}

void telephony_service_add_sim_id(jvalue_ref reply_obj, int sim_id)
{
	jobject_put(reply_obj, J_CSTR_TO_JVAL("simId"), jnumber_create_i32(sim_id));
}

void telephony_service_post_sim_subscription(struct telephony_service *service, const char *method,
                                             int sim_id, enum telephony_sim_role role, jvalue_ref reply_obj)
{
	jschema_ref schema = jschema_parse(j_cstr_to_buffer("{}"), DOMOPT_NOOPT, NULL);
	gchar *key = g_strdup_printf("/%s/%d", method, sim_id);

	LSSubscriptionReply(NULL, key, jvalue_tostring(reply_obj, schema), NULL);
	jschema_release(&schema);
	g_free(key);
}

/* As telephonyservice.c does it: the payload parsed, for slot 0 */
struct luna_service_req_data* telephony_service_begin_request(struct telephony_service *service,
                                                              LSHandle *handle, LSMessage *message,
                                                              const char *method,
                                                              enum telephony_sim_role role,
                                                              bool require_initialized,
                                                              bool subscribable,
                                                              jvalue_ref *parsed_obj)
{
	struct luna_service_req_data *req = luna_service_req_data_new(handle, message);

	req->sim_id = 0;
	req->user_data = service;
	req->subscribed = subscribable && message->subscription;
	if (parsed_obj)
		*parsed_obj = luna_service_message_parse_and_validate(message->payload);

	return req;
}

/* ------------------------------------------------------------------------
 * Driver stub: answers at once, as the test set it up
 * ------------------------------------------------------------------------ */

static struct {
	/* the error the next operation fails with, 0 for none */
	int error;
	bool ready;
	struct telephony_simbook_capacity capacity;
	/* the last write or delete: "op index name number" */
	gchar *last;
	int ops;
} drv;

static const struct telephony_simbook_entry entries[] = {
	{ 1, "Alice", "+31612345678", NULL, NULL, NULL },
	{ 4, "Carol", "", "0201", "Caz", "carol@example.org" },
	{ 7, "", "112", NULL, NULL, NULL },
};

static void record(const char *op, unsigned int index, const char *name, const char *number)
{
	drv.ops++;
	g_free(drv.last);
	drv.last = g_strdup_printf("%s %u %s %s", op, index, name ? name : "(null)", number ? number : "(null)");
}

static void driver_status_query(struct telephony_service *service, int sim_id,
								telephony_simbook_status_query_cb cb, void *data)
{
	struct telephony_error error = { .code = drv.error };

	drv.ops++;
	cb(drv.error ? &error : NULL, drv.ready, data);
}

static void driver_capacity_query(struct telephony_service *service, int sim_id,
								  telephony_simbook_capacity_query_cb cb, void *data)
{
	struct telephony_error error = { .code = drv.error };

	drv.ops++;
	cb(drv.error ? &error : NULL, drv.error ? NULL : &drv.capacity, data);
}

static void driver_read(struct telephony_service *service, int sim_id, telephony_simbook_read_cb cb, void *data)
{
	struct telephony_error error = { .code = drv.error };

	drv.ops++;
	if (drv.error)
		cb(&error, NULL, 0, data);
	else
		cb(NULL, entries, G_N_ELEMENTS(entries), data);
}

static void driver_write(struct telephony_service *service, int sim_id, unsigned int index, const char *name,
						 const char *number, telephony_simbook_write_cb cb, void *data)
{
	struct telephony_error error = { .code = drv.error };

	record("write", index, name, number);
	cb(drv.error ? &error : NULL, drv.error ? 0 : (index ? index : 5), data);
}

static void driver_delete(struct telephony_service *service, int sim_id, unsigned int index,
						  telephony_result_cb cb, void *data)
{
	struct telephony_error error = { .code = drv.error };

	record("delete", index, NULL, NULL);
	cb(drv.error ? &error : NULL, data);
}

static struct telephony_driver driver = {
	.simbook_status_query = driver_status_query,
	.simbook_capacity_query = driver_capacity_query,
	.simbook_read = driver_read,
	.simbook_write = driver_write,
	.simbook_delete = driver_delete,
};

/* ------------------------------------------------------------------------
 * Fixture
 * ------------------------------------------------------------------------ */

static struct LSHandle palm = { "com.palm.telephony" };
static struct telephony_service service;

static void setup(void)
{
	memset(&sim0, 0, sizeof(sim0));
	memset(&service, 0, sizeof(service));
	service.driver = &driver;
	service.palmHandle = &palm;

	g_free(drv.last);
	memset(&drv, 0, sizeof(drv));
	drv.ready = true;
	drv.capacity.used = 3;
	drv.capacity.capacity = 250;
	drv.capacity.name_length = 14;
	drv.capacity.number_length = 20;

	if (posts)
		g_ptr_array_free(posts, TRUE);
	posts = g_ptr_array_new_with_free_func(g_free);
}

typedef bool (*method_fn)(LSHandle *handle, LSMessage *message, void *user_data);

/* Calls method with payload: -> its one reply, parsed; the caller releases it */
static jvalue_ref call(method_fn method, const char *payload, bool subscribe)
{
	LSMessage *m = message_new(payload, subscribe);
	jvalue_ref reply;

	g_assert_true(method(&palm, m, &service));
	g_assert_cmpuint(m->replies->len, ==, 1);
	reply = luna_service_message_parse_and_validate(last_reply(m));
	g_assert_true(jis_object(reply));
	message_free(m);
	return reply;
}

/* The value at a "a.b" path of obj, or NULL */
static jvalue_ref at(jvalue_ref obj, const char *path)
{
	gchar **keys = g_strsplit(path, ".", -1);
	jvalue_ref value = obj;
	int i;

	for (i = 0; keys[i] && value; i++) {
		jvalue_ref next = NULL;

		if (!jis_object(value) || !jobject_get_exists(value, j_cstr_to_buffer(keys[i]), &next))
			next = NULL;
		value = next;
	}

	g_strfreev(keys);
	return value;
}

static int64_t int_at(jvalue_ref obj, const char *path)
{
	jvalue_ref value = at(obj, path);
	int64_t n = 0;

	/* g_assert, which does not return, for the analyzers */
	g_assert(value != NULL);
	g_assert_true(jis_number(value));
	g_assert_cmpint(jnumber_get_i64(value, &n), ==, CONV_OK);
	return n;
}

static bool bool_at(jvalue_ref obj, const char *path)
{
	jvalue_ref value = at(obj, path);
	bool b = false;

	/* g_assert, which does not return, for the analyzers */
	g_assert(value != NULL);
	g_assert_true(jis_boolean(value));
	jboolean_get(value, &b);
	return b;
}

/* The string at path, which the caller frees; NULL when there is none */
static gchar* string_at(jvalue_ref obj, const char *path)
{
	jvalue_ref value = at(obj, path);
	raw_buffer buf;

	if (!value)
		return NULL;

	g_assert_true(jis_string(value));
	buf = jstring_get_fast(value);
	return g_strndup(buf.m_str, buf.m_len);
}

#define assert_string_at(obj, path, expected) do { \
	gchar *_s = string_at(obj, path); \
	g_assert_cmpstr(_s, ==, expected); \
	g_free(_s); \
} while (0)

/* A reply that answers for the method: success with errorCode 0 */
static void assert_success(jvalue_ref reply)
{
	g_assert_true(bool_at(reply, "returnValue"));
	g_assert_cmpint(int_at(reply, "errorCode"), ==, 0);
	assert_string_at(reply, "errorText", "success");
	g_assert_cmpint(int_at(reply, "simId"), ==, 0);
}

/* A failed request: code is the TELEPHONY_ERROR_*, which the reply gives plus
 * one, as 0 is success for legacy clients */
static void assert_error(jvalue_ref reply, int code, const char *text)
{
	g_assert_false(bool_at(reply, "returnValue"));
	g_assert_cmpint(int_at(reply, "errorCode"), !=, 0);
	g_assert_cmpint(int_at(reply, "errorCode"), ==, code + 1);
	assert_string_at(reply, "errorText", text);
}

/* A request turned away before the driver saw it, with luna's errorText */
static void assert_refused(jvalue_ref reply, const char *text)
{
	g_assert_false(bool_at(reply, "returnValue"));
	g_assert_null(at(reply, "errorCode"));
	assert_string_at(reply, "errorText", text);
}

/* ------------------------------------------------------------------------
 * Tests
 * ------------------------------------------------------------------------ */

static void test_status(void)
{
	jvalue_ref reply;
	int64_t rev, now = g_get_real_time() / G_USEC_PER_SEC;

	setup();
	reply = call(_service_simbook_status_query_cb, "{}", false);
	assert_success(reply);
	/* a _rev from the clock, so that one from before a restart is not seen again */
	rev = int_at(reply, "_rev");
	g_assert_cmpint(rev, >=, now);
	g_assert_cmpint(rev, <=, now + 5);
	g_assert_true(bool_at(reply, "extended.ready"));
	g_assert_cmpint(int_at(reply, "extended.adnReady"), ==, 0);
	g_assert_cmpint(int_at(reply, "extended.sdnReady"), ==, -1);
	g_assert_null(at(reply, "subscribed"));
	j_release(&reply);

	drv.ready = false;
	reply = call(_service_simbook_status_query_cb, "{\"subscribe\":true}", true);
	assert_success(reply);
	/* the same until the phonebook comes or goes */
	g_assert_cmpint(int_at(reply, "_rev"), ==, rev);
	g_assert_false(bool_at(reply, "extended.ready"));
	g_assert_cmpint(int_at(reply, "extended.adnReady"), ==, -1);
	g_assert_true(bool_at(reply, "subscribed"));
	j_release(&reply);

	/* the subscribers hear when it comes and goes */
	telephony_service_simbook_status_notify(&service, 0, true);
	g_assert_cmpuint(posts->len, ==, 1);
	g_assert_true(g_str_has_prefix(g_ptr_array_index(posts, 0), "/simbookStatusQuery/0 {"));
	reply = luna_service_message_parse_and_validate(strchr(g_ptr_array_index(posts, 0), ' ') + 1);
	assert_success(reply);
	g_assert_true(bool_at(reply, "extended.ready"));
	g_assert_null(at(reply, "subscribed"));
	g_assert_cmpint(int_at(reply, "_rev"), ==, rev + 1);
	j_release(&reply);

	telephony_service_simbook_status_notify(&service, 0, false);
	g_assert_cmpuint(posts->len, ==, 2);
	reply = luna_service_message_parse_and_validate(strchr(g_ptr_array_index(posts, 1), ' ') + 1);
	g_assert_false(bool_at(reply, "extended.ready"));
	g_assert_cmpint(int_at(reply, "_rev"), ==, rev + 2);
	j_release(&reply);
	reply = call(_service_simbook_status_query_cb, "{}", false);
	g_assert_cmpint(int_at(reply, "_rev"), ==, rev + 2);
	j_release(&reply);

	/* a slot the service has no state for: nobody to tell */
	telephony_service_simbook_status_notify(&service, 1, true);
	g_assert_cmpuint(posts->len, ==, 2);
}

static void test_capacity(void)
{
	jvalue_ref reply;

	setup();
	reply = call(_service_simbook_capacity_query_cb, "{\"type\":\"adn\"}", false);
	assert_success(reply);
	g_assert_cmpint(int_at(reply, "extended.used"), ==, 3);
	g_assert_cmpint(int_at(reply, "extended.capacity"), ==, 250);
	g_assert_cmpint(int_at(reply, "extended.nameLength"), ==, 14);
	g_assert_cmpint(int_at(reply, "extended.numberLength"), ==, 20);
	j_release(&reply);

	reply = call(_service_simbook_entry_max_length_query_cb, "", false);
	assert_success(reply);
	g_assert_cmpint(int_at(reply, "extended.name"), ==, 14);
	g_assert_cmpint(int_at(reply, "extended.number"), ==, 20);
	j_release(&reply);

	/* what the SIM did not say is left out, not given as -1 */
	drv.capacity.capacity = -1;
	drv.capacity.name_length = -1;
	reply = call(_service_simbook_capacity_query_cb, "{}", false);
	g_assert_cmpint(int_at(reply, "extended.used"), ==, 3);
	g_assert_null(at(reply, "extended.capacity"));
	g_assert_null(at(reply, "extended.nameLength"));
	j_release(&reply);
	reply = call(_service_simbook_entry_max_length_query_cb, "{}", false);
	g_assert_null(at(reply, "extended.name"));
	g_assert_cmpint(int_at(reply, "extended.number"), ==, 20);
	j_release(&reply);

	drv.error = TELEPHONY_ERROR_NOT_AVAILABLE;
	reply = call(_service_simbook_capacity_query_cb, "{}", false);
	assert_error(reply, TELEPHONY_ERROR_NOT_AVAILABLE, "The SIM phonebook is not available");
	g_assert_null(at(reply, "extended"));
	j_release(&reply);
}

/* The entries of a simbookRead reply: "index name number [a s e]|..." */
static gchar* entries_text(jvalue_ref reply)
{
	jvalue_ref array = at(reply, "entries");
	GString *out = g_string_new(NULL);
	ssize_t i;

	g_assert(array != NULL);
	g_assert_true(jis_array(array));

	for (i = 0; i < jarray_size(array); i++) {
		jvalue_ref entry = jarray_get(array, i);
		gchar *name = string_at(entry, "name");
		gchar *number = string_at(entry, "number");
		gchar *a = string_at(entry, "additionalNumber");
		gchar *s = string_at(entry, "secondName");
		gchar *e = string_at(entry, "email");

		g_string_append_printf(out, "%s%lld '%s' '%s'", i ? "|" : "", (long long) int_at(entry, "index"),
							   name, number);
		if (a || s || e)
			g_string_append_printf(out, " %s %s %s", a, s, e);

		g_free(name);
		g_free(number);
		g_free(a);
		g_free(s);
		g_free(e);
	}

	return g_string_free(out, FALSE);
}

static void test_read(void)
{
	jvalue_ref reply;
	gchar *text;

	setup();
	reply = call(_service_simbook_read_cb, "{\"type\":\"adn\",\"index\":0,\"indexEnd\":250}", false);
	assert_success(reply);
	text = entries_text(reply);
	g_assert_cmpstr(text, ==, "1 'Alice' '+31612345678'|4 'Carol' '' 0201 Caz carol@example.org|7 '' '112'");
	g_free(text);
	j_release(&reply);

	/* a range of indexes; indexEnd 0 or none is to the end */
	reply = call(_service_simbook_read_cb, "{\"index\":2,\"indexEnd\":4}", false);
	text = entries_text(reply);
	g_assert_cmpstr(text, ==, "4 'Carol' '' 0201 Caz carol@example.org");
	g_free(text);
	j_release(&reply);
	reply = call(_service_simbook_read_cb, "{\"index\":5}", false);
	text = entries_text(reply);
	g_assert_cmpstr(text, ==, "7 '' '112'");
	g_free(text);
	j_release(&reply);
	reply = call(_service_simbook_read_cb, "{\"index\":8,\"indexEnd\":0}", false);
	text = entries_text(reply);
	g_assert_cmpstr(text, ==, "");
	g_free(text);
	j_release(&reply);
	g_assert_cmpint(drv.ops, ==, 4);

	/* not a range */
	reply = call(_service_simbook_read_cb, "{\"index\":5,\"indexEnd\":2}", false);
	assert_refused(reply, "Invalid parameters.");
	j_release(&reply);
	reply = call(_service_simbook_read_cb, "{\"index\":-1}", false);
	assert_refused(reply, "Invalid parameters.");
	j_release(&reply);
	reply = call(_service_simbook_read_cb, "{\"index\":\"1\"}", false);
	assert_refused(reply, "Invalid parameters.");
	j_release(&reply);
	reply = call(_service_simbook_read_cb, "{\"indexEnd\":4294967296}", false);
	assert_refused(reply, "Invalid parameters.");
	j_release(&reply);
	g_assert_cmpint(drv.ops, ==, 4);

	drv.error = TELEPHONY_ERROR_ALREADY_INPROGRESS;
	reply = call(_service_simbook_read_cb, "{}", false);
	assert_error(reply, TELEPHONY_ERROR_ALREADY_INPROGRESS, "The SIM phonebook is busy");
	g_assert_null(at(reply, "entries"));
	j_release(&reply);
}

static void test_write(void)
{
	jvalue_ref reply;

	setup();
	/* no index, or 0: a new entry, in the record the SIM has free */
	reply = call(_service_simbook_write_cb, "{\"type\":\"adn\",\"name\":\"Bob\",\"number\":\"+3120\"}", false);
	assert_success(reply);
	g_assert_cmpint(int_at(reply, "extended.newIndex"), ==, 5);
	g_assert_cmpstr(drv.last, ==, "write 0 Bob +3120");
	j_release(&reply);

	reply = call(_service_simbook_write_cb, "{\"index\":0,\"name\":\"Bob\"}", false);
	assert_success(reply);
	g_assert_cmpstr(drv.last, ==, "write 0 Bob ");
	j_release(&reply);

	/* another index: that entry */
	reply = call(_service_simbook_write_cb, "{\"index\":4,\"name\":\"\",\"number\":\"0201\"}", false);
	assert_success(reply);
	g_assert_cmpint(int_at(reply, "extended.newIndex"), ==, 4);
	g_assert_cmpstr(drv.last, ==, "write 4  0201");
	j_release(&reply);
	g_assert_cmpint(drv.ops, ==, 3);

	/* a name or a number it needs, of the right type */
	reply = call(_service_simbook_write_cb, "{\"index\":4,\"name\":\"\",\"number\":\"\"}", false);
	assert_refused(reply, "Invalid parameters.");
	j_release(&reply);
	reply = call(_service_simbook_write_cb, "{}", false);
	assert_refused(reply, "Invalid parameters.");
	j_release(&reply);
	reply = call(_service_simbook_write_cb, "{\"name\":5}", false);
	assert_refused(reply, "Invalid parameters.");
	j_release(&reply);
	reply = call(_service_simbook_write_cb, "{\"name\":\"Bob\",\"index\":1.5}", false);
	assert_refused(reply, "Invalid parameters.");
	j_release(&reply);
	g_assert_cmpint(drv.ops, ==, 3);

	drv.error = TELEPHONY_ERROR_NO_SPACE;
	reply = call(_service_simbook_write_cb, "{\"name\":\"Bob\",\"number\":\"1\"}", false);
	assert_error(reply, TELEPHONY_ERROR_NO_SPACE, "The SIM phonebook is full");
	g_assert_null(at(reply, "extended"));
	j_release(&reply);

	drv.error = TELEPHONY_ERROR_INVALID_ARGUMENT;
	reply = call(_service_simbook_write_cb, "{\"name\":\"A name too long for it\",\"number\":\"1\"}", false);
	assert_error(reply, TELEPHONY_ERROR_INVALID_ARGUMENT, "The name or number does not fit the SIM");
	j_release(&reply);
}

static void test_delete(void)
{
	jvalue_ref reply;

	setup();
	reply = call(_service_simbook_delete_cb, "{\"type\":\"adn\",\"index\":4}", false);
	assert_success(reply);
	g_assert_cmpstr(drv.last, ==, "delete 4 (null) (null)");
	j_release(&reply);

	reply = call(_service_simbook_delete_cb, "{}", false);
	assert_refused(reply, "Invalid parameters.");
	j_release(&reply);
	reply = call(_service_simbook_delete_cb, "{\"index\":0}", false);
	assert_refused(reply, "Invalid parameters.");
	j_release(&reply);
	g_assert_cmpint(drv.ops, ==, 1);

	drv.error = TELEPHONY_ERROR_NOT_FOUND;
	reply = call(_service_simbook_delete_cb, "{\"index\":9}", false);
	assert_error(reply, TELEPHONY_ERROR_NOT_FOUND, "No such entry");
	j_release(&reply);

	drv.error = TELEPHONY_ERROR_FAIL;
	reply = call(_service_simbook_delete_cb, "{\"index\":9}", false);
	assert_error(reply, TELEPHONY_ERROR_FAIL, "The SIM phonebook failed");
	j_release(&reply);
}

/* Only the ADN phonebook is there: other types are refused before the driver */
static void test_types(void)
{
	static const method_fn methods[] = {
		_service_simbook_capacity_query_cb, _service_simbook_entry_max_length_query_cb,
		_service_simbook_read_cb, _service_simbook_write_cb, _service_simbook_delete_cb,
	};
	jvalue_ref reply;
	unsigned int i;

	setup();
	for (i = 0; i < G_N_ELEMENTS(methods); i++) {
		reply = call(methods[i], "{\"type\":\"sdn\",\"index\":1,\"name\":\"A\"}", false);
		assert_error(reply, TELEPHONY_ERROR_NOT_IMPLEMENTED, "Not supported by the SIM");
		j_release(&reply);

		reply = call(methods[i], "{\"type\":\"adnx\",\"index\":1,\"name\":\"A\"}", false);
		assert_error(reply, TELEPHONY_ERROR_NOT_IMPLEMENTED, "Not supported by the SIM");
		j_release(&reply);

		reply = call(methods[i], "{\"type\":1,\"index\":1,\"name\":\"A\"}", false);
		assert_refused(reply, "Invalid parameters.");
		j_release(&reply);
	}
	g_assert_cmpint(drv.ops, ==, 0);
}

/* A driver without the SIM phonebook */
static void test_no_driver(void)
{
	static const method_fn methods[] = {
		_service_simbook_status_query_cb, _service_simbook_capacity_query_cb,
		_service_simbook_entry_max_length_query_cb, _service_simbook_read_cb,
		_service_simbook_write_cb, _service_simbook_delete_cb,
	};
	static struct telephony_driver none;
	jvalue_ref reply;
	unsigned int i;

	setup();
	for (i = 0; i < G_N_ELEMENTS(methods); i++) {
		service.driver = &none;
		g_test_expect_message(NULL, G_LOG_LEVEL_WARNING, "No implementation available for service *");
		reply = call(methods[i], "{\"index\":1,\"name\":\"A\"}", false);
		g_test_assert_expected_messages();
		assert_refused(reply, "Not implemented.");
		j_release(&reply);

		service.driver = NULL;
		g_test_expect_message(NULL, G_LOG_LEVEL_WARNING, "No implementation available for service *");
		reply = call(methods[i], "{\"index\":1,\"name\":\"A\"}", false);
		g_test_assert_expected_messages();
		assert_refused(reply, "Not implemented.");
		j_release(&reply);
	}
}

int main(int argc, char **argv)
{
	int ret;

	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/telephonyservice-simbook/status", test_status);
	g_test_add_func("/telephonyservice-simbook/capacity", test_capacity);
	g_test_add_func("/telephonyservice-simbook/read", test_read);
	g_test_add_func("/telephonyservice-simbook/write", test_write);
	g_test_add_func("/telephonyservice-simbook/delete", test_delete);
	g_test_add_func("/telephonyservice-simbook/types", test_types);
	g_test_add_func("/telephonyservice-simbook/no-driver", test_no_driver);

	ret = g_test_run();

	g_free(drv.last);
	if (posts)
		g_ptr_array_free(posts, TRUE);
	return ret;
}

// vim:ts=4:sw=4:noexpandtab
