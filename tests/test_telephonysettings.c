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

/* telephonysettings.c against a fake luna-prefs: a setting that was never
 * stored is the normal case and must not be reported, real luna-prefs errors
 * must be, and a store only counts once its commit went through. */

#include <string.h>
#include <glib.h>
#include <lunaprefs.h>

#include "telephonysettings.h"

static struct {
	LPErr get_handle_err;
	LPErr copy_err;
	const char *copy_value;
	LPErr set_err;
	LPErr free_err;
	int handles_open;
	int last_free_commit;   /* -1 none, 0 rollback, 1 commit */
	char *last_key;
	char *last_set;
} fake;

static int handle_token;

LPErr LPAppGetHandle(const char *appId, LPAppHandle *handle)
{
	g_assert_cmpstr(appId, ==, "com.palm.telephony");
	if (fake.get_handle_err) {
		*handle = NULL;
		return fake.get_handle_err;
	}
	*handle = &handle_token;
	fake.handles_open++;
	return LP_ERR_NONE;
}

LPErr LPAppFreeHandle(LPAppHandle handle, bool commit)
{
	g_assert_true(handle == &handle_token);
	fake.handles_open--;
	fake.last_free_commit = commit;
	return fake.free_err;
}

LPErr LPAppCopyValue(LPAppHandle handle, const char *key, char **jstr)
{
	g_assert_true(handle == &handle_token);
	g_free(fake.last_key);
	fake.last_key = g_strdup(key);
	if (fake.copy_err)
		return fake.copy_err;
	*jstr = g_strdup(fake.copy_value);
	return LP_ERR_NONE;
}

LPErr LPAppSetValue(LPAppHandle handle, const char *key, const char *const jstr)
{
	g_assert_true(handle == &handle_token);
	g_free(fake.last_key);
	fake.last_key = g_strdup(key);
	g_free(fake.last_set);
	fake.last_set = g_strdup(jstr);
	return fake.set_err;
}

/* Every message at or above G_LOG_LEVEL_MESSAGE that was not expected with
 * g_test_expect_message lands here. */
static int unexpected_logs;

static void count_logs(const gchar *domain, GLogLevelFlags level, const gchar *message, gpointer data)
{
	if (level & (G_LOG_LEVEL_ERROR | G_LOG_LEVEL_CRITICAL | G_LOG_LEVEL_WARNING | G_LOG_LEVEL_MESSAGE)) {
		g_printerr("unexpected log: %s\n", message);
		unexpected_logs++;
	}
}

static void reset(void)
{
	g_free(fake.last_key);
	g_free(fake.last_set);
	memset(&fake, 0, sizeof(fake));
	fake.last_free_commit = -1;
	unexpected_logs = 0;
}

static void test_load_stored(void)
{
	reset();
	fake.copy_value = "{\"state\":true}";

	char *value = telephony_settings_load(TELEPHONY_SETTINGS_TYPE_POWER_STATE);

	g_assert_cmpstr(value, ==, "{\"state\":true}");
	g_assert_cmpstr(fake.last_key, ==, "telephonyPowerState");
	g_assert_cmpint(fake.handles_open, ==, 0);
	g_assert_cmpint(fake.last_free_commit, ==, 0);
	g_assert_cmpint(unexpected_logs, ==, 0);
	g_free(value);
}

static void test_load_never_stored_is_quiet(void)
{
	static const enum telephony_settings_type all[] = {
		TELEPHONY_SETTINGS_TYPE_POWER_STATE, TELEPHONY_SETTINGS_TYPE_SIM_POWER_STATE,
		TELEPHONY_SETTINGS_TYPE_DEFAULT_SIM, TELEPHONY_SETTINGS_TYPE_SIM_NAMES,
		TELEPHONY_SETTINGS_TYPE_AIRPLANE_MODE,
	};

	reset();
	fake.copy_err = LP_ERR_NO_SUCH_KEY;

	for (guint i = 0; i < G_N_ELEMENTS(all); i++) {
		char *value = telephony_settings_load(all[i]);
		g_assert_null(value);
	}

	g_assert_cmpint(fake.handles_open, ==, 0);
	g_assert_cmpint(unexpected_logs, ==, 0);
}

static void test_load_db_error_is_reported(void)
{
	reset();
	fake.copy_err = LP_ERR_DBERROR;

	g_test_expect_message(NULL, G_LOG_LEVEL_WARNING,
		"Failed to read telephonyAirplaneMode from the telephony settings: luna-prefs error 12");
	char *value = telephony_settings_load(TELEPHONY_SETTINGS_TYPE_AIRPLANE_MODE);
	g_test_assert_expected_messages();

	g_assert_null(value);
	g_assert_cmpint(fake.handles_open, ==, 0);
}

static void test_load_no_handle_is_reported(void)
{
	reset();
	fake.get_handle_err = LP_ERR_MEM;

	g_test_expect_message(NULL, G_LOG_LEVEL_WARNING,
		"Failed to open the telephony settings: luna-prefs error 3");
	char *value = telephony_settings_load(TELEPHONY_SETTINGS_TYPE_DEFAULT_SIM);
	g_test_assert_expected_messages();

	g_assert_null(value);
	g_assert_cmpint(fake.handles_open, ==, 0);
}

static void test_store_commits(void)
{
	reset();

	g_assert_true(telephony_settings_store(TELEPHONY_SETTINGS_TYPE_SIM_NAMES, "{\"a\":\"b\"}"));

	g_assert_cmpstr(fake.last_key, ==, "telephonySimNames");
	g_assert_cmpstr(fake.last_set, ==, "{\"a\":\"b\"}");
	g_assert_cmpint(fake.last_free_commit, ==, 1);
	g_assert_cmpint(fake.handles_open, ==, 0);
	g_assert_cmpint(unexpected_logs, ==, 0);
}

static void test_store_failed_set_rolls_back(void)
{
	reset();
	fake.set_err = LP_ERR_VALUENOTJSON;

	g_test_expect_message(NULL, G_LOG_LEVEL_WARNING,
		"Failed to store telephonyDefaultSim in the telephony settings: luna-prefs error 6");
	gboolean stored = telephony_settings_store(TELEPHONY_SETTINGS_TYPE_DEFAULT_SIM, "x");
	g_test_assert_expected_messages();

	g_assert_false(stored);
	g_assert_cmpint(fake.last_free_commit, ==, 0);
	g_assert_cmpint(fake.handles_open, ==, 0);
}

static void test_store_failed_commit_is_not_stored(void)
{
	reset();
	fake.free_err = LP_ERR_BUSY;

	g_test_expect_message(NULL, G_LOG_LEVEL_WARNING,
		"Failed to commit telephonyAirplaneMode to the telephony settings: luna-prefs error 5");
	gboolean stored = telephony_settings_store(TELEPHONY_SETTINGS_TYPE_AIRPLANE_MODE, "{\"enabled\":true}");
	g_test_assert_expected_messages();

	g_assert_false(stored);
	g_assert_cmpint(fake.last_free_commit, ==, 1);
}

int main(int argc, char **argv)
{
	g_test_init(&argc, &argv, NULL);
	g_log_set_default_handler(count_logs, NULL);

	g_test_add_func("/telephonysettings/load-stored", test_load_stored);
	g_test_add_func("/telephonysettings/load-never-stored-is-quiet", test_load_never_stored_is_quiet);
	g_test_add_func("/telephonysettings/load-db-error-is-reported", test_load_db_error_is_reported);
	g_test_add_func("/telephonysettings/load-no-handle-is-reported", test_load_no_handle_is_reported);
	g_test_add_func("/telephonysettings/store-commits", test_store_commits);
	g_test_add_func("/telephonysettings/store-failed-set-rolls-back", test_store_failed_set_rolls_back);
	g_test_add_func("/telephonysettings/store-failed-commit-is-not-stored", test_store_failed_commit_is_not_stored);

	int ret = g_test_run();
	reset();
	return ret;
}

// vim:ts=4:sw=4:noexpandtab
