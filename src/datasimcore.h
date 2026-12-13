/* @@@LICENSE
*
* Copyright (c) 2026 LuneOS project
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
 * Decisions the ofono driver takes about the SIM that carries packet data,
 * kept free of D-Bus so they can be tested on their own.
 */

#ifndef DATASIMCORE_H_
#define DATASIMCORE_H_

#include <stdbool.h>

/*
 * Whether a slot holds a SIM.
 *
 * ofono's Present property is what says so, but ofono 2.19 can miss the
 * signal that turns it back on: a full SIM refresh that arrives while the
 * card is out (an eSIM profile switch sends several) leaves the SIM marked
 * "resetting", and the card coming back then takes a path that re-reads it
 * without signalling Present. A SIM whose IMSI can be read is there, so that
 * counts as present as well; otherwise packet data stays on an empty slot.
 */
bool datasim_slot_present(bool reported_present, const char *imsi);

enum datasim_roamguard_action {
	/* RoamingAllowed already says what the caller asked for */
	DATASIM_ROAMGUARD_NOTHING,
	/* write RoamingAllowed now */
	DATASIM_ROAMGUARD_APPLY,
	/* no data connection to write it on yet: keep it for when one appears */
	DATASIM_ROAMGUARD_DEFER,
};

/*
 * What to do with a roam guard the user asked for. The guard is the opposite
 * of ofono's RoamingAllowed, so the two being equal means it is not applied.
 */
enum datasim_roamguard_action datasim_roamguard_action(bool have_connection_manager,
                                                       bool want_guard,
                                                       bool roaming_allowed);

#endif
