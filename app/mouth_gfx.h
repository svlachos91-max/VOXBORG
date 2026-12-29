/* SPDX-License-Identifier: MIT
 * CHOIR-1 procedural 240x240 RGB565 elastic singing mouths renderer.
 * Pure C99, float-only (zero double, zero libm, zero malloc). */
#pragma once
#include <stdint.h>
#include "choir_dsp.h"

#define MGFX_W 240
#define MGFX_H 240
#define MGFX_VOICES 4u

enum {
    MGFX_LAYOUT_STAGE = 0,   /* 3 backing mouths arced behind large foreground lead mouth */
    MGFX_LAYOUT_QUARTET = 1, /* 2x2 symmetrical quartet grid (great for Free Poly) */
    MGFX_NLAYOUTS = 2
};

enum {
    MGFX_PAL_STUDIO = 0, /* Adult Swim moody slate-teal + natural rosy flesh */
    MGFX_PAL_VELVET = 1, /* Deep burgundy/plum + warm peach */
    MGFX_PAL_NOIR = 2,   /* Charcoal theater + pale crimson */
    MGFX_PAL_PASTEL = 3, /* Twilight lavender + soft coral */
    MGFX_NPALS = 4
};

enum {
    MGFX_HEAD_FACES = 0,  /* men, women and children */
    MGFX_HEAD_ROBOTS = 1,
    MGFX_HEAD_LIPS = 2,   /* the original floating lips */
    MGFX_NHEADS = 3
};

typedef struct {
    float pos;
    float vel;
} mgfx_spring_t;

typedef struct {
    mgfx_spring_t open;     /* 0 (closed) .. 1 (stretched wide open) */
    mgfx_spring_t width;    /* 0.42 (tight OO) .. 1.18 (wide EE/AH) */
    mgfx_spring_t round;    /* 0 (wide smile) .. 1 (puckered O) */
    mgfx_spring_t y_pull;   /* -0.2 .. 1.0 downward jaw/pitch pull */
    mgfx_spring_t tongue;   /* 0 (low cupped AH) .. 1 (high front EE) */
    mgfx_spring_t glow;     /* 0 (idle) .. 1 (singing active light lift) */
    float vib;              /* current subtle vibrato lip tremor */
    float scale_cur;        /* active vs muted subtle size smooth */
    uint8_t enabled;
    uint8_t kind;           /* CDSP_MAN .. */
    float env;              /* how loud it sings, for eyes and brows */
    float lift;             /* pitch, for the brows */
} mgfx_mouth_t;

/* Precomputed per-column curves for one mouth (valid for one frame across all strips). */
#define MGFX_MAX_SPAN 180

typedef struct {
    int32_t cx, cy;       /* head/mouth center in screen pixels */
    int32_t x0, x1;       /* clamped screen x bounds [x0, x1) */
    int32_t y0, y1;       /* clamped screen y bounds [y0, y1) */
    float head_rx, head_ry;
    float head_cy;
    float inv_hrx, inv_hry;
    float rx;             /* mouth half-width in pixels */
    float inv_rx;
    float open_px;        /* total max cavity opening in pixels */
    float scale;
    float depth;          /* 0.65..1.05 lighting/depth factor */
    float active_glow;    /* 0..1 */
    uint8_t enabled;
    /* Faces and robots: a head of its own, in units of fs pixels around (cx, fcy) */
    float fs, inv_fs, fcy;
    float frx, fry;       /* half width, half height above the centre */
    float fchin;          /* half height below it: the jaw drops */
    float eye;            /* 0 closed .. 1 open */
    float brow;           /* lift */
    float jaw;            /* opening 0..1 */
    float beat;           /* 0..1 how loud */
    float lip_y0, lip_y1; /* the rows the lips and their shadows touch */
    uint8_t kind;
    /* Indexed by (x - x0) for x in [x0, x1). */
    float y_out_top[MGFX_MAX_SPAN];
    float y_in_top[MGFX_MAX_SPAN];
    float y_in_bot[MGFX_MAX_SPAN];
    float y_out_bot[MGFX_MAX_SPAN];
    float y_teeth_top[MGFX_MAX_SPAN];
    float y_teeth_bot[MGFX_MAX_SPAN];
    float y_tongue[MGFX_MAX_SPAN];
} mgfx_prep_t;

typedef struct {
    mgfx_mouth_t m[MGFX_VOICES];
    mgfx_prep_t prep[MGFX_VOICES];
    float idle_time;
    uint8_t layout;
    uint8_t palette;
    uint8_t heads;        /* MGFX_HEAD_* */
} mgfx_state_t;

void mgfx_init(mgfx_state_t *g);
void mgfx_set_style(mgfx_state_t *g, uint8_t layout, uint8_t palette);
void mgfx_set_heads(mgfx_state_t *g, uint8_t heads);

/* Advance elastic spring-damper physics from live DSP telemetry. dt in seconds (clamped <= 0.033). */
void mgfx_step(mgfx_state_t *g, const cdsp_voice_telem_t telem[MGFX_VOICES], float dt);

/* Give a voice (or all voices) a playful rubbery bounce impulse (e.g. on note strike / SEQ chord shift). */
void mgfx_impulse(mgfx_state_t *g, uint32_t voice_mask, float strength);

/* Precompute mouth geometry once per frame before calling mgfx_render_band for each strip. */
void mgfx_prepare_frame(mgfx_state_t *g);

/* Render horizontal band y in [band_y, band_y + band_h) (width MGFX_W = 240) into dst.
 * swap_be = 1 writes big-endian RGB565 (matching fm1-base cv_px / ST7789 DMA).
 * swap_be = 0 writes native little-endian RGB565 (for host tests). */
void mgfx_render_band(const mgfx_state_t *g, uint16_t *dst, int32_t band_y, int32_t band_h, int swap_be);

/* Darken a rectangular region of a byte-swapped RGB565 band for sleek translucent HUD overlays.
 * alpha_255 = 0 (unchanged) .. 255 (solid tint RGB). */
void mgfx_darken_rect(uint16_t *dst, int32_t band_y, int32_t band_h,
                      int32_t rx, int32_t ry, int32_t rw, int32_t rh,
                      uint8_t tr, uint8_t tg, uint8_t tb, uint8_t alpha_255, int swap_be);

const char *mgfx_layout_name(uint8_t layout);
const char *mgfx_palette_name(uint8_t palette);
/* Return a crisp RGB565 accent colour (native, unswapped) matching the active palette. */
uint16_t mgfx_accent_rgb565(uint8_t palette);
