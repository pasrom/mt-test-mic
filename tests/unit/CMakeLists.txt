# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.28.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(mt_test_mic_unit)

set(APP_SRC ${CMAKE_CURRENT_SOURCE_DIR}/../../app/src)
target_include_directories(app PRIVATE ${APP_SRC})
target_sources(app PRIVATE
  src/test_reconnect_policy.c
  src/test_tone.c
  src/test_cmd.c
  src/test_msbc.c
  src/test_frame_ring.c
  src/test_clip_fmt.c
  src/test_uplink_play.c
  src/test_sco_codec.c
  src/test_sco_fail.c
  ${APP_SRC}/reconnect_policy.c
  ${APP_SRC}/tone.c
  ${APP_SRC}/cmd.c
  ${APP_SRC}/msbc.c
  ${APP_SRC}/frame_ring.c
  ${APP_SRC}/clip_fmt.c
  ${APP_SRC}/uplink_play.c
  ${APP_SRC}/sco_codec.c
  ${APP_SRC}/sco_fail.c
)
