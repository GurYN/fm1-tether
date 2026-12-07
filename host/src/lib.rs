//! The host side of the TETHER Terminal's protocol (fm1-tether/app/app.c has the device's):
//! `F0 7D 54 cmd seq pack7(body) F7`, the screen as rectangles in fm1-base's mirror pixel code,
//! the lights, the focus; the FM-1 answers each frame with `F0 7D 54 41 seq status F7`.

pub const W: usize = 240;
pub const H: usize = 240;
pub const CMD_RECT: u8 = 0x01;
pub const CMD_LIGHTS: u8 = 0x02;
pub const CMD_FOCUS: u8 = 0x03;
/// The Terminal sends one heartbeat (CC 28 on the panel's channel) through the host.
pub const CMD_PING: u8 = 0x04;
/// A focus frame's body: none, the same instance still, another instance (the Terminal sends its
/// MASTER pot again).
pub const FOCUS_NONE: u8 = 0;
pub const FOCUS_SAME: u8 = 1;
pub const FOCUS_NEW: u8 = 2;
pub const CMD_ACK: u8 = 0x41;
/// The bytes between F0 and F7 the FM-1 takes (felucca-bsp's SysEx buffer holds one such frame).
pub const FRAME_MAX: usize = 640;
/// A frame's body at most: what 7-bit packing leaves of the frame after its 4-byte head.
pub const BODY_MAX: usize = (FRAME_MAX - 4) * 7 / 8;

pub fn pack7(data: &[u8]) -> Vec<u8> {
    let (mut out, mut acc, mut nb) = (Vec::with_capacity(data.len() * 8 / 7 + 1), 0u32, 0u32);
    for &b in data {
        acc |= (b as u32) << nb;
        nb += 8;
        while nb >= 7 {
            out.push((acc & 0x7f) as u8);
            acc >>= 7;
            nb -= 7;
        }
    }
    if nb > 0 {
        out.push((acc & 0x7f) as u8);
    }
    out
}

/// One whole frame, F0 to F7.
pub fn frame(cmd: u8, seq: u8, body: &[u8]) -> Vec<u8> {
    let mut f = vec![0xF0, 0x7D, 0x54, cmd, seq & 0x7f];
    f.extend(pack7(body));
    f.push(0xF7);
    debug_assert!(f.len() - 2 <= FRAME_MAX);
    f
}

/// The serial port's "who is there": the Terminal answers `SERIAL_HELLO_ANSWER`, then its version
/// and the frame's sum.
pub const CMD_HELLO: u8 = 0x05;
pub const SERIAL_HELLO_ANSWER: [u8; 6] = [0xA5, 0x5A, CMD_ACK, 2, 0, b'T'];

/// One frame for the Terminal's USB serial port: A5 5A cmd len16 body sum. Nothing answers it but
/// a hello: USB holds the sender back while the Terminal draws.
pub fn serial_frame(cmd: u8, body: &[u8]) -> Vec<u8> {
    let mut f = vec![0xA5, 0x5A, cmd, body.len() as u8, (body.len() >> 8) as u8];
    f.extend(body);
    f.push(!body.iter().fold(0u8, |s, &b| s.wrapping_add(b)));
    f
}

/// The FM-1's answer: (seq, status), if `msg` is one.
pub fn parse_ack(msg: &[u8]) -> Option<(u8, u8)> {
    match msg {
        [0xF0, 0x7D, 0x54, CMD_ACK, seq, status, 0xF7] => Some((*seq, *status)),
        _ => None,
    }
}

pub fn lights_body(buttons: u16, keys: u32) -> Vec<u8> {
    let mut b = buttons.to_le_bytes().to_vec();
    b.extend(keys.to_le_bytes());
    b
}

/// A LED's level, as the fraction of time it is driven. The panel is scanned: one fully lit is
/// driven about 1/11 of the time.
pub const LED_FULL: f32 = 0.09;

/// The lights at the Terminal's four levels: lit, the middle one (~12 % of lit), dim, off; the dim
/// ones share one brightness, their mean. `buttons` are in fm1-base's order (bit B_*, then PLAY's
/// second, green LED), `keys` the 27 keys.
pub fn levels_body(buttons: &[f32; 15], keys: &[f32; 27]) -> Vec<u8> {
    let (mut b, mut k) = ([0u16; 3], [0u32; 3]);
    let (mut dim_sum, mut dim_n) = (0.0f32, 0);
    let mut class = |f: f32| -> Option<usize> {
        let r = f / LED_FULL;
        if r >= 0.5 {
            Some(0)
        } else if r >= 0.07 {
            Some(1)
        } else if r >= 0.004 {
            dim_sum += r;
            dim_n += 1;
            Some(2)
        } else {
            None
        }
    };
    for (i, &f) in buttons.iter().enumerate() {
        if let Some(c) = class(f) {
            b[c] |= 1 << i;
        }
    }
    for (i, &f) in keys.iter().enumerate() {
        if let Some(c) = class(f) {
            k[c] |= 1 << i;
        }
    }
    // the dim ones' pulse: their mean share of a lit LED's 95 us, in steps of 250 ns (a level that
    // wavers a little is the same one)
    let ns = if dim_n > 0 { ((dim_sum / dim_n as f32 * 95_000.0 / 250.0).round() * 250.0).clamp(500.0, 4000.0) as u16 } else { 0 };
    let mut out = Vec::with_capacity(20);
    for c in 0..3 {
        out.extend(b[c].to_le_bytes());
        out.extend(k[c].to_le_bytes());
    }
    out.extend(ns.to_le_bytes());
    out
}

fn hash(c: u16) -> usize {
    (((c as u32).wrapping_mul(40503)) >> 10 & 63) as usize
}

#[derive(Clone)]
struct Coder {
    col: u16,
    cache: [u16; 64],
}

impl Coder {
    fn new() -> Coder {
        Coder { col: 0, cache: [0; 64] }
    }
    /// One row's pixels, appended to `out`.
    fn row(&mut self, px: &[u16], out: &mut Vec<u8>) {
        let mut i = 0;
        while i < px.len() {
            let c = px[i];
            let mut run = 1;
            while i + run < px.len() && px[i + run] == c {
                run += 1;
            }
            i += run;
            let mut left = run;
            if c != self.col {
                let h = hash(c);
                if self.cache[h] == c {
                    out.push(0x80 | h as u8);
                    left -= 1;
                } else {
                    self.cache[h] = c;
                    let n = left.min(64);
                    out.extend([0xC0 | (n - 1) as u8, (c >> 8) as u8, c as u8]);
                    left -= n;
                }
                self.col = c;
            }
            while left > 0 {
                let n = left.min(128);
                out.push((n - 1) as u8);
                left -= n;
            }
        }
    }
}

/// The rect frames' bodies (x, y, w, h, the pixel code) for the w x h rectangle at (x, y) of the
/// 240 x 240 picture `fb` (RGB565): cut between rows where a frame is full, within a row when one
/// row's code alone doesn't fit.
pub fn rect_bodies(fb: &[u16], x: usize, y: usize, w: usize, h: usize) -> Vec<Vec<u8>> {
    let mut out = Vec::new();
    if w == 0 || h == 0 {
        return out;
    }
    let room = BODY_MAX - 4;
    let row = |r: usize| &fb[(y + r) * W + x..(y + r) * W + x + w];
    let mut r = 0;
    while r < h {
        let (mut coder, mut code, mut rows) = (Coder::new(), Vec::new(), 0);
        while r + rows < h {
            let (mut c2, mut more) = (coder.clone(), Vec::new());
            c2.row(row(r + rows), &mut more);
            if code.len() + more.len() > room {
                break;
            }
            code.extend(more);
            coder = c2;
            rows += 1;
        }
        if rows == 0 {
            // one row whose code doesn't fit a frame: its two halves, each a rectangle of its own
            let half = w / 2;
            out.extend(rect_bodies(fb, x, y + r, half, 1));
            out.extend(rect_bodies(fb, x + half, y + r, w - half, 1));
            r += 1;
            continue;
        }
        let mut body = vec![x as u8, (y + r) as u8, w as u8, rows as u8];
        body.extend(code);
        out.push(body);
        r += rows;
    }
    out
}

/// What changed between two pictures, as rectangles (x, y, w, h): the changed rows in groups (rows
/// apart by `gap` unchanged ones or fewer go together), each as wide as its changes.
pub fn changed_rects(old: &[u16], new: &[u16], gap: usize) -> Vec<(usize, usize, usize, usize)> {
    let mut out: Vec<(usize, usize, usize, usize)> = Vec::new();
    let mut cur: Option<(usize, usize, usize, usize)> = None; // x0, x1, y0, y1 (inclusive)
    for y in 0..H {
        let (a, b) = (&old[y * W..(y + 1) * W], &new[y * W..(y + 1) * W]);
        let Some(x0) = (0..W).find(|&x| a[x] != b[x]) else { continue };
        let x1 = (0..W).rev().find(|&x| a[x] != b[x]).unwrap();
        cur = match cur {
            Some((cx0, cx1, cy0, cy1)) if y - cy1 <= gap + 1 => Some((cx0.min(x0), cx1.max(x1), cy0, y)),
            Some((cx0, cx1, cy0, cy1)) => {
                out.push((cx0, cy0, cx1 - cx0 + 1, cy1 - cy0 + 1));
                Some((x0, x1, y, y))
            }
            None => Some((x0, x1, y, y)),
        };
    }
    if let Some((cx0, cx1, cy0, cy1)) = cur {
        out.push((cx0, cy0, cx1 - cx0 + 1, cy1 - cy0 + 1));
    }
    out
}

/// A binary PPM (P6, 240 x 240, 255) as RGB565.
pub fn load_ppm(path: &std::path::Path) -> Result<Vec<u16>, String> {
    let d = std::fs::read(path).map_err(|e| format!("{}: {e}", path.display()))?;
    let mut pos = 0;
    let mut fields = Vec::new();
    while fields.len() < 4 {
        while pos < d.len() && d[pos].is_ascii_whitespace() {
            pos += 1;
        }
        let s = pos;
        while pos < d.len() && !d[pos].is_ascii_whitespace() {
            pos += 1;
        }
        fields.push(String::from_utf8_lossy(&d[s..pos]).into_owned());
    }
    pos += 1;
    if fields != ["P6", "240", "240", "255"] || d.len() < pos + W * H * 3 {
        return Err(format!("{}: not a 240 x 240 P6 picture", path.display()));
    }
    Ok(d[pos..pos + W * H * 3]
        .chunks(3)
        .map(|p| ((p[0] as u16 >> 3) << 11) | ((p[1] as u16 >> 2) << 5) | (p[2] as u16 >> 3))
        .collect())
}

/// The device's decoder, in Rust: a rect body drawn into `fb`. For the tests and for checking.
pub fn draw_rect_body(fb: &mut [u16], body: &[u8]) -> bool {
    if body.len() < 4 {
        return false;
    }
    let (x, y, w, h) = (body[0] as usize, body[1] as usize, body[2] as usize, body[3] as usize);
    if w == 0 || h == 0 || x + w > W || y + h > H {
        return false;
    }
    let (mut col, mut cache, mut done, mut i, total) = (0u16, [0u16; 64], 0, 4, w * h);
    while i < body.len() && done < total {
        let c = body[i];
        i += 1;
        let run = if c & 0x80 == 0 {
            c as usize + 1
        } else if c & 0x40 == 0 {
            col = cache[(c & 63) as usize];
            1
        } else {
            if i + 2 > body.len() {
                break;
            }
            col = (body[i] as u16) << 8 | body[i + 1] as u16;
            i += 2;
            cache[hash(col)] = col;
            (c & 63) as usize + 1
        };
        for _ in 0..run.min(total - done) {
            fb[(y + done / w) * W + x + done % w] = col;
            done += 1;
        }
    }
    done == total
}

#[cfg(test)]
mod tests {
    use super::*;

    fn noise(seed: u32) -> Vec<u16> {
        let mut s = seed;
        (0..W * H)
            .map(|_| {
                s = s.wrapping_mul(1664525).wrapping_add(1013904223);
                (s >> 16) as u16
            })
            .collect()
    }

    fn roundtrip(fb: &[u16]) {
        let mut got = vec![0x1234u16; W * H];
        for b in rect_bodies(fb, 0, 0, W, H) {
            assert!(b.len() <= BODY_MAX);
            assert!(frame(CMD_RECT, 0, &b).len() - 2 <= FRAME_MAX);
            assert!(draw_rect_body(&mut got, &b));
        }
        assert!(got == fb);
    }

    #[test]
    fn a_flat_picture_and_noise_come_back_the_same() {
        roundtrip(&vec![0u16; W * H]);
        roundtrip(&vec![0xF800u16; W * H]);
        roundtrip(&noise(1)); // every pixel a new colour: rows cut in two
        let mut ui: Vec<u16> = vec![0; W * H];
        for y in 40..90 {
            for x in 10..200 {
                ui[y * W + x] = if (x / 7 + y / 5) % 3 == 0 { 0xFFFF } else { 0x07E0 };
            }
        }
        roundtrip(&ui);
    }

    #[test]
    fn only_what_changed_is_sent() {
        let a = vec![0u16; W * H];
        let mut b = a.clone();
        b[10 * W + 20] = 1;
        b[12 * W + 30] = 2;
        b[200 * W + 5] = 3;
        assert_eq!(changed_rects(&a, &b, 4), vec![(20, 10, 11, 3), (5, 200, 1, 1)]);
        assert!(changed_rects(&a, &a, 4).is_empty());
    }

    #[test]
    fn the_lights_have_four_levels() {
        let (mut b, mut k) = ([0.0f32; 15], [0.0f32; 27]);
        b[0] = 0.09; // lit
        b[10] = 0.011; // the middle level
        k[0] = 0.0031; // dim: 3.4 % of lit, 3250 ns
        k[26] = 0.0001; // off
        assert_eq!(levels_body(&b, &k), [1, 0, 0, 0, 0, 0, 0, 4, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0xB2, 0x0C]);
    }

    #[test]
    fn a_serial_frame_carries_its_length_and_sum() {
        assert_eq!(serial_frame(CMD_FOCUS, &[2]), [0xA5, 0x5A, 3, 1, 0, 2, 0xFD]);
        assert_eq!(serial_frame(CMD_PING, &[]), [0xA5, 0x5A, 4, 0, 0, 0xFF]);
    }

    #[test]
    fn pack7_is_the_update_protocols() {
        assert_eq!(pack7(&[0xFF]), vec![0x7F, 0x01]);
        assert_eq!(pack7(&[0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07]).len(), 8);
    }
}
