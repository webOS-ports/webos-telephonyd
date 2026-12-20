# @@@LICENSE
#
# Copyright (c) 2012 Simon Busch <morphis@gravedo.de>
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
# http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.
#
# LICENSE@@@

cmake_minimum_required(VERSION 2.8.7)

project(webos-telephonyd C)

include(webOS/webOS)
webos_modules_init(1 0 0 QUALIFIER RC2)
webos_component(0 1 0)

include(FindPkgConfig)

pkg_check_modules(GLIB2 REQUIRED glib-2.0)
include_directories(${GLIB2_INCLUDE_DIRS})
webos_add_compiler_flags(ALL ${GLIB2_CFLAGS})

pkg_check_modules(GIO2 REQUIRED gio-2.0)
include_directories(${GIO2_INCLUDE_DIRS})
webos_add_compiler_flags(ALL ${GIO2_CFLAGS})

pkg_check_modules(GIO-UNIX REQUIRED gio-unix-2.0)
include_directories(${GIO-UNIX_INCLUDE_DIRS})
webos_add_compiler_flags(ALL ${GIO-UNIX_CFLAGS_OTHER})

pkg_check_modules(GOBJECT2 REQUIRED gobject-2.0)
include_directories(${GOBJECT2_INCLUDE_DIRS})
webos_add_compiler_flags(ALL ${GOBJECT2_CFLAGS})

pkg_check_modules(LUNASERVICE2 REQUIRED luna-service2)
include_directories(${LUNASERVICE2_INCLUDE_DIRS})
webos_add_compiler_flags(ALL ${LUNASERVICE2_CFLAGS})

pkg_check_modules(PBNJSON_C REQUIRED pbnjson_c)
include_directories(${PBNJSON_C_INCLUDE_DIRS})
webos_add_compiler_flags(ALL ${PBNJSON_C_CFLAGS_OTHER})

# Pictures that are too large for an MMS are scaled down and re-encoded
# (src/mmsimage.c); LuneOS' gdk-pixbuf has the JPEG and PNG loaders built in.
pkg_check_modules(GDKPIXBUF REQUIRED gdk-pixbuf-2.0)
include_directories(${GDKPIXBUF_INCLUDE_DIRS})
webos_add_compiler_flags(ALL ${GDKPIXBUF_CFLAGS_OTHER})

pkg_check_modules(LUNAPREFS REQUIRED luna-prefs)
include_directories(${LUNAPREFS_INCLUDE_DIRS})
webos_add_compiler_flags(ALL ${LUNAPREFS_CFLAGS_OTHER})


find_program(GDBUS_CODEGEN_EXECUTABLE NAMES gdbus-codegen DOC "gdbus-codegen executable")
if(NOT GDBUS_CODEGEN_EXECUTABLE)
	message(FATAL_ERROR "Executable gdbus-codegen not found")
endif(GDBUS_CODEGEN_EXECUTABLE)

set(GDBUS_IF_DIR ${WEBOS_BINARY_CONFIGURED_DIR}/src)

file (MAKE_DIRECTORY ${GDBUS_IF_DIR})

execute_process(COMMAND ${GDBUS_CODEGEN_EXECUTABLE} --c-namespace OfonoInterface --generate-c-code
						ofono-interface --interface-prefix org.ofono.
						${CMAKE_CURRENT_SOURCE_DIR}/files/xml/ofono.xml
						WORKING_DIRECTORY ${GDBUS_IF_DIR}
						RESULT_VARIABLE codegen_failed)
if(codegen_failed)
		message(FATAL_ERROR "Error in generating code for ofono interface using gdbus-codegen")
endif()

include_directories(src ${GDBUS_IF_DIR})
include_directories(src src/ofono)
file(GLOB SOURCE_FILES src/*.c drivers/ofono/*.c ${GDBUS_IF_DIR}/ofono-interface.c)

webos_add_compiler_flags(ALL -Wall)
webos_add_linker_options(ALL --no-undefined)

add_executable(webos-telephonyd ${SOURCE_FILES})
target_link_libraries(webos-telephonyd
    ${GLIB2_LDFLAGS} ${LUNASERVICE2_LDFLAGS} ${PBNJSON_C_LDFLAGS}
    ${GIO2_LDFLAGS} ${GIO-UNIX_LDFLAGS} ${GOBJECT2_LDFLAGS}
    ${LUNAPREFS_LDFLAGS} ${GDKPIXBUF_LDFLAGS} rt pthread)

webos_build_daemon()
webos_build_system_bus_files()

# Unit tests for the pure helper units; they need GLib only. They can also be
# built without CMake via tests/run-tests.sh on any development machine.
option(WITH_TESTS "Build unit tests" OFF)
if(WITH_TESTS)
    enable_testing()

    add_executable(test_timeutils tests/test_timeutils.c src/timeutils.c)
    target_link_libraries(test_timeutils ${GLIB2_LDFLAGS})
    add_test(NAME timeutils COMMAND test_timeutils)

    add_executable(test_netutils tests/test_netutils.c src/netutils.c)
    target_link_libraries(test_netutils ${GLIB2_LDFLAGS})
    add_test(NAME netutils COMMAND test_netutils)

    add_executable(test_ratmode tests/test_ratmode.c src/telephonydriver.c)
    target_link_libraries(test_ratmode ${GLIB2_LDFLAGS})
    add_test(NAME ratmode COMMAND test_ratmode)

    # SIM toolkit: the request state machine, the agent against a fake ofono
    # on a private dbus-daemon (GTestDBus), the JSON side, and the luna
    # methods with luna-service2 stubbed out inside the test.
    add_executable(test_stkcore tests/test_stkcore.c src/stkcore.c)
    target_link_libraries(test_stkcore ${GLIB2_LDFLAGS})
    add_test(NAME stkcore COMMAND test_stkcore)

    add_executable(test_ofonostk tests/test_ofonostk.c drivers/ofono/ofonostk.c drivers/ofono/ofonobase.c
                   src/stkcore.c ${GDBUS_IF_DIR}/ofono-interface.c)
    target_include_directories(test_ofonostk PRIVATE drivers/ofono)
    target_link_libraries(test_ofonostk ${GLIB2_LDFLAGS} ${GIO2_LDFLAGS} ${GOBJECT2_LDFLAGS})
    add_test(NAME ofonostk COMMAND test_ofonostk)

    add_executable(test_ofonodatasim tests/test_ofonodatasim.c drivers/ofono/ofonodatasim.c)
    target_include_directories(test_ofonodatasim PRIVATE drivers/ofono)
    target_link_libraries(test_ofonodatasim ${GLIB2_LDFLAGS} ${GIO2_LDFLAGS} ${GOBJECT2_LDFLAGS})
    add_test(NAME ofonodatasim COMMAND test_ofonodatasim)

    add_executable(test_ofonotechnology tests/test_ofonotechnology.c drivers/ofono/ofonotechnology.c)
    target_include_directories(test_ofonotechnology PRIVATE drivers/ofono)
    target_link_libraries(test_ofonotechnology ${GLIB2_LDFLAGS} ${GIO2_LDFLAGS} ${GOBJECT2_LDFLAGS})
    add_test(NAME ofonotechnology COMMAND test_ofonotechnology)

    add_executable(test_ofonoims tests/test_ofonoims.c drivers/ofono/ofonoims.c drivers/ofono/ofonobase.c
                   ${GDBUS_IF_DIR}/ofono-interface.c)
    target_include_directories(test_ofonoims PRIVATE drivers/ofono)
    target_link_libraries(test_ofonoims ${GLIB2_LDFLAGS} ${GIO2_LDFLAGS} ${GOBJECT2_LDFLAGS})
    add_test(NAME ofonoims COMMAND test_ofonoims)

    add_executable(test_ofonoimsbearer tests/test_ofonoimsbearer.c drivers/ofono/ofonoimsbearer.c
                   drivers/ofono/ofonoims.c drivers/ofono/ofonobase.c ${GDBUS_IF_DIR}/ofono-interface.c)
    target_include_directories(test_ofonoimsbearer PRIVATE drivers/ofono src)
    target_link_libraries(test_ofonoimsbearer ${GLIB2_LDFLAGS} ${GIO2_LDFLAGS} ${GOBJECT2_LDFLAGS})
    add_test(NAME ofonoimsbearer COMMAND test_ofonoimsbearer)

    add_executable(test_ofonocellinfo tests/test_ofonocellinfo.c drivers/ofono/ofonocellinfo.c)
    target_include_directories(test_ofonocellinfo PRIVATE drivers/ofono src)
    target_link_libraries(test_ofonocellinfo ${GLIB2_LDFLAGS} ${GIO2_LDFLAGS} ${GOBJECT2_LDFLAGS})
    add_test(NAME ofonocellinfo COMMAND test_ofonocellinfo)

    add_executable(test_ofonophonebook tests/test_ofonophonebook.c drivers/ofono/ofonophonebook.c
                   ${GDBUS_IF_DIR}/ofono-interface.c)
    target_include_directories(test_ofonophonebook PRIVATE drivers/ofono)
    target_link_libraries(test_ofonophonebook ${GLIB2_LDFLAGS} ${GIO2_LDFLAGS} ${GOBJECT2_LDFLAGS})
    add_test(NAME ofonophonebook COMMAND test_ofonophonebook)

    # The data SIM: which slot counts as holding a SIM, the roam guard
    # decisions, and the SIM manager proxy against a fake ofono replaying an
    # eSIM profile switch.
    add_executable(test_datasimcore tests/test_datasimcore.c src/datasimcore.c)
    target_link_libraries(test_datasimcore ${GLIB2_LDFLAGS})
    add_test(NAME datasimcore COMMAND test_datasimcore)

    # The stored settings against a fake luna-prefs: a setting never stored
    # is quiet, real errors are reported, a store counts once committed.
    add_executable(test_telephonysettings tests/test_telephonysettings.c src/telephonysettings.c)
    target_link_libraries(test_telephonysettings ${GLIB2_LDFLAGS})
    add_test(NAME telephonysettings COMMAND test_telephonysettings)

    add_executable(test_ofonosimmanager tests/test_ofonosimmanager.c drivers/ofono/ofonosimmanager.c
                   drivers/ofono/ofonobase.c src/datasimcore.c ${GDBUS_IF_DIR}/ofono-interface.c)
    target_include_directories(test_ofonosimmanager PRIVATE drivers/ofono)
    target_link_libraries(test_ofonosimmanager ${GLIB2_LDFLAGS} ${GIO2_LDFLAGS} ${GOBJECT2_LDFLAGS})
    add_test(NAME ofonosimmanager COMMAND test_ofonosimmanager)

    add_executable(test_stkjson tests/test_stkjson.c src/stkjson.c src/stkcore.c)
    target_link_libraries(test_stkjson ${GLIB2_LDFLAGS} ${PBNJSON_C_LDFLAGS})
    add_test(NAME stkjson COMMAND test_stkjson)

    add_executable(test_telephonyservice_stk tests/test_telephonyservice_stk.c src/telephonyservice_stk.c
                   src/stkjson.c src/stkcore.c src/luna_service_utils.c)
    target_link_libraries(test_telephonyservice_stk ${GLIB2_LDFLAGS} ${PBNJSON_C_LDFLAGS})
    add_test(NAME telephonyservice_stk COMMAND test_telephonyservice_stk)

    add_executable(test_telephonyservice_simbook tests/test_telephonyservice_simbook.c
                   src/telephonyservice_simbook.c src/luna_service_utils.c)
    target_link_libraries(test_telephonyservice_simbook ${GLIB2_LDFLAGS} ${PBNJSON_C_LDFLAGS})
    add_test(NAME telephonyservice_simbook COMMAND test_telephonyservice_simbook)

    add_executable(test_smsdelivery tests/test_smsdelivery.c src/smsdelivery.c)
    target_link_libraries(test_smsdelivery ${GLIB2_LDFLAGS})
    add_test(NAME smsdelivery COMMAND test_smsdelivery)

    add_executable(test_ofonosms tests/test_ofonosms.c drivers/ofono/ofonomessagemanager.c
                   drivers/ofono/ofonosmshistory.c drivers/ofono/ofonomessage.c drivers/ofono/ofonobase.c
                   src/timeutils.c ${GDBUS_IF_DIR}/ofono-interface.c)
    target_include_directories(test_ofonosms PRIVATE drivers/ofono)
    target_link_libraries(test_ofonosms ${GLIB2_LDFLAGS} ${GIO2_LDFLAGS} ${GOBJECT2_LDFLAGS})
    add_test(NAME ofonosms COMMAND test_ofonosms)

    add_executable(test_numberutils tests/test_numberutils.c src/numberutils.c)
    target_link_libraries(test_numberutils ${GLIB2_LDFLAGS})
    add_test(NAME numberutils COMMAND test_numberutils)

    add_executable(test_mmscore tests/test_mmscore.c src/mmscore.c src/numberutils.c)
    target_link_libraries(test_mmscore ${GLIB2_LDFLAGS} ${GIO2_LDFLAGS})
    add_test(NAME mmscore COMMAND test_mmscore)

    add_executable(test_mmsdclient tests/test_mmsdclient.c tests/fake_mmsd.c src/mmsdclient.c src/mmscore.c src/numberutils.c)
    target_include_directories(test_mmsdclient PRIVATE tests)
    target_link_libraries(test_mmsdclient ${GLIB2_LDFLAGS} ${GIO2_LDFLAGS} ${GOBJECT2_LDFLAGS})
    add_test(NAME mmsdclient COMMAND test_mmsdclient)

    add_executable(test_mmsjson tests/test_mmsjson.c src/mmsjson.c src/mmscore.c src/numberutils.c)
    target_link_libraries(test_mmsjson ${GLIB2_LDFLAGS} ${GIO2_LDFLAGS} ${PBNJSON_C_LDFLAGS})
    add_test(NAME mmsjson COMMAND test_mmsjson)

    add_executable(test_mmsimage tests/test_mmsimage.c src/mmsimage.c src/mmscore.c src/numberutils.c)
    target_link_libraries(test_mmsimage ${GLIB2_LDFLAGS} ${GOBJECT2_LDFLAGS} ${GDKPIXBUF_LDFLAGS})
    add_test(NAME mmsimage COMMAND test_mmsimage)

    add_executable(test_telephonyservice_mms tests/test_telephonyservice_mms.c tests/fake_mmsd.c
                   src/telephonyservice_mms.c src/mmsjson.c src/mmscore.c src/numberutils.c src/mmsdclient.c src/mmsimage.c
                   src/luna_service_utils.c src/timeutils.c)
    target_include_directories(test_telephonyservice_mms PRIVATE tests)
    target_link_libraries(test_telephonyservice_mms ${GLIB2_LDFLAGS} ${GIO2_LDFLAGS} ${GOBJECT2_LDFLAGS}
                          ${PBNJSON_C_LDFLAGS} ${GDKPIXBUF_LDFLAGS})
    add_test(NAME telephonyservice_mms COMMAND test_telephonyservice_mms)
endif()
