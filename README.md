# TETHER

TETHER makes the M-VAVE FM-1 the panel, the screen and the lights of FM-1
firmwares that run on a computer, in the **FM-1 Tether** plugin of
[fm1-emu-tether](https://github.com/GurYN/fm1-emu-tether), a fork of Joakim
Eriksson's [fm1-emu](https://github.com/joakimeriksson/fm1-emu). The aim: one
FM-1 on the desk, one firmware per DAW track, and the hardware behaves as if
the firmware of the selected track were installed in it.

The sound comes out of the computer. The FM-1 is the terminal.

![The FM-1 Tether plugin: the panel in the FM-1's own proportions, the firmware browser beside it](docs/img/plugin-window.png)

*The plugin's window: the panel in the FM-1's own proportions and colours, and the firmware browser beside it. The firmware that runs is bgirl-fm1 by Doug Smith.*

The two halves go together:

| Repository | What it holds | Runs |
|---|---|---|
| **fm1-tether** (this one) | the TETHER Terminal firmware, the protocol and its Rust crate | in the FM-1 |
| [**fm1-emu-tether**](https://github.com/GurYN/fm1-emu-tether) | the FM-1 Tether plugin (AU, VST3, CLAP, application), with the bridge to the FM-1 and the firmware browser | on the computer |

**Status: work in progress.** It works in Logic Pro on macOS with a real FM-1.
The package identity (`id_prefix` in `app/fm1.toml`) is a placeholder, and
nothing here is released.

<img src="docs/img/terminal-waiting.png" width="360" alt="The TETHER Terminal's own page on the FM-1's screen: waiting, no instance has the focus">

*The Terminal's own page on the FM-1's screen, while no instance of the plugin has it: its version,
that it waits, and the last control it sent. Once a track with the plugin is selected, the screen
is the firmware's.*

## What is here

| Folder | What it is |
|---|---|
| `app/` | The TETHER Terminal, a firmware for the FM-1 built on [fm1-base](https://github.com/charlesvestal/fm1-ctl) |
| `host/` | `tether-host`, the Rust side of the protocol, and `tether-send`, a tool that plays pictures to a real FM-1 |
| `profiles/` | Controller profiles for the plugin |

The bridge that sends the plugin's screen and lights to the FM-1 is in
fm1-emu-tether ([`crates/fm1-plugin/src/tether.rs`](https://github.com/GurYN/fm1-emu-tether/blob/main/crates/fm1-plugin/src/tether.rs)),
which takes the `host/` crate from a
checkout of this repository beside it.

## How it works

```
 FM-1 (TETHER Terminal)                         computer
 ┌────────────────────┐   USB MIDI, channel 16   ┌─────┐   selected track   ┌──────────────────┐
 │ keys, buttons,     │ ───────────────────────► │ DAW │ ─────────────────► │ FM-1 Tether      │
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

## Use it with the plugin

1. Flash `app/build/tether.fwsc` to the FM-1. Its screen shows `TERMINAL 0.1.0`.
2. Clone [fm1-emu-tether](https://github.com/GurYN/fm1-emu-tether) beside this
   repository, then build and install the plugin
   (`tools/build_plugin.sh`; its
   [README](https://github.com/GurYN/fm1-emu-tether/blob/main/crates/fm1-plugin/README.md)
   has what it needs):

   ```
   projects/
     fm1-ctl/
     fm1-emu-tether/
     fm1-tether/
   ```
3. Copy `profiles/tether-terminal.json` to
   `~/Library/Application Support/fm1-emu/controllers/`.
4. In the DAW, put **FM-1 Tether** on a track and choose the controller profile
   **TETHER Terminal** in it.
5. Select the track. The FM-1 shows the firmware browser: SELECT turns through
   the list, PLAY fetches and loads a firmware, and the FM-1's screen becomes
   the firmware's. OCT− and HOME together bring the browser back.

![The firmware browser on the FM-1's screen: the list, finding a word, a firmware's screen](docs/img/fm1-pages.png)

*The browser on the FM-1's own screen: the list, finding a word with the keys, and a firmware's screen before it is loaded (ABYSS by Tentacle). EDIT finds, REC shows the screen, PLAY loads.*

The plugin installs beside the original **FM-1** plugin of fm1-emu, which does
not know the Terminal.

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

The firmware (`app/`) is MPL-2.0, as fm1-base ([LICENSE](LICENSE)). The host crate (`host/`) and the
controller profile (`profiles/`) are MIT ([host/LICENSE](host/LICENSE)).

## Credits

- [fm1-emu](https://github.com/joakimeriksson/fm1-emu) by Joakim Eriksson (MIT):
  the FM-1 emulator and its plugin. TETHER's computer half,
  [fm1-emu-tether](https://github.com/GurYN/fm1-emu-tether), is a fork of it.
- [fm1-base](https://github.com/charlesvestal/fm1-ctl) (MPL-2.0), from fm1-ctl:
  the firmware base the Terminal is built on.
- felucca-bsp, from Felucca by Leo Kuroshita (Hügelton Instruments): the
  hardware layer under fm1-base.
- [The Firmware Hub](https://thefirmwarehub.com/) by zvenson (CC BY 4.0): the
  list of community firmwares the plugin's browser follows, through the list
  fm1-emu publishes.
- Every firmware author, for publishing their work.
