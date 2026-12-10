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

#ifndef TELEPHONY_SERVICE_H_
#define TELEPHONY_SERVICE_H_

#include "telephonydriver.h"
#include "stkcore.h"

int telephony_driver_register(struct telephony_driver *driver);
void telephony_driver_unregister(struct telephony_driver *driver);

struct telephony_service* telephony_service_create();
void telephony_service_free(struct telephony_service *service);

void telephony_service_set_data(struct telephony_service *service, void *data);
void* telephony_service_get_data(struct telephony_service *service);
void telephony_service_register_driver(struct telephony_service *service, struct telephony_driver *driver);
void telephony_service_unregister_driver(struct telephony_service *service, struct telephony_driver *driver);

/**
 * Called by the driver whenever the set of usable modems changes. The service
 * grows/shrinks its per-SIM state to match and re-resolves the default SIM for
 * every role.
 */
void telephony_service_sim_count_changed_notify(struct telephony_service *service, int sim_count);

/**
 * Called by the driver when the descriptive data of a slot (ICCID, IMSI,
 * operator, ...) became available or changed.
 */
void telephony_service_sim_info_changed_notify(struct telephony_service *service, int sim_id,
                                               struct telephony_sim_info *info);

/* Number of SIM slots the service currently knows about. */
int telephony_service_get_sim_count(struct telephony_service *service);

/* Slot currently acting as the default for the given role, or -1 if there is none. */
int telephony_service_get_default_sim(struct telephony_service *service, enum telephony_sim_role role);

/* Change the default slot for a role and persist/notify the change. */
bool telephony_service_set_default_sim(struct telephony_service *service, enum telephony_sim_role role, int sim_id);

void telephony_service_availability_changed_notify(struct telephony_service *service, int sim_id, bool available);
void telephony_service_power_status_notify(struct telephony_service *service, int sim_id, bool power);
void telephony_service_pin1_status_changed_notify(struct telephony_service *service, int sim_id, struct telephony_pin_status *pin_status);
void telephony_service_sim_status_notify(struct telephony_service *service, int sim_id, enum telephony_sim_status sim_status);
/* The SIM phonebook of the slot became readable (ready) or went away */
void telephony_service_simbook_status_notify(struct telephony_service *service, int sim_id, bool ready);

void telephony_service_network_status_changed_notify(struct telephony_service *service, int sim_id, struct telephony_network_status *net_status);
void telephony_service_signal_strength_changed_notify(struct telephony_service *service, int sim_id, int bars);
/* The modem moved to another cell, or lost or found one; cell NULL for none */
void telephony_service_serving_cell_changed_notify(struct telephony_service *service, int sim_id,
												   const struct telephony_serving_cell *cell);

enum telephony_message_type {
	TELEPHONY_MESSAGE_TYPE_UNKNOWN,
	TELEPHONY_MESSAGE_TYPE_CLASS0,
	TELEPHONY_MESSAGE_TYPE_TEXT
};

struct telephony_message {
	enum telephony_message_type type;
	const char *sender;
	const char *text;
	time_t sent_time;
	time_t local_sent_time;
};

void telephony_service_incoming_message_notify(struct telephony_service *service, int sim_id, struct telephony_message *message);
/* A status report for a message sent with delivery_report; ref is the one
 * send_sms handed back */
void telephony_service_sms_status_report(struct telephony_service *service, const char *ref, bool delivered);

/**
 * SIM toolkit. The driver reports the main menu of a slot (NULL when the SIM
 * has no toolkit or it went away), hands over every agent request together
 * with the function that answers it, and says when ofono cancelled or
 * released one of the slot's agents.
 */
void telephony_service_stk_menu_changed_notify(struct telephony_service *service, int sim_id,
                                               const struct stk_menu *menu);
void telephony_service_stk_request_notify(struct telephony_service *service, struct stk_request *request,
                                          stk_reply_fn reply_fn, void *token);
void telephony_service_stk_cancel_notify(struct telephony_service *service, int sim_id, bool session,
                                         bool released);

#endif

// vim:ts=4:sw=4:noexpandtab
