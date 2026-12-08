/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Charles Vestal (fm1-base's template, which this file starts from)
 * Copyright (C) 2026 Vincent Cibelli */
/* TETHER Terminal: the FM-1 as the panel and screen of a firmware that runs in fm1-emu on a computer.
 * This header is the app's half of the contract with the platform (device/unity.c, host/plat_host.c). */
#pragma once
#include <stdint.h>
#include "plat.h"

#define APP_NAME "TETHER"
/* The Terminal's version, on its own page. The platform's APP_VERSION is a release build's alone (tools/build.py
 * --release X.Y.Z, which wants the package's install page too): give that build this version. */
#define TETHER_VERSION "0.1.0"
#define APP_SPLASH_RGB RGB(72, 168, 242)
#define APP_BLOCK 256u                   /* frames per audio block (the Terminal renders silence) */
#define APP_TOUCH                        /* velocity from the keys (lib/touch.h) */
#define APP_DIM_LEVELS                   /* the dim lights at the instance's brightness (plat_dim_ns) */
#define APP_SYSEX                        /* the host's frames: the screen and the lights (app.c) */
int app_sysex(const uint8_t *p, uint32_t n);

/* the store: the panel calibration alone (the platform's), where fm1-base firmwares keep it. The Terminal has no
 * object of its own and never saves anything. */
enum { OBJ_PANEL, OBJ_NOBJ };
#define APP_STORE_MAP {0xDC000u}

/* the contract: the platform calls these */
void app_init(void);
void app_render(int32_t *lr, uint32_t n, uint32_t master_q12);
void app_panic(void);
void app_ui_init(void);
void app_frame(void);
void app_input_only(void);
void app_say(const char *a, const char *b);
