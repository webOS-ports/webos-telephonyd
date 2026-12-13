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

int main(int argc, char **argv)
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/datasimcore/slot-present", test_slot_present);

	return g_test_run();
}

// vim:ts=4:sw=4:noexpandtab
