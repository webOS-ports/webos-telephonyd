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
 * The radio access technology, from ofono's names to com.palm.wan's network
 * type, including 5G: "nr" from ofono, "5g" towards the status bar.
 */

#include <string.h>

#include <glib.h>

#include "ofonotechnology.h"

static void test_parse_technology(void)
{
	g_assert_cmpint(parse_ofono_network_technology("gsm"), ==, OFONO_NETWORK_TECHNOLOGY_GSM);
	g_assert_cmpint(parse_ofono_network_technology("edge"), ==, OFONO_NETWORK_TECHNOLOGY_EDGE);
	g_assert_cmpint(parse_ofono_network_technology("umts"), ==, OFONO_NETWORK_TECHNOLOGY_UMTS);
	g_assert_cmpint(parse_ofono_network_technology("hspa"), ==, OFONO_NETWORK_TECHNOLOGY_HSPA);
	g_assert_cmpint(parse_ofono_network_technology("lte"), ==, OFONO_NETWORK_TECHNOLOGY_LTE);
	g_assert_cmpint(parse_ofono_network_technology("nr"), ==, OFONO_NETWORK_TECHNOLOGY_NR);

	/* An empty name is what oFono gives for a technology it cannot name */
	g_assert_cmpint(parse_ofono_network_technology(""), ==, OFONO_NETWORK_TECHNOLOGY_UNKNOWN);
	g_assert_cmpint(parse_ofono_network_technology("5g"), ==, OFONO_NETWORK_TECHNOLOGY_UNKNOWN);
	g_assert_cmpint(parse_ofono_network_technology(NULL), ==, OFONO_NETWORK_TECHNOLOGY_UNKNOWN);
}

/* Back to the names they were parsed from, for what telephonyd reports */
static void test_technology_to_string(void)
{
	static const char *const names[] = { "gsm", "edge", "umts", "hspa", "lte", "nr" };
	unsigned int i;

	for (i = 0; i < G_N_ELEMENTS(names); i++)
		g_assert_cmpstr(ofono_network_technology_to_string(parse_ofono_network_technology(names[i])), ==, names[i]);

	g_assert_cmpstr(ofono_network_technology_to_string(OFONO_NETWORK_TECHNOLOGY_UNKNOWN), ==, "");
	g_assert_cmpstr(ofono_network_technology_to_string(OFONO_NETWORK_TECHNOLOGY_MAX), ==, "");
}

static void test_parse_bearer(void)
{
	g_assert_cmpint(parse_ofono_connection_bearer("gprs"), ==, OFONO_CONNECTION_BEARER_GPRS);
	g_assert_cmpint(parse_ofono_connection_bearer("hspa"), ==, OFONO_CONNECTION_BEARER_HSPA);
	g_assert_cmpint(parse_ofono_connection_bearer("lte"), ==, OFONO_CONNECTION_BEARER_LTE);
	g_assert_cmpint(parse_ofono_connection_bearer("none"), ==, OFONO_CONNECTION_BEARER_UNKNOWN);
	g_assert_cmpint(parse_ofono_connection_bearer(NULL), ==, OFONO_CONNECTION_BEARER_UNKNOWN);
}

static void test_select_without_data(void)
{
	/* No bearer: the registered technology decides */
	g_assert_cmpint(select_wan_network_type(OFONO_CONNECTION_BEARER_UNKNOWN, OFONO_NETWORK_TECHNOLOGY_UMTS),
					==, WAN_NETWORK_TYPE_UMTS);
	g_assert_cmpint(select_wan_network_type(OFONO_CONNECTION_BEARER_UNKNOWN, OFONO_NETWORK_TECHNOLOGY_HSPA),
					==, WAN_NETWORK_TYPE_HSDPA);
	g_assert_cmpint(select_wan_network_type(OFONO_CONNECTION_BEARER_UNKNOWN, OFONO_NETWORK_TECHNOLOGY_LTE),
					==, WAN_NETWORK_TYPE_LTE);
	g_assert_cmpint(select_wan_network_type(OFONO_CONNECTION_BEARER_UNKNOWN, OFONO_NETWORK_TECHNOLOGY_NR),
					==, WAN_NETWORK_TYPE_NR);
	g_assert_cmpint(select_wan_network_type(OFONO_CONNECTION_BEARER_UNKNOWN, OFONO_NETWORK_TECHNOLOGY_UNKNOWN),
					==, WAN_NETWORK_TYPE_NONE);
}

static void test_select_with_data(void)
{
	/* A bearer otherwise decides, as before */
	g_assert_cmpint(select_wan_network_type(OFONO_CONNECTION_BEARER_HSPA, OFONO_NETWORK_TECHNOLOGY_UMTS),
					==, WAN_NETWORK_TYPE_HSDPA);
	g_assert_cmpint(select_wan_network_type(OFONO_CONNECTION_BEARER_LTE, OFONO_NETWORK_TECHNOLOGY_LTE),
					==, WAN_NETWORK_TYPE_LTE);

	/* LTE data on a cell with an NR leg (EN-DC) is 5G */
	g_assert_cmpint(select_wan_network_type(OFONO_CONNECTION_BEARER_LTE, OFONO_NETWORK_TECHNOLOGY_NR),
					==, WAN_NETWORK_TYPE_NR);

	/* A 3G bearer while registration still says NR follows the bearer */
	g_assert_cmpint(select_wan_network_type(OFONO_CONNECTION_BEARER_HSPA, OFONO_NETWORK_TECHNOLOGY_NR),
					==, WAN_NETWORK_TYPE_HSDPA);
}

static void test_radio_type(void)
{
	g_assert_cmpstr(ofono_network_technology_to_radio_type(OFONO_NETWORK_TECHNOLOGY_GSM), ==, "gsm");
	g_assert_cmpstr(ofono_network_technology_to_radio_type(OFONO_NETWORK_TECHNOLOGY_EDGE), ==, "gsm");
	g_assert_cmpstr(ofono_network_technology_to_radio_type(OFONO_NETWORK_TECHNOLOGY_UMTS), ==, "wcdma");
	g_assert_cmpstr(ofono_network_technology_to_radio_type(OFONO_NETWORK_TECHNOLOGY_HSPA), ==, "wcdma");
	g_assert_cmpstr(ofono_network_technology_to_radio_type(OFONO_NETWORK_TECHNOLOGY_LTE), ==, "lte");
	g_assert_cmpstr(ofono_network_technology_to_radio_type(OFONO_NETWORK_TECHNOLOGY_NR), ==, "nr");
	g_assert_null(ofono_network_technology_to_radio_type(OFONO_NETWORK_TECHNOLOGY_UNKNOWN));
	g_assert_null(ofono_network_technology_to_radio_type(OFONO_NETWORK_TECHNOLOGY_MAX));
}

static void test_parse_mobile_code(void)
{
	int value = -1;

	g_assert_true(ofono_parse_mobile_code("204", &value));
	g_assert_cmpint(value, ==, 204);
	/* oFono's MNC keeps its leading zero */
	g_assert_true(ofono_parse_mobile_code("04", &value));
	g_assert_cmpint(value, ==, 4);
	g_assert_true(ofono_parse_mobile_code("0", &value));
	g_assert_cmpint(value, ==, 0);

	value = 77;
	g_assert_false(ofono_parse_mobile_code("", &value));
	g_assert_false(ofono_parse_mobile_code(NULL, &value));
	g_assert_false(ofono_parse_mobile_code("2044", &value));
	g_assert_false(ofono_parse_mobile_code("20a", &value));
	g_assert_false(ofono_parse_mobile_code("-4", &value));
	g_assert_false(ofono_parse_mobile_code(" 4", &value));
	g_assert_cmpint(value, ==, 77);
	g_assert_false(ofono_parse_mobile_code("204", NULL));
}

static void test_serving_cell(void)
{
	struct telephony_serving_cell cell;
	struct telephony_serving_cell untouched;

	/* the Q25's: Vodafone NL over EDGE */
	g_assert_true(ofono_serving_cell_from_registration(OFONO_NETWORK_REGISTRATION_STATUS_REGISTERED,
		OFONO_NETWORK_TECHNOLOGY_EDGE, "204", "04", 201, 3498, &cell));
	g_assert_cmpstr(cell.radio_type, ==, "gsm");
	g_assert_cmpint(cell.mcc, ==, 204);
	g_assert_cmpint(cell.mnc, ==, 4);
	g_assert_cmpuint(cell.area_code, ==, 201);
	g_assert_cmpuint(cell.cell_id, ==, 3498);

	/* roaming is registered too; an LTE E-UTRAN cell id is 28 bits */
	g_assert_true(ofono_serving_cell_from_registration(OFONO_NETWORK_REGISTRATION_STATUS_ROAMING,
		OFONO_NETWORK_TECHNOLOGY_LTE, "262", "01", 0xfffd, 0x0fffffffu, &cell));
	g_assert_cmpstr(cell.radio_type, ==, "lte");
	g_assert_cmpuint(cell.cell_id, ==, 0x0fffffffu);

	memset(&untouched, 0x5a, sizeof(untouched));
	cell = untouched;

	/* not registered */
	g_assert_false(ofono_serving_cell_from_registration(OFONO_NETWORK_REGISTRATION_STATUS_SEARCHING,
		OFONO_NETWORK_TECHNOLOGY_LTE, "204", "04", 201, 3498, &cell));
	g_assert_false(ofono_serving_cell_from_registration(OFONO_NETWORK_REGISTRATION_STATUS_UNREGISTERED,
		OFONO_NETWORK_TECHNOLOGY_LTE, "204", "04", 201, 3498, &cell));
	g_assert_false(ofono_serving_cell_from_registration(OFONO_NETWORK_REGISTRATION_STATUS_DENIED,
		OFONO_NETWORK_TECHNOLOGY_LTE, "204", "04", 201, 3498, &cell));
	g_assert_false(ofono_serving_cell_from_registration(OFONO_NETWORK_REGISTRATION_STATUS_UNKNOWN,
		OFONO_NETWORK_TECHNOLOGY_LTE, "204", "04", 201, 3498, &cell));
	/* a technology there is no radio type for */
	g_assert_false(ofono_serving_cell_from_registration(OFONO_NETWORK_REGISTRATION_STATUS_REGISTERED,
		OFONO_NETWORK_TECHNOLOGY_UNKNOWN, "204", "04", 201, 3498, &cell));
	/* no or a broken country or network code; MCC 0 is no country */
	g_assert_false(ofono_serving_cell_from_registration(OFONO_NETWORK_REGISTRATION_STATUS_REGISTERED,
		OFONO_NETWORK_TECHNOLOGY_LTE, NULL, "04", 201, 3498, &cell));
	g_assert_false(ofono_serving_cell_from_registration(OFONO_NETWORK_REGISTRATION_STATUS_REGISTERED,
		OFONO_NETWORK_TECHNOLOGY_LTE, "204", "", 201, 3498, &cell));
	g_assert_false(ofono_serving_cell_from_registration(OFONO_NETWORK_REGISTRATION_STATUS_REGISTERED,
		OFONO_NETWORK_TECHNOLOGY_LTE, "000", "04", 201, 3498, &cell));
	/* no cell id yet, or the RIL's "unknown" */
	g_assert_false(ofono_serving_cell_from_registration(OFONO_NETWORK_REGISTRATION_STATUS_REGISTERED,
		OFONO_NETWORK_TECHNOLOGY_LTE, "204", "04", 201, 0, &cell));
	g_assert_false(ofono_serving_cell_from_registration(OFONO_NETWORK_REGISTRATION_STATUS_REGISTERED,
		OFONO_NETWORK_TECHNOLOGY_LTE, "204", "04", 201, 0xFFFFFFFFu, &cell));
	g_assert_cmpmem(&cell, sizeof(cell), &untouched, sizeof(untouched));

	g_assert_false(ofono_serving_cell_from_registration(OFONO_NETWORK_REGISTRATION_STATUS_REGISTERED,
		OFONO_NETWORK_TECHNOLOGY_LTE, "204", "04", 201, 3498, NULL));
}

int main(int argc, char **argv)
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/ofonotechnology/parse-technology", test_parse_technology);
	g_test_add_func("/ofonotechnology/technology-to-string", test_technology_to_string);
	g_test_add_func("/ofonotechnology/parse-bearer", test_parse_bearer);
	g_test_add_func("/ofonotechnology/select-without-data", test_select_without_data);
	g_test_add_func("/ofonotechnology/select-with-data", test_select_with_data);
	g_test_add_func("/ofonotechnology/radio-type", test_radio_type);
	g_test_add_func("/ofonotechnology/parse-mobile-code", test_parse_mobile_code);
	g_test_add_func("/ofonotechnology/serving-cell", test_serving_cell);

	return g_test_run();
}
