/* SPDX-License-Identifier: MIT
 * CHOIR-1 whole heads: men, women, children and robots, drawn a pixel at a time in units of the head's own size
 * (its middle at 0, 0; an adult's about 94 wide and 118 high). Included by mouth_gfx.c, which adds the singing lips. */

/* Four shades of blond, so no two heads match. */
static const uint8_t HAIR[MGFX_VOICES][3] = {
    {198, 142,  66}, {222, 172,  88}, {236, 198, 112}, {244, 206, 104}
};
static const uint8_t IRIS[MGFX_VOICES][3] = {
    { 74, 120, 150}, { 86, 138,  96}, { 70, 140, 176}, { 58, 126, 190}
};

/* Coverage of a shape whose edge is d units away (inside positive), smoothed over about a pixel. */
static inline float cover(float d, float fs) { return clamp01(d * fs + 0.5f); }

static inline float tri(float x)
{
    x -= fm_floorf(x);
    return x < 0.5f ? 2.0f * x : 2.0f - 2.0f * x;
}

/* Signed distance-ish of an ellipse: exact enough near the edge. */
static inline float ell(float x, float y, float rx, float ry)
{
    float q = fm_sqrtf((x * x) / (rx * rx) + (y * y) / (ry * ry));
    return (1.0f - q) * fm_minf(rx, ry);
}

static inline float rbox(float x, float y, float hw, float hh, float r)
{
    float dx = fm_fabsf(x) - (hw - r), dy = fm_fabsf(y) - (hh - r);
    float ox = fm_maxf(dx, 0.0f), oy = fm_maxf(dy, 0.0f);
    return r - fm_sqrtf(ox * ox + oy * oy) - fm_minf(fm_maxf(dx, dy), 0.0f);
}

static void hair_rgb(uint32_t vi, float px, float py, float light, int32_t *r, int32_t *g, int32_t *b)
{
    float l = light * (0.95f + 0.05f * fm_sin_turns(px * 0.043f + py * 0.012f)) + 0.028f * fm_sin_turns(px * 0.17f - py * 0.016f);
    *r = (int32_t)((float)HAIR[vi][0] * l);
    *g = (int32_t)((float)HAIR[vi][1] * l);
    *b = (int32_t)((float)HAIR[vi][2] * l);
}

/* The head's colour here and how much it covers the stage; *mouth 0 where no lips belong. */
static float face_pixel(const mgfx_state_t *g, const mgfx_pal_t *pal, const mgfx_prep_t *p, uint32_t vi,
                        float fx, float fy, int32_t *r, int32_t *gr, int32_t *b, int *mouth)
{
    const float fs = p->fs, px = (fx - (float)p->cx) * p->inv_fs, py = (fy - p->fcy) * p->inv_fs;
    const uint32_t kind = p->kind;
    const float ax = fm_fabsf(px);
    /* most of the box around a head is stage: leave at once */
    if (px * px + py * py > 97.0f * 97.0f || (py < -20.0f && px * px + py * py > 80.0f * 80.0f))
        return 0.0f;
    float ry = py < 0.0f ? p->fry : p->fchin, taper, rx, head, a = 0.0f, hy = py / ry, line, h;
    int32_t cr = 0, cg = 0, cb = 0, tr, tg, tb;
    (void)g;

    /* --- behind the head: long hair, pigtails, ears --- */
    if (kind == CDSP_WOMAN) {
        float len = (vi & 1u) ? 66.0f : 40.0f;      /* long, or a bob */
        float w = 55.0f + (py > 0.0f ? 5.0f * (py / len) : 0.0f) + 1.6f * fm_sin_turns(py * 0.045f);
        float d = py < -6.0f ? ell(px, py + 6.0f, 55.0f, 62.0f) : fm_minf(w - ax, len + 4.0f * fm_sin_turns(px * 0.03f + 0.2f) - py);
        h = cover(d, fs);
        if (h > 0.0f) {
            hair_rgb(vi, px, py, 0.80f - 0.30f * clamp01(ax * 0.012f) - 0.0026f * (py + 60.0f), &cr, &cg, &cb);
            a = h;
        }
    } else {
        h = cover(ell(ax - p->frx + 1.0f, py + 1.0f, 9.0f, kind == CDSP_KID ? 11.0f : 13.0f), fs);
        if (h > 0.0f) {
            float in = clamp01(ell(ax - p->frx - 1.0f, py + 1.0f, 5.0f, 8.0f) * 0.5f);
            cr = pal->skin_mid[0] - (int32_t)(12.0f + 46.0f * in);
            cg = pal->skin_mid[1] - (int32_t)(14.0f + 44.0f * in);
            cb = pal->skin_mid[2] - (int32_t)(12.0f + 40.0f * in);
            a = h;
        }
        if (kind == CDSP_KID && (vi & 1u)) {        /* pigtails, with a bow */
            h = cover(ell(ax - 59.0f, py + 6.0f + 2.0f * p->jaw, 12.0f, 17.0f), fs);
            if (h > 0.0f) {
                hair_rgb(vi, px, py, 0.98f - 0.016f * (ax - 50.0f), &tr, &tg, &tb);
                blend_rgb(&cr, &cg, &cb, tr, tg, tb, a > 0.0f ? h : 1.0f);
                a = fm_maxf(a, h);
            }
        }
    }

    /* --- the head --- */
    taper = kind == CDSP_MAN ? 0.13f : kind == CDSP_WOMAN ? 0.30f : 0.10f;
    rx = p->frx * (py > 0.0f ? 1.0f - taper * hy * hy : 1.0f);
    head = ell(px, py, rx, ry);
    h = cover(head, fs);
    if (h <= 0.0f) {
        *mouth = 0;
    } else {
        float hx = px / rx, r2 = hx * hx + hy * hy, hz = r2 < 1.0f ? fm_sqrtf(1.0f - r2) : 0.0f;
        float ndl = clamp01(-0.26f * hx - 0.40f * hy + 0.86f * hz), t, rim = 1.0f - hz;
        if (ndl < 0.52f) {
            t = ndl * (1.0f / 0.52f);
            tr = pal->skin_sh[0] + (int32_t)((float)(pal->skin_mid[0] - pal->skin_sh[0]) * t);
            tg = pal->skin_sh[1] + (int32_t)((float)(pal->skin_mid[1] - pal->skin_sh[1]) * t);
            tb = pal->skin_sh[2] + (int32_t)((float)(pal->skin_mid[2] - pal->skin_sh[2]) * t);
        } else {
            t = (ndl - 0.52f) * (1.0f / 0.48f);
            tr = pal->skin_mid[0] + (int32_t)((float)(pal->skin_hi[0] - pal->skin_mid[0]) * t);
            tg = pal->skin_mid[1] + (int32_t)((float)(pal->skin_hi[1] - pal->skin_mid[1]) * t);
            tb = pal->skin_mid[2] + (int32_t)((float)(pal->skin_hi[2] - pal->skin_mid[2]) * t);
        }
        rim = rim * rim * rim * 0.30f;
        tr += SKIN_TINT[vi][0] + (int32_t)(rim * (float)pal->rim[0]);
        tg += SKIN_TINT[vi][1] + (int32_t)(rim * (float)pal->rim[1]);
        tb += SKIN_TINT[vi][2] + (int32_t)(rim * (float)pal->rim[2]);

        /* cheeks */
        t = kind == CDSP_KID ? 0.50f : kind == CDSP_WOMAN ? 0.26f : 0.0f;
        if (t > 0.0f) {
            float dx = ax - (kind == CDSP_KID ? 29.0f : 27.0f), dy = py - 12.0f, q = 1.0f - (dx * dx + dy * dy) * (1.0f / 150.0f);
            if (q > 0.0f)
                blend_rgb(&tr, &tg, &tb, 232, 96, 96, q * t);
        }

        /* nose: a lit bridge, a soft shadow under the tip */
        {
            float nw = kind == CDSP_MAN ? 8.5f : kind == CDSP_WOMAN ? 6.0f : 5.5f, ny = kind == CDSP_KID ? 8.0f : 9.0f;
            float q = 1.0f - (px * px) / (nw * nw) - (py - ny) * (py - ny) * (1.0f / 13.0f);
            if (q > 0.0f) { tr -= (int32_t)(q * 52.0f); tg -= (int32_t)(q * 46.0f); tb -= (int32_t)(q * 40.0f); }
            q = 1.0f - (px + 1.5f) * (px + 1.5f) * (kind == CDSP_KID ? 0.07f : 0.10f) - (py - ny + 6.0f) * (py - ny + 6.0f) * 0.030f;
            if (q > 0.0f) { tr += (int32_t)(q * 26.0f); tg += (int32_t)(q * 24.0f); tb += (int32_t)(q * 22.0f); }
        }

        /* beard and stubble, moustache */
        if (kind == CDSP_MAN) {
            float bd = fm_minf(py - 6.0f + ax * 0.10f - (ax < 30.0f ? (30.0f - ax) * 0.95f : 0.0f), head + 3.0f);
            if (vi == 0u || vi == 3u) {             /* a full beard */
                h = cover(bd, fs * 0.6f);
                if (h > 0.0f) {
                    int32_t hr, hg, hb;
                    hair_rgb(vi, px * 1.4f, py, 0.70f + 0.18f * hz, &hr, &hg, &hb);
                    blend_rgb(&tr, &tg, &tb, hr, hg, hb, h * 0.92f);
                }
            } else if (bd > 0.0f) {                 /* stubble */
                blend_rgb(&tr, &tg, &tb, 128, 100, 82, clamp01(bd * 0.12f) * 0.34f);
            }
            if (vi != 2u && ax < 25.0f) {
                int32_t idx = (int32_t)fx - p->x0;
                float top = (p->y_out_top[idx] - p->fcy) * p->inv_fs, th = 7.5f * (1.0f - ax * ax * (1.0f / 640.0f));
                h = cover(fm_minf(py - (top - th) - (ax < 3.0f ? 3.0f - ax : 0.0f), top + 1.2f - py), fs);
                if (h > 0.0f) {
                    int32_t hr, hg, hb;
                    hair_rgb(vi, px * 1.6f, py, 0.80f, &hr, &hg, &hb);
                    blend_rgb(&tr, &tg, &tb, hr, hg, hb, h);
                }
            }
        }

        /* eyes */
        if (py > -34.0f && py < 14.0f) {
            float ex = kind == CDSP_KID ? 20.0f : 18.5f, ey = kind == CDSP_KID ? -7.0f : -10.0f;
            float ew = kind == CDSP_KID ? 11.0f : kind == CDSP_WOMAN ? 9.8f : 8.6f;
            float eh = (kind == CDSP_KID ? 11.0f : kind == CDSP_WOMAN ? 8.0f : 6.4f) * p->eye;
            float dx = ax - ex, dy = py - ey, lid;
            if (eh > 1.3f) {
                h = cover(ell(dx, dy, ew, eh), fs);
                if (h > 0.0f) {
                    float ir = kind == CDSP_KID ? 7.4f : kind == CDSP_WOMAN ? 5.7f : 4.9f, d;
                    float sx = px < 0.0f ? -1.0f : 1.0f, lx = px - sx * ex, look = 1.3f * fm_sin_turns(g->idle_time * 0.07f + (float)vi * 0.21f);
                    int32_t wr = 246, wg = 244, wb = 240;
                    d = fm_sqrtf((lx - look) * (lx - look) + dy * dy);
                    blend_rgb(&wr, &wg, &wb, IRIS[vi][0], IRIS[vi][1], IRIS[vi][2], cover(ir - d, fs));
                    blend_rgb(&wr, &wg, &wb, 18, 16, 20, cover(ir * 0.52f - d, fs));
                    d = fm_sqrtf((lx - look + ir * 0.36f) * (lx - look + ir * 0.36f) + (dy + ir * 0.40f) * (dy + ir * 0.40f));
                    blend_rgb(&wr, &wg, &wb, 255, 255, 255, cover(ir * 0.30f - d, fs));
                    if (dy < -eh * 0.35f) { wr = wr * 7 / 8; wg = wg * 7 / 8; wb = wb * 7 / 8; }   /* the lid's shadow */
                    blend_rgb(&tr, &tg, &tb, wr, wg, wb, h);
                }
            }
            /* the upper lid's line; a woman's lashes */
            if (fm_fabsf(dx) < ew + 3.5f) {
                float q = 1.0f - (dx * dx) / (ew * ew), lw = kind == CDSP_WOMAN ? 2.3f : 1.4f;
                lid = -(q > 0.0f ? fm_sqrtf(q) : 0.0f) * fm_maxf(eh, 0.0f);
                if (kind == CDSP_WOMAN && dx > 0.0f) { lid -= dx * 0.16f; lw += dx * 0.11f; }
                if (q > 0.0f || (kind == CDSP_WOMAN && dx > 0.0f)) {
                    h = cover(lw * 0.5f + 0.2f - fm_fabsf(dy - lid + lw * 0.25f), fs);
                    blend_rgb(&tr, &tg, &tb, 62, 38, 34, h * 0.92f);
                }
            }
            /* brows */
            {
                float bw = kind == CDSP_MAN ? 12.5f : 10.5f, th = kind == CDSP_MAN ? 2.4f : kind == CDSP_KID ? 1.6f : 1.2f;
                float by = ey - (kind == CDSP_KID ? 17.0f : 14.0f) - p->brow + dx * dx * 0.035f + (kind == CDSP_MAN ? -dx * 0.05f : 0.0f);
                if (fm_fabsf(dx) < bw) {
                    int32_t hr, hg, hb;
                    h = cover(th * (1.0f - 0.35f * (dx + bw) / (2.0f * bw)) - fm_fabsf(py - by), fs);
                    hair_rgb(vi, px, py, 0.62f, &hr, &hg, &hb);
                    blend_rgb(&tr, &tg, &tb, hr, hg, hb, h);
                }
            }
        }
        h = cover(head, fs);
        blend_rgb(&cr, &cg, &cb, tr, tg, tb, a > 0.0f ? h : 1.0f);
        a = fm_maxf(a, h);
    }

    /* --- the hair in front --- */
    if (py < 8.0f) {
        float out, lit = clamp01(1.02f - 0.0045f * (py + 62.0f) - 0.0035f * (px + 20.0f));
        float gloss = bell((py + 46.0f - px * px * 0.012f) * 0.12f) * 0.22f;
        if (kind == CDSP_MAN) {
            float quiff = vi == 2u ? 4.0f * bell((px - 14.0f) * 0.022f) : 0.0f;
            out = ell(px, py + 2.0f, p->frx + 4.0f, p->fry - 2.0f + quiff);
            line = -33.0f - 5.0f * bell((px - 10.0f) * 0.05f) + 2.0f * tri(px * 0.09f) - py;
            if (ax > p->frx - 7.0f) line = -3.0f - py;      /* sideburns */
        } else if (kind == CDSP_WOMAN) {
            float part = (vi & 1u) ? 12.0f : -10.0f, d = px - part;
            out = ell(px, py + 3.0f, p->frx + 6.0f, p->fry + 5.0f);
            line = -45.0f + (d < 0.0f ? -d : d) * ((d < 0.0f) == ((vi & 1u) != 0u) ? 0.42f : 0.95f) - py;
            if (ax > p->frx - 5.0f) line = 8.0f - py;
        } else {
            float spike = (vi & 1u) ? 0.0f : 9.0f * tri(px * 0.075f + 0.2f) * clamp01(1.3f - ax * 0.026f);
            out = ell(px, py + 2.0f, p->frx + 3.0f, p->fry + 3.0f + spike);
            line = -25.0f + 6.0f * tri(px * 0.085f) + (ax > 34.0f ? (ax - 34.0f) * 0.9f : 0.0f) - py;
        }
        h = fm_minf(cover(out, fs), cover(line, fs));
        if (h > 0.0f) {
            hair_rgb(vi, px, py, lit + gloss, &tr, &tg, &tb);
            blend_rgb(&cr, &cg, &cb, tr, tg, tb, a > 0.0f ? h : 1.0f);
            a = fm_maxf(a, h);
        }
    }
    if (kind == CDSP_KID && (vi & 1u)) {            /* the bows */
        float dx = ax - 49.0f, dy = py + 18.0f;
        h = cover(fm_minf(6.5f - fm_fabsf(dx), fm_fabsf(dx) * 0.75f + 1.6f - fm_fabsf(dy)), fs);
        if (h > 0.0f) {
            blend_rgb(&cr, &cg, &cb, 226, 62, 92, a > 0.0f ? h : 1.0f);
            a = fm_maxf(a, h);
        }
    }
    *r = cr; *gr = cg; *b = cb;
    return a;
}

static float robot_pixel(const mgfx_state_t *g, const mgfx_prep_t *p, uint32_t vi, float fx, float fy,
                         int32_t *r, int32_t *gr, int32_t *b)
{
    /* steel, copper, and a small mint one */
    static const uint8_t METAL[CDSP_NKINDS][3] = {{150, 168, 186}, {214, 150, 126}, {120, 204, 176}};
    static const uint8_t LED[CDSP_NKINDS][3] = {{84, 226, 255}, {255, 116, 178}, {255, 214, 84}};
    static const uint8_t BARS[7] = {58, 92, 74, 100, 82, 96, 62};
    const float fs = p->fs, px = (fx - (float)p->cx) * p->inv_fs, py = (fy - p->fcy) * p->inv_fs, ax = fm_fabsf(px);
    const uint8_t *mt = METAL[p->kind], *ld = LED[p->kind];
    const float hw = 45.0f, hh = p->kind == CDSP_KID ? 46.0f : 53.0f;
    float a = 0.0f, h, d, l;
    int32_t cr = 0, cg = 0, cb = 0;

#define PUT(R, G, B, H) do { float h_ = (H); if (h_ > 0.0f) { \
        blend_rgb(&cr, &cg, &cb, (int32_t)(R), (int32_t)(G), (int32_t)(B), a > 0.0f ? h_ : 1.0f); a = fm_maxf(a, h_); } } while (0)

    /* aerial: one on a man, two on a woman or a child, the tip lit by the voice */
    d = p->kind == CDSP_MAN ? px : ax - (p->kind == CDSP_WOMAN ? 26.0f : 14.0f);
    if (py < -hh + 2.0f) {
        PUT(110, 118, 128, cover(fm_minf(1.7f - fm_fabsf(d), py + hh + 15.0f), fs));
        l = 0.35f + 0.65f * p->beat;
        PUT((float)ld[0] * l, (float)ld[1] * l, (float)ld[2] * l,
            cover(5.6f - fm_sqrtf(d * d + (py + hh + 17.0f) * (py + hh + 17.0f)), fs));
    }
    /* ear bolts */
    l = 0.74f - 0.02f * py;
    PUT((float)mt[0] * 0.7f * l, (float)mt[1] * 0.7f * l, (float)mt[2] * 0.7f * l, cover(rbox(ax - hw - 3.0f, py + 6.0f, 7.0f, 13.0f, 3.0f), fs));

    /* the jaw drops below the head */
    if (py > 0.0f) {
        l = 0.62f - 0.10f * (px + 10.0f) * 0.02f;
        PUT((float)mt[0] * l, (float)mt[1] * l, (float)mt[2] * l, cover(rbox(px, py - 28.0f - 13.0f * p->jaw, hw - 5.0f, 25.0f, 9.0f), fs));
    }
    h = rbox(px, py, hw, hh, p->kind == CDSP_WOMAN ? 25.0f : p->kind == CDSP_KID ? 21.0f : 13.0f);
    if (h > -1.5f) {
        l = 1.02f - 0.0052f * (py + hh) - 0.0030f * (px + hw) + 0.16f * bell((px + py * 0.35f + 30.0f) * 0.075f);
        if (h < 3.2f) l *= 0.66f + 0.10f * fm_maxf(h, 0.0f);       /* the rounded edge */
        if (fm_fabsf(py + 27.0f) < 0.7f) l *= 0.72f;              /* a seam */
        d = fm_sqrtf((ax - 36.0f) * (ax - 36.0f) + (py + 36.0f) * (py + 36.0f));
        if (d < 2.6f) l *= 0.60f;                                 /* rivets */
        PUT((float)mt[0] * l + 10.0f, (float)mt[1] * l + 10.0f, (float)mt[2] * l + 12.0f, cover(h, fs));
    }
    if (a <= 0.0f)
        return 0.0f;

    /* eyes: lamps in dark sockets */
    if (py < 6.0f && py > -26.0f) {
        float ew = p->kind == CDSP_KID ? 13.0f : 12.0f, rd = p->kind == CDSP_MAN ? 3.0f : 9.0f, dx = ax - 19.5f, dy = py + 10.0f;
        PUT(20, 24, 32, cover(rbox(dx, dy, ew, 11.0f, rd), fs));
        d = rbox(dx, dy, ew - 3.5f, fm_maxf(1.2f, 7.5f * p->eye), fm_minf(rd, fm_maxf(1.0f, 7.0f * p->eye)));
        l = 0.55f + 0.45f * p->beat;
        PUT((float)ld[0] * l, (float)ld[1] * l, (float)ld[2] * l, cover(d, fs));
        PUT(255, 255, 255, cover(2.4f - fm_sqrtf((dx + 3.0f) * (dx + 3.0f) + (dy + 2.5f) * (dy + 2.5f)), fs) * clamp01(p->eye * 2.0f - 0.8f) * l);
    }
    /* the mouth: a level meter */
    if (py > 4.0f) {
        float my = 27.0f + 5.0f * p->jaw, mh = 10.0f + 9.0f * p->jaw, cell = (px + 28.0f) * (1.0f / 8.0f), dx, bh;
        int32_t k = (int32_t)fm_floorf(cell);
        PUT(16, 19, 26, cover(rbox(px, py - my, 32.0f, mh + 3.0f, 6.0f), fs));
        if (k >= 0 && k < 7) {
            dx = fm_fabsf(cell - (float)k - 0.5f) * 8.0f;
            bh = 1.3f + mh * p->jaw * (float)BARS[k] * 0.0105f
                 * (0.72f + 0.28f * fm_sin_turns(g->idle_time * (2.1f + 0.37f * (float)k) + 0.31f * (float)(k + (int32_t)vi)));
            h = cover(fm_minf(2.7f - dx, fm_minf(bh, mh) - fm_fabsf(py - my)), fs);
            l = 0.60f + 0.40f * p->jaw;
            PUT((float)ld[0] * l, (float)ld[1] * l, (float)ld[2] * l, h);
        }
    }
#undef PUT
    *r = cr; *gr = cg; *b = cb;
    return a;
}
