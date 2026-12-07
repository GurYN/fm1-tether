# TETHER

TETHER makes the M-VAVE FM-1 the panel, the screen and the lights of FM-1
firmwares that run on a computer, in the [fm1-emu](https://github.com/joakimeriksson/fm1-emu)
plugin. The aim: one FM-1 on the desk, one firmware per DAW track, and the
hardware behaves as if the firmware of the selected track were installed in it.

The sound comes out of the computer. The FM-1 is the terminal.

**Status: work in progress.** It works in Logic Pro on macOS with a real FM-1.
The package identity (`id_prefix` in `app/fm1.toml`) is a placeholder, and
nothing here is released.

## What is here

| Folder | What it is |
|---|---|
| `app/` | The TETHER Terminal, a firmware for the FM-1 built on [fm1-base](https://github.com/charlesvestal/fm1-ctl) |
| `host/` | `tether-host`, the Rust side of the protocol, and `tether-send`, a tool that plays pictures to a real FM-1 |
| `profiles/` | Controller profiles for the fm1-emu plugin |

The bridge that sends the plugin's screen and lights to the FM-1 is in fm1-emu
itself (`crates/fm1-plugin/src/tether.rs`, on the `tether-probe` branch for now).

## How it works

```
 FM-1 (TETHER Terminal)                         computer
 ┌────────────────────┐   USB MIDI, channel 16   ┌─────┐   selected track   ┌──────────────────┐
 │ keys, buttons,     │ ───────────────────────► │ DAW │ ─────────────────► │ fm1-emu instance │
 │ encoders, MASTER   │                          └─────┘                    │ (a firmware)     │
 │                    │   SysEx frames, straight to the FM-1                │                  │
 │ screen, lights     │ ◄────────────────────────────────────────────────── │ bridge           │
 └────────────────────┘                                                     └──────────────────┘
```

- **The panel goes through the DAW.** Every control leaves the FM-1 as a note or
  a controller on MIDI channel 16. The DAW routes it to the selected track like
  any keyboard's, so the instance on that track gets the panel.
- **The screen and the lights do not.** The plugin opens the FM-1's MIDI port
  itself and sends the screen as changed rectangles and the lights in four
  levels.
- **The focus follows the track.** The bridge sends a numbered ping to the FM-1;
  the Terminal answers with a heartbeat that travels through the DAW. Only the
  instance on the selected track receives the number, and that instance owns the
  screen. With no instance listening, the FM-1 shows its waiting page.
- **MASTER acts by pickup.** It is the one absolute pot: after a track change it
  does nothing until it reaches the level that track had.

## Build and flash the Terminal

It needs a checkout of fm1-ctl beside this one, with its toolchain set up
(`base/tools/setup_toolchain.sh`):

```
projects/
  fm1-ctl/
  fm1-tether/
```

```sh
./build.sh            # app/build/tether.fwsc, to flash with M-Flasher
./build.sh --host     # the simulator: app/build/host/tether_host
app/build/host/tether_host app/tests/basic.txt app/build/host
app/build/host/tether_host app/tests/screen.txt app/build/host
```

Set `BASE` to use an fm1-base somewhere else: `BASE=/path/to/fm1-ctl/base ./build.sh`.

## Use it with fm1-emu

1. Flash `app/build/tether.fwsc` to the FM-1. Its screen shows `TERMINAL 7`.
2. Build and install the plugin from the `tether-probe` branch of fm1-emu
   (`tools/build_plugin.sh`).
3. Copy `profiles/tether-terminal.json` to
   `~/Library/Application Support/fm1-emu/controllers/`.
4. In the DAW, put the plugin on a track, load a firmware in it and choose the
   controller profile **TETHER Terminal**.
5. Select the track. The FM-1's screen becomes the firmware's.

In Logic Pro, leave input monitoring off on the tracks that are not selected:
with it on, a track takes the panel without having the screen.

## The protocol

The full description is the comment at the top of `app/app.c`. In short:

**FM-1 to the DAW**, MIDI channel 16:

| Control | Message |
|---|---|
| 27 keys | notes 53 to 79, with velocity |
| 14 buttons | notes 96 to 109: FX, SEL, ENV, LFO, EDIT, GLO, HOME, SAVE, ARP, SEQ, PLAY, REC, OCT−, OCT+ |
| 7 encoders | CC 20 to 26, relative (two's complement): SELECT, ALGORITHM, PRESETS, KNOB 1 to 4 |
| MASTER | CC 27, absolute |
| Heartbeat | CC 28 then CC 29: the 14-bit number of the ping it answers |

**Computer to the FM-1**, SysEx `F0 7D 54 cmd seq pack7(body) F7`:

| cmd | Frame | Body |
|---|---|---|
| 01 | rect | x, y, w, h, then the pixels in fm1-base's mirror code |
| 02 | lights | lit, middle and dim buttons and keys, and the dim pulse |
| 03 | focus | 0 none, 1 the same instance, 2 another instance |
| 04 | ping | a number's high and low 7 bits |

The FM-1 answers each frame with one Active Sensing byte (`FE`) once it is
drawn. It is not a SysEx on purpose: a DAW records every SysEx the FM-1 sends
into the track, and none records Active Sensing.

The same frames are accepted on the FM-1's USB serial port
(`A5 5A cmd len16 body sum`). A sandboxed plugin host such as Logic's cannot
open that port, so the plugin falls back to MIDI there.

## Measured on a real FM-1

| | |
|---|---|
| A partial screen update | 6 ms median, 90 % under 26 ms |
| A full screen | 146 ms, about 7 a second |
| Sustained rate | 74 KB/s |

## Known limits

- While the DAW plays, the heartbeat is sent only when the panel is touched, at
  most once a second: a recorded take holds a few CC 28/29 pairs beside the
  notes, and a track change shows on the FM-1 at the first gesture.
- One process at a time: two DAWs, or a DAW and the standalone app, would both
  claim the FM-1.
- Tested in Logic Pro only.

## Licence

The firmware (`app/`) is MPL-2.0, as fm1-base. The host crate (`host/`) is MIT.

Built on fm1-base and felucca-bsp, from Felucca by Leo Kuroshita (Hügelton
Instruments).
