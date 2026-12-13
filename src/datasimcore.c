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

#include "datasimcore.h"

bool datasim_slot_present(bool reported_present, const char *imsi)
{
	return reported_present || (imsi && imsi[0] != '\0');
}

enum datasim_roamguard_action datasim_roamguard_action(bool have_connection_manager,
                                                       bool want_guard,
                                                       bool roaming_allowed)
{
	if (!have_connection_manager)
		return DATASIM_ROAMGUARD_DEFER;

	if (want_guard != roaming_allowed)
		return DATASIM_ROAMGUARD_NOTHING;

	return DATASIM_ROAMGUARD_APPLY;
}
