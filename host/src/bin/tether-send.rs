//! Pictures to the TETHER Terminal's screen, and how fast they get there.
//!
//!   tether-send DIR [--port NAME] [--loops N] [--full]     the P6 pictures of DIR in name order, each as what
//!                                                          changed since the one before (--full: each one whole)
//!   tether-send --hex DIR                                  the first picture's first frames as "sysex" lines for
//!                                                          fm1-base's simulator, no FM-1
use std::sync::mpsc;
use std::time::{Duration, Instant};
use tether_host::*;

fn hex(f: &[u8]) -> String {
    f.iter().map(|b| format!("{b:02X}")).collect::<Vec<_>>().join(" ")
}

struct Link {
    out: midir::MidiOutputConnection,
    _inp: midir::MidiInputConnection<()>,
    acks: mpsc::Receiver<()>,
    seq: u8,
    wire: usize,
    frames: usize,
    retries: usize,
}

impl Link {
    fn open(want: &str) -> Result<Link, String> {
        let out = midir::MidiOutput::new("tether-send").map_err(|e| e.to_string())?;
        let mut inp = midir::MidiInput::new("tether-send").map_err(|e| e.to_string())?;
        inp.ignore(midir::Ignore::None);
        let names = |v: Vec<String>| if v.is_empty() { "none".into() } else { v.join(", ") };
        let op = out.ports().into_iter().find(|p| out.port_name(p).is_ok_and(|n| n.contains(want))).ok_or_else(|| {
            format!("no MIDI output named like \"{want}\" (there: {})",
                    names(out.ports().iter().filter_map(|p| out.port_name(p).ok()).collect()))
        })?;
        let ip = inp.ports().into_iter().find(|p| inp.port_name(p).is_ok_and(|n| n.contains(want)))
            .ok_or_else(|| format!("no MIDI input named like \"{want}\""))?;
        let (tx, acks) = mpsc::channel();
        let _inp = inp
            .connect(&ip, "tether-send-in", move |_, msg, _| {
                // the Terminal's answer: one Active Sensing byte
                if msg.contains(&0xFE) {
                    let _ = tx.send(());
                }
            }, ())
            .map_err(|e| e.to_string())?;
        let out = out.connect(&op, "tether-send-out").map_err(|e| e.to_string())?;
        Ok(Link { out, _inp, acks, seq: 0, wire: 0, frames: 0, retries: 0 })
    }

    /// One frame, and the FM-1's answer to it.
    fn send(&mut self, cmd: u8, body: &[u8]) -> Result<(), String> {
        self.seq = (self.seq + 1) & 0x7f;
        let f = frame(cmd, self.seq, body);
        for attempt in 0..4 {
            if attempt > 0 {
                self.retries += 1;
            }
            while self.acks.try_recv().is_ok() {}
            self.out.send(&f).map_err(|e| e.to_string())?;
            self.wire += f.len();
            if self.acks.recv_timeout(Duration::from_millis(400)).is_ok() {
                self.frames += 1;
                return Ok(());
            }
        }
        Err("the FM-1 does not answer (is the TETHER Terminal 1 installed?)".into())
    }
}

fn pct(v: &mut [f64], p: f64) -> f64 {
    v.sort_by(|a, b| a.partial_cmp(b).unwrap());
    v[((v.len() - 1) as f64 * p).round() as usize]
}

fn run() -> Result<(), String> {
    let mut args = std::env::args().skip(1);
    let (mut dir, mut port, mut loops, mut full, mut as_hex) = (None, "TETHER".to_string(), 1usize, false, false);
    while let Some(a) = args.next() {
        match a.as_str() {
            "--port" => port = args.next().ok_or("--port NAME")?,
            "--loops" => loops = args.next().and_then(|s| s.parse().ok()).ok_or("--loops N")?,
            "--full" => full = true,
            "--hex" => as_hex = true,
            _ => dir = Some(a),
        }
    }
    let dir = dir.ok_or("usage: tether-send DIR [--port NAME] [--loops N] [--full] | --hex DIR")?;
    let mut files: Vec<_> = std::fs::read_dir(&dir).map_err(|e| format!("{dir}: {e}"))?
        .filter_map(|e| e.ok().map(|e| e.path()))
        .filter(|p| p.extension().is_some_and(|x| x == "ppm"))
        .collect();
    files.sort();
    if files.is_empty() {
        return Err(format!("{dir}: no .ppm picture"));
    }
    if as_hex {
        let fb = load_ppm(&files[0])?;
        println!("sysex {}", hex(&frame(CMD_FOCUS, 1, &[1])));
        for (i, b) in rect_bodies(&fb, 0, 0, W, H).iter().enumerate() {
            println!("sysex {}", hex(&frame(CMD_RECT, (i + 2) as u8, b)));
        }
        return Ok(());
    }
    let pics: Vec<Vec<u16>> = files.iter().map(|f| load_ppm(f)).collect::<Result<_, _>>()?;
    let mut link = Link::open(&port)?;
    link.send(CMD_FOCUS, &[1])?;
    let mut shown = vec![0xFFFFu16; W * H]; // (not what the screen shows: the first picture goes whole)
    let (mut times, mut sizes, mut whole) = (Vec::new(), Vec::new(), Vec::new());
    let t_all = Instant::now();
    for l in 0..loops {
        for (i, pic) in pics.iter().enumerate() {
            let first = l == 0 && i == 0;
            let rects = if full || first { vec![(0, 0, W, H)] } else { changed_rects(&shown, pic, 4) };
            if rects.is_empty() {
                continue;
            }
            let (t0, w0) = (Instant::now(), link.wire);
            for (x, y, w, h) in rects {
                for b in rect_bodies(pic, x, y, w, h) {
                    link.send(CMD_RECT, &b)?;
                }
            }
            let ms = t0.elapsed().as_secs_f64() * 1000.0;
            if full || first {
                whole.push(ms);
            }
            times.push(ms);
            sizes.push((link.wire - w0) as f64);
            shown.copy_from_slice(pic);
            // the lights: one key lit, moving
            link.send(CMD_LIGHTS, &lights_body(1 << (i % 14), 1 << (i % 27)))?;
        }
    }
    let secs = t_all.elapsed().as_secs_f64();
    link.send(CMD_FOCUS, &[0])?;
    let n = times.len();
    println!("pictures sent     {n} in {secs:.1} s: {:.1} per second", n as f64 / secs);
    println!("bytes on the wire {} ({:.1} kB/s), {} frames, {} sent again", link.wire, link.wire as f64 / secs / 1000.0, link.frames, link.retries);
    println!("one update        median {:.1} ms, 90% under {:.1} ms, the longest {:.1} ms",
             pct(&mut times, 0.5), pct(&mut times, 0.9), pct(&mut times, 1.0));
    println!("its size          median {:.0} B, 90% under {:.0} B", pct(&mut sizes, 0.5), pct(&mut sizes, 0.9));
    if !whole.is_empty() {
        println!("a whole screen    median {:.0} ms ({} of them)", pct(&mut whole, 0.5), whole.len());
    }
    Ok(())
}

fn main() {
    if let Err(e) = run() {
        eprintln!("tether-send: {e}");
        std::process::exit(1);
    }
}
