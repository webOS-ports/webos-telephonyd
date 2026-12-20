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
#include <lunaprefs.h>
#include <pbnjson.h>

#include "telephonysettings.h"

#define TELEPHONY_LUNA_PREFS_ID		"com.palm.telephony"

static const char *setting_keys[] = {
	"telephonyPowerState",
	"telephonySimPowerState",
	"telephonyDefaultSim",
	"telephonySimNames",
	"telephonyAirplaneMode",
};

char* telephony_settings_load(enum telephony_settings_type type)
{
	LPErr lperr = LP_ERR_NONE;
	LPAppHandle handle;
	char *setting_value = NULL;

	lperr = LPAppGetHandle(TELEPHONY_LUNA_PREFS_ID, &handle);
	if (lperr) {
		g_warning("Failed to open the telephony settings: luna-prefs error %d", lperr);
		return NULL;
	}

	lperr = LPAppCopyValue(handle, setting_keys[type], &setting_value);
	LPAppFreeHandle(handle, false);

	/* A setting is only written once it is changed, so on most devices
	 * some were never stored; the caller falls back to its default. */
	if (lperr == LP_ERR_NO_SUCH_KEY) {
		g_debug("No stored %s, using the default", setting_keys[type]);
		return NULL;
	}

	if (lperr) {
		g_warning("Failed to read %s from the telephony settings: luna-prefs error %d",
				  setting_keys[type], lperr);
		return NULL;
	}

	return setting_value;
}

bool telephony_settings_store(enum telephony_settings_type type, const char *data)
{
	LPErr lperr = LP_ERR_NONE;
	LPErr commit_err;
	LPAppHandle handle;

	lperr = LPAppGetHandle(TELEPHONY_LUNA_PREFS_ID, &handle);
	if (lperr) {
		g_warning("Failed to open the telephony settings: luna-prefs error %d", lperr);
		return false;
	}

	lperr = LPAppSetValue(handle, setting_keys[type], data);

	/* LPAppSetValue only stages the value inside a transaction; it reaches
	 * the database with the COMMIT done when the handle is freed, so a
	 * failed commit means the setting was not stored. */
	commit_err = LPAppFreeHandle(handle, lperr == LP_ERR_NONE);

	if (lperr) {
		g_warning("Failed to store %s in the telephony settings: luna-prefs error %d",
				  setting_keys[type], lperr);
		return false;
	}

	if (commit_err) {
		g_warning("Failed to commit %s to the telephony settings: luna-prefs error %d",
				  setting_keys[type], commit_err);
		return false;
	}

	return true;
}

// vim:ts=4:sw=4:noexpandtab
