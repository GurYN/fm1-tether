# tether-host

The computer's side of the TETHER Terminal's protocol: it turns a screen
(240 × 240, RGB565) and a set of LED levels into the frames the FM-1 draws.
The FM-1 Tether plugin of
[fm1-emu-tether](https://github.com/GurYN/fm1-emu-tether) (a fork of Joakim Eriksson's
[fm1-emu](https://github.com/joakimeriksson/fm1-emu)) uses it; `tether-send` uses it to test a real FM-1 without a
plugin.

## The library

| Function | What it gives |
|---|---|
| `changed_rects` | the rectangles that differ between two screens |
| `rect_bodies` | a rectangle as one or more frame bodies, in fm1-base's mirror code |
| `levels_body` | the lights frame from LED levels (lit, middle, dim, off) |
| `lights_body` | the lights frame from plain on/off masks |
| `frame` | a body as a SysEx frame, `F0 7D 54 cmd seq pack7(body) F7` |
| `serial_frame` | the same body for the USB serial port |
| `parse_ack` | the FM-1's answer to a frame |
| `load_ppm` | a binary PPM (P6) picture as a screen |

```sh
cargo test
```

## tether-send

Plays the PPM pictures of a folder to the FM-1, in name order, and prints how
long each took.

```sh
cargo run --release --bin tether-send -- DIR --port "FM-1"            # each picture as what changed
cargo run --release --bin tether-send -- DIR --port "FM-1" --full     # each picture whole
cargo run --release --bin tether-send -- DIR --port "FM-1" --loops 10
cargo run --release --bin tether-send -- --hex DIR                    # frames as lines for fm1-base's simulator
```

`--port` takes a part of the MIDI port's name. macOS may keep the name the FM-1
had with an earlier firmware, so `"FM-1"` is the safe choice.

## Licence

MIT.
