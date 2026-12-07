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

#ifndef USERSPACE_IMS_H_
#define USERSPACE_IMS_H_

#include <glib.h>

#include "ofonobase.h"
#include "telephonydriver.h"

/*
 * A userspace IMS client, luneos-imsd, on the system bus as org.webosports.Ims
 * (/org/webosports/Ims, interface org.webosports.Ims.Registration). It carries
 * IMS for a modem that does none itself: on these phones the modem registers
 * IMS only over cellular (or not at all) while luneos-imsd registers over the
 * ePDG (Wi-Fi) tunnel luneos-vowifi brings up, so ofono never sees Wi-Fi and
 * telephonyd would never report VoWiFi. This watches imsd's registration and
 * folds it into the network status, so the same status bar that shows VoWiFi
 * for a modem that does it natively shows it here too.
 *
 * Its State is "idle", "registering", "registered" or "failed"; its Bearer is
 * "iwlan" over the ePDG and "cellular" over the LTE IMS PDN.
 */

struct userspace_ims_info;

struct userspace_ims_info *userspace_ims_create(void);
void userspace_ims_free(struct userspace_ims_info *info);

/* Called (name "Bearer") after imsd's registration or bearer changed, and
 * when imsd itself comes or goes, so the caller can re-emit the status. */
void userspace_ims_register_changed_handler(struct userspace_ims_info *info,
											 ofono_property_changed_cb cb, void *data);

/*
 * Fold imsd into a network status: while it is registered over the ePDG
 * (Wi-Fi), raise ims_registered, volte and vowifi and set the bearer to
 * "wifi". Only ever raises fields - a modem IMS registered over cellular at
 * the same time keeps whatever ofono put there.
 */
void userspace_ims_fill_network_status(struct userspace_ims_info *info,
									   struct telephony_network_status *status);

#endif

// vim:ts=4:sw=4:noexpandtab
