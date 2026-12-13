# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.28.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(mt_test_mic)

target_sources(app PRIVATE
  src/main.c
  src/reconnect_policy.c
  src/codec_tone.c
  src/tone.c
  src/voice_over_hci.c
  src/console.c
  src/cmd.c
  src/sco_codec.c
  src/sco_fail.c
)
target_sources_ifdef(CONFIG_APP_HFP_HF_MSBC_OVER_HCI app PRIVATE src/msbc.c)
target_sources_ifdef(CONFIG_APP_A2DP_SINK app PRIVATE src/a2dp_sink.c)
target_sources_ifdef(CONFIG_APP_CLIP app PRIVATE src/uplink.c src/uplink_play.c src/frame_ring.c src/clip_fmt.c)
