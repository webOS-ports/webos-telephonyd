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

#include <glib.h>

#include "datasimcore.h"

static void test_slot_present(void)
{
	g_assert_true(datasim_slot_present(true, NULL));
	g_assert_true(datasim_slot_present(true, ""));
	g_assert_true(datasim_slot_present(true, "208150000000000"));
	/* ofono missed the Present signal but read the card */
	g_assert_true(datasim_slot_present(false, "208150000000000"));
	g_assert_false(datasim_slot_present(false, NULL));
	g_assert_false(datasim_slot_present(false, ""));
}

static void test_roamguard_without_connection_manager(void)
{
	g_assert_cmpint(datasim_roamguard_action(false, true, false), ==, DATASIM_ROAMGUARD_DEFER);
	g_assert_cmpint(datasim_roamguard_action(false, true, true), ==, DATASIM_ROAMGUARD_DEFER);
	g_assert_cmpint(datasim_roamguard_action(false, false, false), ==, DATASIM_ROAMGUARD_DEFER);
	g_assert_cmpint(datasim_roamguard_action(false, false, true), ==, DATASIM_ROAMGUARD_DEFER);
}

static void test_roamguard_with_connection_manager(void)
{
	/* guard wanted, roaming allowed: switch roaming off */
	g_assert_cmpint(datasim_roamguard_action(true, true, true), ==, DATASIM_ROAMGUARD_APPLY);
	/* guard wanted, roaming already off */
	g_assert_cmpint(datasim_roamguard_action(true, true, false), ==, DATASIM_ROAMGUARD_NOTHING);
	/* no guard wanted, roaming off: switch roaming on */
	g_assert_cmpint(datasim_roamguard_action(true, false, false), ==, DATASIM_ROAMGUARD_APPLY);
	/* no guard wanted, roaming already on */
	g_assert_cmpint(datasim_roamguard_action(true, false, true), ==, DATASIM_ROAMGUARD_NOTHING);
}

int main(int argc, char **argv)
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/datasimcore/slot-present", test_slot_present);
	g_test_add_func("/datasimcore/roamguard-without-connection-manager",
					test_roamguard_without_connection_manager);
	g_test_add_func("/datasimcore/roamguard-with-connection-manager",
					test_roamguard_with_connection_manager);

	return g_test_run();
}

// vim:ts=4:sw=4:noexpandtab
