# SPDX-License-Identifier: Apache-2.0

# msbc.c against a stand-in SBC encoder that fails, for the error path.
cmake_minimum_required(VERSION 3.28.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(mt_test_mic_msbc_error)

set(APP_SRC ${CMAKE_CURRENT_SOURCE_DIR}/../../app/src)
target_include_directories(app PRIVATE ${APP_SRC} ${ZEPHYR_LIBSBC_MODULE_DIR}/encoder/include)
target_sources(app PRIVATE src/main.c ${APP_SRC}/msbc.c)
