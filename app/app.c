/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Charles Vestal (fm1-base's template, which this file starts from)
 * Copyright (C) 2026 Vincent Cibelli */
/* TETHER Terminal (its protocol: version 7, the number its hello gives): the panel out, the screen and the lights in.
 *
 * The panel, to the DAW. Every control goes out over USB-MIDI as it is, on one channel (the "panel" channel, 16), as
 * notes and controllers only: no SysEx (Ableton Live does not pass it to plugins) and not CC 7 or 10 (Logic keeps
 * them). A DAW routes the channel to the selected or armed track like any controller's, so the fm1-emu instance on
 * that track gets the panel.
 *
 *   the 27 keys        note 53 + k (F3 .. G5, k = 0 .. 26), note on with the key's velocity, note off
 *   the 14 buttons     note 96 + b (b = plat.h B_*: FX SEL ENV LFO EDIT GLO HOME SAVE ARP SEQ PLAY REC OCT- OCT+),
 *                      note on 127 when pressed, note off when released
 *   the 7 encoders     CC 20 + e (e = plat.h EN_*: SELECT ALGORITHM PRESETS KNOB1 KNOB2 KNOB3 KNOB4), relative, two's
 *                      complement: 1 .. 63 clockwise detents, 127 .. 65 anticlockwise
 *   MASTER             CC 27, absolute, 0 .. 127
 *   the heartbeat      CC 28 then CC 29, for each ping frame from the host (below), with the number the frame
 *                      carries: the instance on the track the DAW routes the panel to gets the host's number
 *                      and learns it has the focus with nothing touched. (A DAW records the heartbeat with
 *                      the track and plays it back: an old number gives no focus)
 *
 * The octave buttons are sent, not applied: the keys always send the same 27 notes, and the emulated firmware does the
 * rest.
 *
 * The screen and the lights, from the host, straight to the FM-1 (not through the DAW), in SysEx frames of its own:
 *
 *   F0 7D 54 cmd seq pack7(body) F7        7D: the non-commercial ID; 54: "T"; seq: 0 .. 127, the host's count;
 *                                          pack7: 8-bit bytes as 7-bit ones, low bits first (as fm1-base's update)
 *   host -> FM-1   cmd 01 rect    body: x, y, w, h (1 .. 240), then the pixels of the w x h rectangle row by row in
 *                                 fm1-base's mirror code (below). A rectangle whose code does not fit a frame (640
 *                                 bytes between F0 and F7) is sent as several, cut between rows or within one
 *                  cmd 02 lights  body: the lit buttons u16 (bit B_*), the lit keys u32 (bit k), little-endian;
 *                                 then, if there: the same pair for those at the middle level (~12 % of lit) and
 *                                 for the dim ones, and the dim ones' pulse u16 in ns (500 .. 4000; a lit LED
 *                                 is lit ~95,000 a scan frame)
 *                  cmd 03 focus   body: 1 an instance has the focus (the screen is its own from now on), 2 another
 *                                 instance has it now (the same, and MASTER is sent again: the pot is this
 *                                 instance's from here), 0 none (the waiting page again)
 *                  cmd 04 ping    body: a number's high and low 7 bits; one heartbeat goes out with it
 *   FM-1 -> host   FE (Active Sensing), one after each frame, once it is drawn: the host sends its next frame
 *                                 after it (the FM-1 keeps one frame at a time). Not a SysEx: a DAW records
 *                                 every SysEx the FM-1 sends with the track, and none records Active Sensing
 * The same frames come over the USB serial port (the way the host takes: a DAW records what the FM-1 sends as MIDI,
 * these answers too), as bytes:
 *
 *   A5 5A cmd len16 body sum     len16: the body's length, little-endian; sum: the complement of the body's bytes'
 *                                sum. Nothing is answered: USB holds the host back while the Terminal draws
 *   cmd 05 hello                 answered A5 5A 41 02 00 "T" version sum: the Terminal is there
 *
 * No frame for TT_TIMEOUT_MS: the waiting page again (the host sends a focus frame while it has nothing to draw).
 *
 * The pixel code (fm1-base device/mirror.c's; state per frame: the colour now 0x0000, a 64-entry cache all 0x0000):
 *   0nnnnnnn          n + 1 more pixels of the colour now (1..128)
 *   10iiiiii          the colour now = cache[i]; one pixel of it
 *   11nnnnnn hi lo    the colour now = hi << 8 | lo (RGB565), put in cache[TT_HASH(colour)]; n + 1 pixels of it (1..64)
 *
 * Part of the unity build (device/unity.c, host/plat_host.c), after the platform: gfx.c and lcd.c are in scope. */

#define PANEL_CH 15u                     /* channel 16 */
#define NOTE_KEY0 53u
#define NOTE_BTN0 96u
#define CC_ENC0 20u
#define CC_MASTER 27u
#define CC_HEART 28u

#define TT_ID0 0x7Du
#define TT_ID1 0x54u
#define TT_RECT 0x01u
#define TT_LIGHTS 0x02u
#define TT_FOCUS 0x03u
#define TT_PING 0x04u
#define TS_HELLO 0x05u
#define TS_M0 0xA5u
#define TS_M1 0x5Au
#define TT_ACK 0x41u
#define TT_BAND 16u                      /* rows decoded before they go to the screen */
#define TT_TIMEOUT_MS 5000u
#define TT_HASH(c) ((((uint32_t)(c)) * 40503u) >> 10 & 63u)

static const char *const BTN_NAME[NB] = {"FX", "SEL", "ENV", "LFO", "EDIT", "GLO", "HOME", "SAVE", "ARP", "SEQ",
                                         "PLAY", "REC", "OCT-", "OCT+"};
static const char *const ENC_NAME[NE] = {"SELECT", "ALGO", "PRESET", "K1", "K2", "K3", "K4"};

static struct {
    uint32_t keys, btn;                  /* held at the last input */
    uint8_t key_note_on[NKEYS];          /* a key's note on went out: its note off is owed */
    int32_t master;                      /* the last MASTER sent, 0 .. 127 (-1: none yet) */
    char last[2][24];                    /* the last message sent, in words */
    uint32_t sent;                       /* messages sent since boot */
    uint8_t redraw;
} ui;

static struct {
    uint8_t remote;                      /* an instance has the focus: the screen is the host's */
    uint8_t lights;                      /* the host sent the lights: they are its own too */
    uint32_t last_ms;                    /* the last frame from the host */
    uint32_t lit_btn, lit_keys, mid_btn, mid_keys, dim_btn, dim_keys, dim_ns;
    uint8_t lights_new;                  /* the lights changed: to the panel at the next input */
    uint32_t frames, bad;                /* frames taken, and those refused */
} tt;
static uint8_t tt_body[560];             /* a frame's body, unpacked (640 * 7 / 8) */
static uint16_t tt_px[240u * TT_BAND];   /* the rows being decoded, as lcd_blit takes them */

/* ---------------------------------------------------------------- audio --- */
void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    uint32_t i, pkt;
    int port;
    (void)master_q12;
    while (plat_midi_in(&pkt, &port))    /* notes and controllers in mean nothing here: the ring is emptied */
        ;
    for (i = 0; i < 2u * n; i++)
        lr[i] = 0;
}

void app_panic(void) {}
void app_init(void) {}

/* ----------------------------------------------------------------- text --- */
static void int_text(int32_t v, char *b)
{
    char t[12];
    int n = 0;
    uint32_t u = (uint32_t)(v < 0 ? -v : v);
    do
        t[n++] = (char)('0' + u % 10u);
    while ((u /= 10u) && n < 11);
    if (v < 0)
        *b++ = '-';
    while (n)
        *b++ = t[--n];
    *b = 0;
}

void app_say(const char *a, const char *b)
{
    uint32_t i;
    for (i = 0; i < 23u && a && a[i]; i++)
        ui.last[0][i] = a[i];
    ui.last[0][i] = 0;
    for (i = 0; i < 23u && b && b[i]; i++)
        ui.last[1][i] = b[i];
    ui.last[1][i] = 0;
    ui.redraw = 1;
}

/* ------------------------------------------------- the host's frames in --- */
static uint32_t tt_unpack7(const uint8_t *s, uint32_t n, uint8_t *out, uint32_t max)
{
    uint32_t acc = 0, nb = 0, d = 0, i;
    for (i = 0; i < n; i++) {
        acc |= (uint32_t)(s[i] & 0x7Fu) << nb;
        nb += 7u;
        if (nb >= 8u) {
            if (d >= max)
                return d;
            out[d++] = (uint8_t)acc;
            acc >>= 8;
            nb -= 8u;
        }
    }
    return d;
}

/* the answer to a SysEx frame: one Active Sensing byte (FE), "the next one". Not a SysEx of its own: a DAW hears
 * everything the FM-1 sends and records it with the track, but no DAW records Active Sensing */
static void tt_ack(void)
{
    plat_midi_send(0x0Fu | 0xFEu << 8, TO_USB);
}

/* a rect frame's body (x, y, w, h, the pixel code) to the screen, TT_BAND rows at a time: 0 = all of it drawn */
static int tt_rect(const uint8_t *b, uint32_t n)
{
    uint16_t cache[64];
    uint32_t x, y, w, h, i, total, done = 0, held = 0, row0 = 0, col = 0, run, k;
    if (n < 4u)
        return 1;
    x = b[0], y = b[1], w = b[2], h = b[3];
    if (!w || !h || x + w > 240u || y + h > 240u)
        return 1;
    for (i = 0; i < 64u; i++)
        cache[i] = 0;
    total = w * h;
    lcd_sync();                              /* the last blit may still read tt_px */
    for (i = 4u; i < n && done < total;) {
        uint32_t c = b[i++];
        if (!(c & 0x80u)) {
            run = c + 1u;
        } else if (!(c & 0x40u)) {
            col = cache[c & 63u];
            run = 1u;
        } else {
            if (i + 2u > n)
                break;
            col = (uint32_t)b[i] << 8 | b[i + 1u];
            i += 2u;
            cache[TT_HASH(col)] = (uint16_t)col;
            run = (c & 63u) + 1u;
        }
        if (run > total - done)
            run = total - done;
        for (k = 0; k < run; k++) {
            tt_px[held++] = swap16(col);
            if (held == w * TT_BAND) {       /* the band is full: to the screen, and wait until it is there */
                lcd_blit(x, y + row0, w, TT_BAND, tt_px);
                lcd_sync();
                row0 += TT_BAND;
                held = 0;
            }
        }
        done += run;
    }
    if (held / w)                            /* the whole rows left (a row cut short is not drawn) */
        lcd_blit(x, y + row0, w, held / w, tt_px);
    return done == total ? 0 : 1;
}

static void tt_local(void)                   /* the screen and the lights are the Terminal's own again */
{
    tt.remote = 0;
    tt.lights = 0;
    plat_lights_mid(0, 0);
    plat_dim_ns(0);
    ui.redraw = 1;
}

/* a frame from the host, its body in tt_body (d bytes): 0 done, 1 a bad body, 2 an unknown cmd */
static uint32_t tt_frame(uint32_t cmd, uint32_t d)
{
    uint32_t st = 0;
    if (cmd == TT_RECT) {
        tt.remote = 1;
        st = (uint32_t)tt_rect(tt_body, d);
    } else if (cmd == TT_LIGHTS && d >= 6u) {
        tt.lit_btn = tt_body[0] | (uint32_t)tt_body[1] << 8;
        tt.lit_keys = tt_body[2] | (uint32_t)tt_body[3] << 8 | (uint32_t)tt_body[4] << 16 | (uint32_t)tt_body[5] << 24;
        tt.mid_btn = tt.mid_keys = tt.dim_btn = tt.dim_keys = tt.dim_ns = 0;
        if (d >= 20u) {
            const uint8_t *b = tt_body + 6;
            tt.mid_btn = b[0] | (uint32_t)b[1] << 8;
            tt.mid_keys = b[2] | (uint32_t)b[3] << 8 | (uint32_t)b[4] << 16 | (uint32_t)b[5] << 24;
            tt.dim_btn = b[6] | (uint32_t)b[7] << 8;
            tt.dim_keys = b[8] | (uint32_t)b[9] << 8 | (uint32_t)b[10] << 16 | (uint32_t)b[11] << 24;
            tt.dim_ns = b[12] | (uint32_t)b[13] << 8;
        }
        tt.lights = 1;
        tt.lights_new = 1;
    } else if (cmd == TT_FOCUS && d >= 1u) {
        if (tt_body[0]) {
            tt.remote = 1;
            if (tt_body[0] == 2u)
                ui.master = -1;          /* another instance: the pot's position to it, at the next input */
        } else {
            tt_local();
        }
    } else if (cmd == TT_PING) {
        /* the heartbeat: the host's number back to it through the DAW, on two controllers */
        plat_midi_send(0x0Bu | (0xB0u | PANEL_CH) << 8 | CC_HEART << 16 | (d >= 2u ? tt_body[0] & 127u : 0u) << 24, TO_USB);
        if (d >= 2u)
            plat_midi_send(0x0Bu | (0xB0u | PANEL_CH) << 8 | (CC_HEART + 1u) << 16 | (tt_body[1] & 127u) << 24, TO_USB);
    } else {
        st = cmd == TT_RECT || cmd == TT_LIGHTS || cmd == TT_FOCUS ? 1u : 2u;
    }
    tt.frames++;
    if (st)
        tt.bad++;
    tt.last_ms = plat_ms();
    return st;
}

/* a SysEx frame from USB the platform did not take (p: the bytes between F0 and F7). Main loop */
int app_sysex(const uint8_t *p, uint32_t n)
{
    uint32_t d;
    if (n < 4u || p[0] != TT_ID0 || p[1] != TT_ID1)
        return 0;
    d = tt_unpack7(p + 4, n - 4u, tt_body, sizeof tt_body);
    tt_frame(p[2], d);
    tt_ack();
    return 1;
}

/* the host's frames from the USB serial port: the bytes as they come, a frame at a time to tt_frame. The port
 * holds the host back while the Terminal draws (felucca-bsp leaves a packet with the host while its ring is
 * full), so nothing is answered but the hello */
static struct {
    uint8_t st, cmd, sum;
    uint16_t len, got;
} sp;

static void serial_poll(void)
{
    int c;
    uint32_t budget = 1024u;             /* (a pass's worth: the panel is read between) */
    while (budget-- && (c = plat_console_read()) >= 0) {
        uint8_t b = (uint8_t)c;
        switch (sp.st) {
        case 0: sp.st = b == TS_M0 ? 1u : 0u; break;
        case 1: sp.st = b == TS_M1 ? 2u : b == TS_M0 ? 1u : 0u; break;
        case 2: sp.cmd = b; sp.st = 3; break;
        case 3: sp.len = b; sp.st = 4; break;
        case 4:
            sp.len |= (uint16_t)(b << 8);
            sp.got = 0;
            sp.sum = 0;
            sp.st = sp.len > sizeof tt_body ? 0u : sp.len ? 5u : 6u;
            break;
        case 5:
            tt_body[sp.got++] = b;
            sp.sum = (uint8_t)(sp.sum + b);
            if (sp.got == sp.len)
                sp.st = 6;
            break;
        default:
            sp.st = 0;
            if ((uint8_t)~sp.sum != b) {
                tt.bad++;
                break;
            }
            if (sp.cmd == TS_HELLO) {    /* who is there: the Terminal, and its version */
                static const uint8_t hi[] = {TS_M0, TS_M1, TT_ACK, 2, 0, 'T', 7, (uint8_t)~('T' + 7)};
                plat_console_write(hi, sizeof hi);
                tt.last_ms = plat_ms();
                break;
            }
            tt_frame(sp.cmd, sp.len);
            if (sp.cmd == TT_RECT)
                return;                  /* (drawn: the panel before the next one) */
            break;
        }
    }
}

/* ---------------------------------------------------------------- panel --- */
static void send(uint32_t cin, uint32_t status, uint32_t d1, uint32_t d2)
{
    plat_midi_send(cin | (status | PANEL_CH) << 8 | (d1 & 127u) << 16 | (d2 & 127u) << 24, TO_USB);
    ui.sent++;
}

static void input(void)
{
    uint32_t keys, btn = plat_buttons(), k, m;
    int32_t e;
    char t[12];
    serial_poll();
    touch_poll();
    keys = touch_keys();
    for (k = 0; k < NKEYS; k++) {
        uint32_t bit = 1u << k;
        if ((keys & bit) && !(ui.keys & bit)) {
            uint32_t v = touch_vel(k);
            if (v < 1u)
                v = 1u;
            send(0x09u, 0x90u, NOTE_KEY0 + k, v);
            ui.key_note_on[k] = 1;
            int_text((int32_t)k, t);
            app_say("KEY", t);
        } else if (!(keys & bit) && (ui.keys & bit) && ui.key_note_on[k]) {
            send(0x08u, 0x80u, NOTE_KEY0 + k, 0);
            ui.key_note_on[k] = 0;
        }
    }
    for (k = 0; k < NB; k++) {
        uint32_t bit = 1u << k;
        if ((btn & bit) && !(ui.btn & bit)) {
            send(0x09u, 0x90u, NOTE_BTN0 + k, 127u);
            app_say("BUTTON", BTN_NAME[k]);
        } else if (!(btn & bit) && (ui.btn & bit)) {
            send(0x08u, 0x80u, NOTE_BTN0 + k, 0);
        }
    }
    for (k = 0; k < NE; k++) {
        if ((e = plat_enc((int)k)) == 0)
            continue;
        e = clamp(e, -63, 63);
        send(0x0Bu, 0xB0u, CC_ENC0 + k, (uint32_t)e & 127u);
        int_text(e, t);
        app_say(ENC_NAME[k], t);
    }
    /* MASTER: 7 bits of the pot, with half a step of hysteresis so its noise sends nothing */
    m = plat_master();
    if (ui.master < 0 || m > (uint32_t)ui.master * 4096u / 127u + 24u
        || m + 24u < (uint32_t)ui.master * 4096u / 127u) {
        int32_t v = clamp((int32_t)((m * 127u + 2048u) / 4096u), 0, 127);
        if (v != ui.master) {
            ui.master = v;
            send(0x0Bu, 0xB0u, CC_MASTER, (uint32_t)v);
            int_text(v, t);
            app_say("MASTER", t);
        }
    }
    if (keys != ui.keys || btn != ui.btn)
        ui.redraw = 1;
    ui.keys = keys;
    ui.btn = btn;
    if (tt.lights) {                     /* the instance's lights, as it drives them: four levels */
        if (tt.lights_new) {
            tt.lights_new = 0;
            plat_dim_ns(tt.dim_ns);
            plat_lights(tt.lit_btn & 0x7FFFu, tt.lit_keys, tt.dim_btn & 0x7FFFu, tt.dim_keys,   /* (bit NB: PLAY's green) */
                        (tt.dim_btn | tt.dim_keys) ? 2 : 0);
            plat_lights_mid(tt.mid_btn & 0x3FFFu, tt.mid_keys);
        }
    } else {                             /* none sent: what is held */
        plat_glow(1);
        plat_leds(btn, keys);
    }
}

void app_input_only(void) { input(); }

/* --------------------------------------------------------------- screen --- */
static void draw(void)
{
    char t[24];
    int32_t x;
    /* in two bands: a canvas is not as tall as the screen */
    cv_begin(240, 144, C_BLACK);
    cv_text(10, 8, &FONT_L, APP_NAME, C_WHITE);
    cv_text(12, 46, &FONT_S, "TERMINAL " TETHER_VERSION, C_GRAY);
    cv_rect(10, 72, 220, 1, C_LINE);
    cv_text(10, 86, &FONT_B, "WAITING", C_HI);
    cv_text(10, 106, &FONT_XS, "NO INSTANCE HAS THE FOCUS", C_GRAY);
    cv_text(10, 124, &FONT_XS, "PANEL OUT ON MIDI CHANNEL 16", C_GRAY);
    cv_blit(0, 0);
    cv_begin(240, 96, C_BLACK);
    cv_rect(10, 6, 220, 1, C_LINE);
    cv_text(10, 18, &FONT_XS, "LAST SENT", C_GRAY);
    x = cv_text(10, 36, &FONT_B, ui.last[0][0] ? ui.last[0] : "-", C_WHITE);
    cv_text(x + 8, 36, &FONT_B, ui.last[1], C_HI);
    int_text((int32_t)ui.sent, t);
    cv_text(10, 68, &FONT_XS, "MESSAGES", C_GRAY);
    cv_text(80, 68, &FONT_XS, t, C_DIM);
    int_text((int32_t)tt.frames, t);
    cv_text(130, 68, &FONT_XS, "FRAMES IN", C_GRAY);
    cv_text(204, 68, &FONT_XS, t, C_DIM);
    cv_blit(0, 144);
}

void app_ui_init(void)
{
    touch_on(1);
    ui.master = -1;
    lcd_fill(0, 0, 240, 240, C_BLACK);
    ui.redraw = 1;
}

void app_frame(void)
{
    input();
    ann_tick(plat_ms());
    if ((tt.remote || tt.lights) && plat_ms() - tt.last_ms > TT_TIMEOUT_MS)
        tt_local();                      /* the host went away */
    if (ui.redraw && !tt.remote) {
        ui.redraw = 0;
        draw();
    }
}
