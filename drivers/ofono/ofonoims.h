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

#ifndef OFONO_IMS_H_
#define OFONO_IMS_H_

#include <stdbool.h>

#include <glib.h>

#include "ofonobase.h"

/*
 * A modem's IMS registration, org.ofono.IpMultimediaSystem. Registered with
 * voice is what a status bar shows as VoLTE: voice calls can go over IMS.
 * Over what, LTE, NR or Wi-Fi, ofono says in RegistrationTechnology where
 * its driver knows ("cellular", "iwlan" or "unknown", as in Sailfish OS's
 * oFono); without it see ofonoimsbearer.h.
 */

enum ofono_ims_bearer {
	OFONO_IMS_BEARER_NONE = 0,
	OFONO_IMS_BEARER_CELLULAR,
	OFONO_IMS_BEARER_WIFI,
};

/* The MediaTek extension's Bearer: "wifi" and "cellular"; anything else is
 * none of the two */
enum ofono_ims_bearer ofono_ims_bearer_parse(const gchar *name);

/* ofono's RegistrationTechnology: "iwlan" is Wi-Fi, "cellular" is cellular;
 * "unknown" and anything else is none of the two */
enum ofono_ims_bearer ofono_ims_registration_technology_parse(const gchar *name);

/* A Wi-Fi calling preference as telephonyd reports it: "wifi", "cellular",
 * "wifi-only", or "" for one it does not know */
const char* ofono_ims_wfc_preference_parse(const gchar *name);

struct ofono_ims;

struct ofono_ims* ofono_ims_create(const gchar *path);
void ofono_ims_free(struct ofono_ims *ims);

/* Called with the property's name after a change, the first read included. */
void ofono_ims_register_prop_changed_handler(struct ofono_ims *ims, ofono_property_changed_cb cb, void *data);

bool ofono_ims_get_registered(struct ofono_ims *ims);
bool ofono_ims_get_voice_capable(struct ofono_ims *ims);
bool ofono_ims_get_sms_capable(struct ofono_ims *ims);

/* False while ofono has no RegistrationTechnology, as with a driver that
 * does not know it */
bool ofono_ims_get_bearer(struct ofono_ims *ims, enum ofono_ims_bearer *bearer);

/* ofono's WfcPreference as ofono_ims_wfc_preference_parse() makes it; NULL
 * while ofono has none */
const char* ofono_ims_get_wfc_preference(struct ofono_ims *ims);

/* Sets ofono's WfcPreference to "wifi", "cellular" or "wifi-only", for an
 * IMS client on the host (luneos-imsd) to follow. ofono refuses it where
 * the modem has a preference of its own (NotSupported); anything else is
 * refused here, as invalid arguments. */
void ofono_ims_set_wfc_preference(struct ofono_ims *ims, const char *preference,
								  ofono_base_result_cb cb, void *data);

/* Registered with IMS and able to carry voice; false without IMS. */
bool ofono_ims_voice_available(struct ofono_ims *ims);

#endif

// vim:ts=4:sw=4:noexpandtab
