# MT Test Mic

Firmware that turns a classic ESP32 board (ESP32-DevKitC) into a Bluetooth hands-free
device named "MT Test Mic". Its microphone signal is a generated test tone: 1 kHz, mSBC
wideband (16 kHz) with CVSD (8 kHz) as fallback. A Mac pairs with it like with a headset
and sees it as an audio input. The board reconnects by itself after a reset or a lost
link, and a serial console changes the tone, mutes it or makes the board forget its
pairing. The purpose is a reproducible audio source for end-to-end tests of software that
records Bluetooth microphones.

It is built with [Zephyr](https://zephyrproject.org). Voice over HCI on the ESP32 needs
changes to Zephyr that are not upstream yet; `west.yml` pins a Zephyr fork branch that
carries them on top of Zephyr pull request #118609 (voice over HCI host API):

1. drivers: bluetooth: hci: esp32: pass SCO data to the host
2. Bluetooth: Classic: make SC host support configurable (off with the ESP32 controller,
   which asserts on (e)SCO data over an AES-CCM link)
3. Bluetooth: HCI: fix voice setting PCM bit position mask
4. Bluetooth: Classic: one voice setting helper, 8-bit transparent over HCI (the ESP32
   records digital silence with the 16-bit setting)
5. Bluetooth: Classic: release the connection when Create Connection fails

## Hardware

- ESP32-DevKitC (ESP32-D0WD, tested with revision V3), USB serial.
- A Mac with [blueutil](https://github.com/toy/blueutil) and ffmpeg for pairing and
  measuring (`brew install blueutil ffmpeg`). Any other hands-free audio gateway works
  for the firmware itself.

## Build

Needs the Zephyr SDK with the `xtensa-espressif_esp32_zephyr-elf` toolchain and west
([Zephyr getting started](https://docs.zephyrproject.org/latest/develop/getting_started/index.html)).

```sh
west init -m https://github.com/pasrom/mt-test-mic mt-test-mic-workspace
cd mt-test-mic-workspace
west update
west blobs fetch hal_espressif
west build -b esp32_devkitc/esp32/procpu -d build mt-test-mic/app
```

For a CVSD-only (8 kHz) build add `-- -DCONFIG_APP_HFP_HF_MSBC_OVER_HCI=n`.

## Releases

A tag `v<semver>` on a commit of `main` (`v0.1.0`) makes CI build a release after the
unit tests passed (`.github/workflows/release.yml`, on a GitHub-hosted runner, with the
SDK version pinned). The release holds:

- `mt-test-mic-<tag>.bin` and `.elf`, the firmware, and `mt-test-mic-<tag>-cvsd.bin` and
  `.elf`, the CVSD-only one;
- `mt-test-mic-<tag>.json` (and `-cvsd.json`), the flash manifest: the image's offset
  (`0x1000`; there is no separate bootloader or partition table), the flash settings
  and the clip partition;
- `SHA256SUMS` over all files, LICENSE and NOTICE.

The job fails unless the firmware's status line would show `ver=<tag without v>` and a
clean `fw=<commit>`. It ships no clip: write one with `clip.sh`, or with `--full --clip`
below.

To flash a release, from a Mac or a Linux host with curl and a Python with esptool 5 or
later and pyserial, with no Zephyr workspace and no Bluetooth permission (it runs over SSH):

```sh
scripts/flash-release.sh v0.1.0 /dev/cu.usbserial-0001
```

It downloads the manifest and the image, checks them against `SHA256SUMS`, writes the
image only, so that the clip and the bond stay, and fails unless `status` then shows the
release's `ver` and `fw`. `--full` erases the whole flash first, for a new board or a new
flash layout; `--clip CLIP` then writes a clip as well (an image from `clip_image.py`, or
an audio file it encodes as `clip.sh` does, which needs ffmpeg), and `--clip-sha SHA`
refuses a clip with another SHA-256 than the `clip=` it should show. The erase deletes
the board's bond: remove the Mac's pairing afterwards too (`blueutil --unpair`, in a
session with the Bluetooth permission). Nothing ever flashes a board on its own.

## Scripts

The scripts in `scripts/` take their settings from the environment:

```sh
export MIC_PORT=/dev/cu.usbserial-0001    # serial port of the board
export MIC_ADDR=xx-xx-xx-xx-xx-xx         # its Bluetooth address, as blueutil prints it
export PYTHON=python3                     # a Python with pyserial and numpy
```

| Script | What it does |
|---|---|
| `flash.sh [--erase] [BUILD_DIR]` | Flash. `--erase` wipes the flash and with it the board's bond, then unpairs on the Mac. Without a pairing on the Mac it erases anyway. |
| `pair.sh` | Pair from scratch on both sides: `forget` on the board, unpair on the Mac, pair, connect. |
| `measure.sh [SECONDS] [OUT.wav]` | Record the board on the Mac and print rate, level and frequency. |
| `hil.sh [--flash BUILD_DIR] [--erase] [--cvsd]` | Hardware-in-the-loop test, exit code 0 on pass (see below). |
| `clip.sh AUDIO_FILE` | Store an audio file as the clip for `play clip` (see below). |
| `flash-release.sh [--full [--clip CLIP [--clip-sha SHA]]] TAG PORT` | Flash a release from GitHub (see Releases). |
| `mic_serial.py PORT cmd LINE...` | Send console commands and print the answers, without resetting the board. |

Never remove the pairing on the Mac alone. A board that still holds its bond goes on paging
a Mac that forgot it, and macOS then shows a connection dialog. Always both sides, the
board first: `forget` on the board, then `blueutil --unpair`, `blueutil --pair` and
`--connect` (`pair.sh` does exactly that). A Mac that holds a pairing the board lost does
no harm.

## Serial console

115200 baud. One command per line; each is answered with `cmd: ok <line>` or
`cmd: error <errno> <line>`. Settings are not stored and start over at a reset.
A line may end with a request tag, `#` and exactly 8 hex digits
(`status #00c0ffee`); the `status:` and `forget:` answers then start with
`req=#00c0ffee`, and so does the line that gives the reason for a refused
command, where there is one. `mic_serial.py` tags every line and takes only
answers with its tag. A tag of another length is refused like any bad argument
(`cmd: error -22`). Scripts and firmware must match: a `mic_serial.py`
that sends tags of another form, such as one from before the 8-digit tags,
falls back to untagged lines against this firmware and only warns ("the
firmware takes no request tag"), and its answers are then not tied to the
request.

| Command | Effect |
|---|---|
| `mute` / `unmute` | Silence (digital zeros) instead of the tone or the clip, and back. A clip waits at its position while muted. |
| `tone <hz> [amp]` | Tone frequency, 20 to 7000 Hz, and optionally its peak amplitude, 0 to 32767 (default 1000 Hz, 8000). A tone at or above half the link's sample rate (4000 Hz on CVSD) is sent as silence. |
| `gap <ms>` | Silence for 1 to 60000 ms from now; a clip waits at its position and goes on after the gap. |
| `forget` | Delete the stored pairing, stop paging, wait to be paired again. |
| `gap <ms> at <frame>` | While the clip plays: silence of 1 to 60000 ms (in 7.5 ms mSBC frames, rounded up) in place of the clip from its frame `<frame>` on (counted from 0, as `played` counts); the clip then goes on with that frame. The board starts it in the TX thread, so it lands on that frame however late the command came, as long as it came before. Refused with `cmd: error` and a `gap:` line with the reason when no clip is playing, when another scheduled gap is armed or held, when the clip has handed out that frame already, or when the clip ends before it. A stop or a new play drops a gap that is armed or held. |
| `play clip` / `play stop` | Send the clip stored in flash instead of the tone, and back to the tone. On a link that does not run mSBC, or without a valid clip, `play clip` is answered with `cmd: error` and a `play:` line with the reason. |
| `status` | One line: bond, link, hands-free connection, paging mode, audio link and tone settings, and what the audio link sent: `tx` packets the host reported sent, `fill` packets filled with silence for lack of audio, `nobuf` intervals without a free TX buffer, `tx_err` packets that failed to encode or to queue; `sco_seen` audio links that reached the board since boot, `sco_link` the last one's type and interval in µs with the controller's SCO MTU (`esco/7500/60`, or `esco/3750/255` for HFP T1; `none` before the first, or if they could not be read), the values the voice path checks a link against, `voice_fail` the last step that failed on one, with its error and the number of the link it failed on (`voice_init/connect:-16@3`; `none`, or `never` if no audio link came at all), `fail_link` the same values for the link it failed on (`none` without a failure or if they could not be read); in builds with them also the clip (`clip=<sha256>`, play state, frames sent, underruns, `played` frames of the clip handed out, `sched_gap` as `none`, `armed@<frame>`, `held@<frame>` or `done@<frame>`; `done` stays until the next play) and the A2DP sink; then `ver`, the release the firmware was built from (`0.1.0` for a build of the tag `v0.1.0` without changes, `dev` for any other build); last `fw`, the commit the firmware was built from as 12 hex digits, with `-dirty` if a tracked file differed from it, or `unknown` when the app is not tracked in the git repository it sits in (an archive), there is no commit, or git fails. |

Opening the port does not reset the board when DTR and RTS are released in the right
order, which `mic_serial.py` does; some terminal programs reset it.

## Clip

The board can send a prepared recording, such as speech, instead of the tone.
`scripts/clip.sh AUDIO_FILE` encodes it to mSBC frames on the Mac and writes them
with esptool to `clip_partition`. The firmware and the bond stay as they are, and
nothing is written when `status` already shows the same `clip=<sha256>`. The board
sends the frames as they are, one per 7.5 ms (in two halves on a 3.75 ms link), so a clip
plays bit-exact.

For this the board overlay changes the flash layout of the ESP32 DevKitC (4 MB): it drops
the second image slot and the app CPU partitions, and gives the freed 2240 KiB from
0x170000 to `clip_partition`. That holds about 300 s; `clip.sh` refuses a longer clip,
since the storage partition with the bond starts right after it. A board flashed with
this layout should be erased once (`flash.sh --erase`) when coming from another one.

## Measure

```sh
scripts/measure.sh 5 mic.wav --expect-rate 16000 --expect-hz 1000
```

Expected with the default tone: `rate=16000`, `peak_hz=1000`, about -15.3 dBFS.

## Tests

- Unit tests (`tests/unit`, ztest on `native_sim`): the reconnect policy (every row of the
  table below), the mSBC encoder (layout, H2 headers, encode and decode back to 1000 Hz at
  the input level), the tone generator and the console command parser. `tests/msbc_error`
  covers the encode error path with a failing stand-in encoder. Also run with
  AddressSanitizer (`native_sim/native/64`).

  ```sh
  west twister -T mt-test-mic/tests -p native_sim -p native_sim/native/64
  ```

  `native_sim` needs a Linux host (CI runs it); it does not build on macOS.
- Mutation check (`tests/mutation/mutate.py`): changes one line of the code under test at a
  time and expects the unit tests to fail.
- Script tests (`tests/scripts`): the console client, the clip image and `clip.sh`, the
  firmware's `ver` and `fw` from git, the release manifest and `flash-release.sh`, against
  stand-ins for the board, esptool and ffmpeg. `tests/mutation/mutate_scripts.py` changes
  one decision in a script at a time and expects them to fail.
- Firmware builds, mSBC and CVSD-only: `west twister -T mt-test-mic/app -p esp32_devkitc/esp32/procpu`.
- Hardware in the loop (`scripts/hil.sh`, macOS with the board attached): pairs on both
  sides, records 5 s (16 kHz, 1000 Hz, level window), hard-resets the board and expects
  the tone back within 20 s, checks `mute`, `tone 440` and `gap`, then `forget` and a new
  pairing. Every recording must be 16-bit PCM at the link's rate and of the requested
  length; one that is not is made once more.

CI (`.github/workflows/ci.yml`) runs the unit tests, the firmware builds and the mutation
check on every push to main and every pull request.

## Behaviour

The device keeps its link key for the Mac and never deletes it by itself (only the
console command `forget` does). How it comes back:

| What happened | What the device does |
|---|---|
| Boot, or the link was lost (HCI reason 0x08 or 0x22) | Pages the Mac after 0.5 s (boot) or 8 s (lost link), then with a pause that doubles from 1 s to 60 s while the Mac cannot be reached. Measured: tone back 9 to 10 s after a hard reset. |
| The Mac closed the link (`blueutil --disconnect`, the Bluetooth menu, Bluetooth off, shutdown; 0x13, 0x15 and every other reason but a lost link) | Pages the Mac after 30 s, then with a pause that doubles up to 5 min. Measured: connected again 34 to 35 s after `blueutil --disconnect`. A `blueutil --connect` during the pause works at once. |
| The device closed the link itself while reconnecting (0x16: a step without an answer for 40 s) | Goes on with the paging it had before. Unit-tested. |
| The Mac connected and went away again without opening the hands-free connection | Goes on as before that connection; a short visit does not end the paging. Unit-tested, not tested on the board. |
| The Mac left an authentication unanswered (it deleted the pairing: it accepts the connection and then waits on a dialog for 30 s; a Mac that is asleep, or a link that breaks during the authentication, looks the same) | One more attempt, 30 s later at the earliest. After the second one in a row the device pages every 5 min, without end. Measured with the pause set to 45 s: attempts 30 s, 60 s, 45 s, 45 s after the end of the one before. |
| The Mac answered that the key is missing or wrong | The device pages every 10 min, without end. Unit-tested, not tested on the board: macOS leaves the authentication unanswered instead. |

The rare paging ends when the Mac authenticates with a valid key, pairs again or opens the
hands-free connection: from then on the rows above apply again. A reset of the board also
ends it; the device then makes the two quicker attempts first. The device stays
connectable and discoverable the whole time. On a link on which the authentication failed
the device starts nothing more, and closes it after 40 s if the Mac neither authenticated
nor paired on it.

An SDP request or a hands-free connect of the device that gets no answer for 40 s ends with
the device closing the link and paging again. Every 10 s the firmware compares its own state
with the connections the Bluetooth host reports, so that a lost event cannot leave it stuck.
It acts on a difference when it finds the same one again 1 s later. A link end it makes up
for that way counts as a lost link, whatever the reason was.

All delays are Kconfig options (`APP_AUTO_RECONNECT_*` in `app/Kconfig`). The decisions are
in `app/src/reconnect_policy.c`, without Bluetooth calls, and covered by the unit tests.

## Known limits

- Security: the host does not enable BR/EDR Secure Connections
  (`CONFIG_BT_CLASSIC_SC_HOST_SUPPORT` is off, fork commit 2). Links use E0 encryption
  instead of AES-CCM, P-192 instead of P-256 for the key agreement and legacy
  authentication; there is no Secure Connections Only mode and no security level 4.
  `CONFIG_BT_CLASSIC_SC_HOST_SUPPORT=y` turns it on and brings back the controller assert
  on the first (e)SCO packet over HCI. Pairing is Just Works without confirmation on the
  device. Use it as a test fixture, not as a secure device.
- The device has room for one bond. Somebody who uses the Mac's Bluetooth address can pair
  anew and so replace the stored key; the Mac then has to pair again. The device cannot
  tell this from the Mac's own new pairing.
- The same person can also delete the bond without leaving a new one, by pairing with the
  authentication requirement "no bonding": the host overwrites the bonded key slot and
  clears it at the disconnect. Way back: unpair on the Mac and run `pair.sh`. Read from the
  host's code, not tried on the board.
- Somebody who uses the Mac's address and fails the authentication makes the device's
  paging rare (every 5 or 10 min) until the Mac authenticates, pairs or opens the
  hands-free connection, or the board is reset. The bond itself stays.
- A second host cannot pair while a bond is stored. Run `forget` first.
- While the device pages (up to 5.12 s per page), a connection request from the Mac is
  rejected: the host has one connection object (`CONFIG_BT_MAX_CONN=1`) and the page
  holds it. With the Mac in reach the device's own page gets through instead.
- The downlink (audio from the Mac) is discarded; there is no mSBC decoder on the device.
- mSBC runs on an eSCO link with 7.5 ms and 60 bytes per packet (HFP T2), one packet per
  interval, and on one with 3.75 ms and 30 bytes (HFP T1), where each 60-byte packet goes
  out in two halves and the receiver finds it again by its H2 header; `tx` then counts
  halves, and `fill` still counts packets. The Mac mostly opens T2 but sometimes T1. A link
  that does not carry a whole fraction of a packet per interval, or whose MTU cannot hold
  that part, leaves the uplink silent, with `voice_fail=voice_init/msbc_link` and the link
  in `fail_link`.
- The hands-free audio gateway role shares the voice setting code that was changed in the
  fork; it is neither built nor run here.
- If the Mac closes only the hands-free connection and keeps the ACL link, nothing opens
  the hands-free connection again until the ACL link ends. Read from the code, not tried
  on the board.

## Back to another firmware

Remove the pairing on both sides before flashing another firmware, the board first:
`forget` on the board (or an erase of the flash), then `blueutil --unpair` on the Mac.

## License

Apache License 2.0, see [LICENSE](LICENSE). Attributions in [NOTICE](NOTICE).
