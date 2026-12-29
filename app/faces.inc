/* SPDX-License-Identifier: MIT
 * CHOIR-1 whole heads: men, women, children and robots, drawn a row at a time in units of the head's own size
 * (its middle at 0, 0; an adult's about 94 wide and 118 high). A row first finds out which parts it crosses; a pixel
 * starts with what is in front and stops at the first part that hides the rest. Included by mouth_gfx.c, which adds the singing lips. */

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
    float q = g_sqrtf((x * x) / (rx * rx) + (y * y) / (ry * ry));
    return (1.0f - q) * fm_minf(rx, ry);
}

static inline float rbox(float x, float y, float hw, float hh, float r)
{
    float dx = fm_fabsf(x) - (hw - r), dy = fm_fabsf(y) - (hh - r);
    float ox = fm_maxf(dx, 0.0f), oy = fm_maxf(dy, 0.0f);
    return r - g_sqrtf(ox * ox + oy * oy) - fm_minf(fm_maxf(dx, dy), 0.0f);
}

/* 127 sin(2 pi i / 256): the hair's strands */
static const int8_t SINE[256] = {
       0,    3,    6,    9,   12,   16,   19,   22,   25,   28,   31,   34,   37,   40,   43,   46,
      49,   51,   54,   57,   60,   63,   65,   68,   71,   73,   76,   78,   81,   83,   85,   88,
      90,   92,   94,   96,   98,  100,  102,  104,  106,  107,  109,  111,  112,  113,  115,  116,
     117,  118,  120,  121,  122,  122,  123,  124,  125,  125,  126,  126,  126,  127,  127,  127,
     127,  127,  127,  127,  126,  126,  126,  125,  125,  124,  123,  122,  122,  121,  120,  118,
     117,  116,  115,  113,  112,  111,  109,  107,  106,  104,  102,  100,   98,   96,   94,   92,
      90,   88,   85,   83,   81,   78,   76,   73,   71,   68,   65,   63,   60,   57,   54,   51,
      49,   46,   43,   40,   37,   34,   31,   28,   25,   22,   19,   16,   12,    9,    6,    3,
       0,   -3,   -6,   -9,  -12,  -16,  -19,  -22,  -25,  -28,  -31,  -34,  -37,  -40,  -43,  -46,
     -49,  -51,  -54,  -57,  -60,  -63,  -65,  -68,  -71,  -73,  -76,  -78,  -81,  -83,  -85,  -88,
     -90,  -92,  -94,  -96,  -98, -100, -102, -104, -106, -107, -109, -111, -112, -113, -115, -116,
    -117, -118, -120, -121, -122, -122, -123, -124, -125, -125, -126, -126, -126, -127, -127, -127,
    -127, -127, -127, -127, -126, -126, -126, -125, -125, -124, -123, -122, -122, -121, -120, -118,
    -117, -116, -115, -113, -112, -111, -109, -107, -106, -104, -102, -100,  -98,  -96,  -94,  -92,
     -90,  -88,  -85,  -83,  -81,  -78,  -76,  -73,  -71,  -68,  -65,  -63,  -60,  -57,  -54,  -51,
     -49,  -46,  -43,  -40,  -37,  -34,  -31,  -28,  -25,  -22,  -19,  -16,  -12,   -9,   -6,   -3
};
#define STRAND(ph) ((float)SINE[(uint32_t)(int32_t)((ph) * 256.0f + 1024.0f) & 255u] * (1.0f / 127.0f))

static inline void hair_rgb(uint32_t vi, float px, float py, float light, int32_t *r, int32_t *g, int32_t *b)
{
    int32_t l = (int32_t)((light * (0.95f + 0.05f * STRAND(px * 0.043f + py * 0.012f))
                           + 0.028f * STRAND(px * 0.17f - py * 0.016f)) * 1024.0f);
    *r = (HAIR[vi][0] * l) >> 10;
    *g = (HAIR[vi][1] * l) >> 10;
    *b = (HAIR[vi][2] * l) >> 10;
}

/* One finished pixel: lit, and mixed with what is there at a soft edge. */
static inline void put_px(uint16_t *d, int32_t r, int32_t g, int32_t b, float a, const int32_t lit[2], int swap_be)
{
    r = (r * lit[0]) >> 10;
    g = (g * lit[0]) >> 10;
    b = (b * lit[1]) >> 10;
    if (a < 0.996f) {
        int32_t br, bg, bb;
        unpack565(*d, swap_be, &br, &bg, &bb);
        blend_rgb(&br, &bg, &bb, r, g, b, a);
        r = br; g = bg; b = bb;
    }
    *d = pack565(r, g, b, swap_be);
}

/* Half the width of a face at height py; *ry its half height on that side. */
static inline float face_rx(const mgfx_prep_t *p, float py, float *ry)
{
    float hy;
    if (py <= 0.0f) {
        *ry = p->fry;
        return p->frx;
    }
    *ry = p->fchin;
    hy = py / p->fchin;
    return p->frx * (1.0f - (p->kind == CDSP_MAN ? 0.13f : p->kind == CDSP_WOMAN ? 0.30f : 0.10f) * hy * hy);
}

/* How far from the middle an ellipse (with e units of soft edge) reaches at height dy; -1 not at all. */
static inline float reach(float dy, float rx, float ry, float e)
{
    float m = 1.0f + e / fm_minf(rx, ry), t = m * m - (dy * dy) / (ry * ry);
    return t > 0.0f ? rx * g_sqrtf(t) : -1.0f;
}

static void face_row(const mgfx_state_t *g, const mgfx_pal_t *pal, const mgfx_prep_t *p, uint32_t vi, float fy,
                     int32_t s[][2], uint32_t n, uint16_t *row, const int32_t lit[2], int swap_be)
{
    const uint32_t kind = p->kind;
    const int man = kind == CDSP_MAN, woman = kind == CDSP_WOMAN, kid = kind == CDSP_KID;
    const float fs = p->fs, inv = p->inv_fs, e = 0.5f * inv + 0.05f, py = (fy - p->fcy) * inv, cx = (float)p->cx;
    float ry, ext = -1.0f, t;
    uint32_t si;
    int32_t x, xl, xr;

    /* the head */
    const float rx = face_rx(p, py, &ry), hy = py / ry, hy2 = hy * hy, irx = 1.0f / rx, rmin = fm_minf(rx, ry), rfs = rmin * fs;
    const float q1 = 1.0f + 0.5f / rfs, q0 = 1.0f - 0.5f / rfs, r2out = q1 * q1, r2in = q0 * q0;
    const float ndy = -0.40f * hy;
    const float in_beard = 1.0f - 5.5f / rmin, r2beard = in_beard * in_beard;
    ext = reach(py, rx, ry, e);

    /* behind it: long hair (or a bob), ears, pigtails */
    const float len = (vi & 1u) ? 66.0f : 40.0f;
    const float wback = 55.0f + (py > 0.0f ? 5.0f * (py / len) : 0.0f) + 1.6f * STRAND(py * 0.045f);
    const int pig = kid && (vi & 1u);
    const float ear_y = kid ? 11.0f : 13.0f, pig_y = py + 6.0f + 2.0f * p->jaw;
    const int ears = !woman && fm_fabsf(py + 1.0f) < ear_y + 1.5f * e + 1.0f;
    const int pigs = pig && fm_fabsf(pig_y) < 17.0f + 2.0f * e + 1.0f;
    const int bows = pig && fm_fabsf(py + 18.0f) < 7.0f + e;
    const float back_l = 0.80f - 0.0026f * (py + 60.0f);
    if (woman)
        ext = fm_maxf(ext, py < -6.0f ? reach(py + 6.0f, 55.0f, 62.0f, e) : py < len + 4.0f + e ? wback + e : -1.0f);
    if (ears) ext = fm_maxf(ext, p->frx + 8.0f + e);
    if (pigs) ext = fm_maxf(ext, 71.0f + e);
    if (bows) ext = fm_maxf(ext, 55.5f + e);

    /* in front of it: the hair, inside an ellipse and above a line */
    const int hair = py < 8.0f;
    const float ox = p->frx + (man ? 4.0f : woman ? 6.0f : 3.0f), ody = py + (woman ? 3.0f : 2.0f);
    const float oy = p->fry + (man ? -2.0f : woman ? 5.0f : 3.0f), iox2 = 1.0f / (ox * ox);
    const int shaped = (man && vi == 2u) || (kid && !(vi & 1u));       /* a quiff, or spikes: its height varies */
    const float ody2 = ody * ody, oyy = ody2 / (oy * oy), omin = fm_minf(ox, oy), ofs = omin * fs;
    const float oq1 = 1.0f + 0.5f / ofs, oq0 = 1.0f - 0.5f / ofs, o2out = oq1 * oq1, o2in = oq0 * oq0;
    const float lit_y = 1.02f - 0.0045f * (py + 62.0f) - 0.07f;
    const float part = (vi & 1u) ? 12.0f : -10.0f, sl = (vi & 1u) ? 0.42f : 0.95f, sr_ = (vi & 1u) ? 0.95f : 0.42f;
    if (hair) ext = fm_maxf(ext, reach(ody, ox, oy + (shaped ? 9.0f : 0.0f), e));

    if (ext < 0.0f)
        return;

    /* which features this row crosses */
    const float ckx = kid ? 29.0f : 27.0f, ckt = kid ? 0.50f : woman ? 0.26f : 0.0f, ckq = 1.0f - (py - 12.0f) * (py - 12.0f) * (1.0f / 150.0f);
    const int cheeks = ckt > 0.0f && ckq > 0.0f;
    const float nw = man ? 8.5f : woman ? 6.0f : 5.5f, ny = kid ? 8.0f : 9.0f, inw2 = 1.0f / (nw * nw), nk = kid ? 0.07f : 0.10f;
    const float n1 = 1.0f - (py - ny) * (py - ny) * (1.0f / 13.0f), n2 = 1.0f - (py - ny + 6.0f) * (py - ny + 6.0f) * 0.030f;
    const int beard = man && py > -1.0f, full = vi == 0u || vi == 3u, lipbeard = man && vi != 2u;
    const float ex = kid ? 20.0f : 18.5f, ey = kid ? -7.0f : -10.0f, ew = kid ? 11.0f : woman ? 9.8f : 8.6f;
    const float eh = fm_maxf((kid ? 11.0f : woman ? 8.0f : 6.4f) * p->eye, 0.0f), dy = py - ey, ir = kid ? 7.4f : woman ? 5.7f : 4.9f;
    const float look = 1.3f * fm_sin_turns(g->idle_time * 0.07f + (float)vi * 0.21f), iew2 = 1.0f / (ew * ew);
    const int eyes = py > -34.0f && py < 14.0f, ball = eyes && eh > 1.3f && fm_fabsf(dy) < eh + 2.5f * e, lids = eyes && dy < 3.0f + e && dy > -eh - 5.0f - e;
    const float bw = man ? 12.5f : 10.5f, bth = man ? 2.4f : kid ? 1.6f : 1.2f, bry = ey - (kid ? 17.0f : 14.0f) - p->brow;
    const int brows = eyes && py > bry - bth - e - 1.0f && py < bry + bw * bw * 0.035f + 1.0f + bth + e;
    const float eyel = ex - fm_maxf(bw, ew + 3.5f), eyer = ex + fm_maxf(bw, ew + 3.5f);
    const int eyerow = ball || lids || brows, lips = fy >= p->lip_y0 && fy <= p->lip_y1;
    const float lipx = 1.18f * p->rx;

    ext = ext * fs + 1.0f;
    xl = p->cx - (int32_t)ext - 1;
    xr = p->cx + (int32_t)ext + 2;

    for (si = 0u; si < n; si++) {
        int32_t xa = s[si][0] > xl ? s[si][0] : xl, xb = s[si][1] < xr ? s[si][1] : xr;
        for (x = xa; x < xb; x++) {
            const float dxp = (float)x - cx, px = dxp * inv, ax = fm_fabsf(px);
            float hh = 0.0f, h = 0.0f, a = 0.0f, r2;
            int32_t cr = 0, cg = 0, cb = 0, tr, tg, tb, hr = 0, hg = 0, hb = 0;

            /* --- the hair in front --- */
            if (hair) {
                float line;
                if (man) {
                    line = ax > p->frx - 7.0f ? -3.0f - py       /* sideburns */
                         : -33.0f - 5.0f * bell((px - 10.0f) * 0.05f) + 2.0f * tri(px * 0.09f) - py;
                } else if (woman) {
                    float d = px - part;
                    line = ax > p->frx - 5.0f ? 8.0f - py : -45.0f + (d < 0.0f ? -d * sl : d * sr_) - py;
                } else {
                    line = -25.0f + 6.0f * tri(px * 0.085f) + (ax > 34.0f ? (ax - 34.0f) * 0.9f : 0.0f) - py;
                }
                hh = line * fs + 0.5f;
                if (hh > 0.0f) {
                    float o;
                    if (shaped) {
                        float up = oy + (man ? 4.0f * bell((px - 14.0f) * 0.022f)
                                             : 9.0f * tri(px * 0.075f + 0.2f) * clamp01(1.3f - ax * 0.026f));
                        r2 = px * px * iox2 + ody2 / (up * up);
                        o = (1.0f - g_sqrtf(r2)) * fm_minf(ox, up) * fs + 0.5f;
                    } else {
                        r2 = px * px * iox2 + oyy;
                        o = r2 <= o2in ? 1.0f : r2 >= o2out ? 0.0f : (1.0f - g_sqrtf(r2)) * ofs + 0.5f;
                    }
                    hh = fm_minf(hh, o);
                    if (hh > 0.0f) {
                        float l = clamp01(lit_y - 0.0035f * px);
                        l += bell((py + 46.0f - px * px * 0.012f) * 0.12f) * 0.22f;
                        hair_rgb(vi, px, py, l, &hr, &hg, &hb);
                        if (hh >= 1.0f && !(bows && ax > 42.0f)) {
                            put_px(row + x, hr, hg, hb, 1.0f, lit, swap_be);
                            continue;
                        }
                    }
                }
            }

            /* --- behind the head, where the head does not hide it --- */
            r2 = px * px * irx * irx + hy2;
            if (r2 > r2in) {
                if (woman) {
                    float d = py < -6.0f ? ell(px, py + 6.0f, 55.0f, 62.0f) : fm_minf(wback - ax, len + 4.0f * STRAND(px * 0.03f + 0.2f) - py);
                    a = cover(d, fs);
                    if (a > 0.0f)
                        hair_rgb(vi, px, py, back_l - 0.30f * clamp01(ax * 0.012f), &cr, &cg, &cb);
                } else {
                    if (ears && ax > p->frx - 11.0f) {
                        a = cover(ell(ax - p->frx + 1.0f, py + 1.0f, 9.0f, ear_y), fs);
                        if (a > 0.0f) {
                            float in = clamp01(ell(ax - p->frx - 1.0f, py + 1.0f, 5.0f, 8.0f) * 0.5f);
                            cr = pal->skin_mid[0] - (int32_t)(12.0f + 46.0f * in);
                            cg = pal->skin_mid[1] - (int32_t)(14.0f + 44.0f * in);
                            cb = pal->skin_mid[2] - (int32_t)(12.0f + 40.0f * in);
                        }
                    }
                    if (pigs && ax > 45.0f) {       /* pigtails */
                        h = cover(ell(ax - 59.0f, pig_y, 12.0f, 17.0f), fs);
                        if (h > 0.0f) {
                            hair_rgb(vi, px, py, 0.98f - 0.016f * (ax - 50.0f), &tr, &tg, &tb);
                            blend_rgb(&cr, &cg, &cb, tr, tg, tb, a > 0.0f ? h : 1.0f);
                            a = fm_maxf(a, h);
                        }
                    }
                }
            }

            /* --- the head --- */
            if (r2 < r2out) {
                float hz = r2 < 1.0f ? g_sqrtf(1.0f - r2) : 0.0f, ndl = -0.26f * px * irx + ndy + 0.86f * hz, rim = 1.0f - hz;
                const uint8_t *c0, *c1;
                int32_t ti;
                h = r2 <= r2in ? 1.0f : clamp01((1.0f - g_sqrtf(r2)) * rfs + 0.5f);
                if (ndl < 0.52f) {
                    c0 = pal->skin_sh; c1 = pal->skin_mid;
                    ti = ndl > 0.0f ? (int32_t)(ndl * (256.0f / 0.52f)) : 0;
                } else {
                    c0 = pal->skin_mid; c1 = pal->skin_hi;
                    ti = ndl < 1.0f ? (int32_t)((ndl - 0.52f) * (256.0f / 0.48f)) : 256;
                }
                tr = SKIN_TINT[vi][0] + c0[0] + (((c1[0] - c0[0]) * ti) >> 8);
                tg = SKIN_TINT[vi][1] + c0[1] + (((c1[1] - c0[1]) * ti) >> 8);
                tb = SKIN_TINT[vi][2] + c0[2] + (((c1[2] - c0[2]) * ti) >> 8);
                if (rim > 0.22f) {
                    int32_t ri = (int32_t)(rim * rim * rim * (0.30f * 1024.0f));
                    tr += (pal->rim[0] * ri) >> 10;
                    tg += (pal->rim[1] * ri) >> 10;
                    tb += (pal->rim[2] * ri) >> 10;
                }

                if (cheeks) {
                    float q = ckq - (ax - ckx) * (ax - ckx) * (1.0f / 150.0f);
                    if (q > 0.0f)
                        blend_rgb(&tr, &tg, &tb, 232, 96, 96, q * ckt);
                }

                /* nose: a lit bridge, a soft shadow under the tip */
                if (ax < 8.6f) {
                    float q = n1 - px * px * inw2;
                    if (q > 0.0f) { tr -= (int32_t)(q * 52.0f); tg -= (int32_t)(q * 46.0f); tb -= (int32_t)(q * 40.0f); }
                    q = n2 - (px + 1.5f) * (px + 1.5f) * nk;
                    if (q > 0.0f) { tr += (int32_t)(q * 26.0f); tg += (int32_t)(q * 24.0f); tb += (int32_t)(q * 22.0f); }
                }

                /* beard and stubble, moustache */
                if (beard) {
                    float bd = py - 6.0f + ax * 0.10f - (ax < 30.0f ? (30.0f - ax) * 0.95f : 0.0f);
                    if (bd > -2.0f) {
                        if (r2 > r2beard)
                            bd = fm_minf(bd, (1.0f - g_sqrtf(r2)) * rmin + 3.0f);
                        if (full) {
                            t = cover(bd, fs * 0.6f);
                            if (t > 0.0f) {
                                int32_t r_, g_, b_;
                                hair_rgb(vi, px * 1.4f, py, 0.70f + 0.18f * hz, &r_, &g_, &b_);
                                blend_rgb(&tr, &tg, &tb, r_, g_, b_, t * 0.92f);
                            }
                        } else if (bd > 0.0f) {
                            blend_rgb(&tr, &tg, &tb, 128, 100, 82, clamp01(bd * 0.12f) * 0.34f);
                        }
                    }
                }
                if (lipbeard && lips && ax < 25.0f) {
                    float top = (p->y_out_top[x - p->x0] - p->fcy) * inv, th = 7.5f * (1.0f - ax * ax * (1.0f / 640.0f));
                    t = cover(fm_minf(py - (top - th) - (ax < 3.0f ? 3.0f - ax : 0.0f), top + 1.2f - py), fs);
                    if (t > 0.0f) {
                        int32_t r_, g_, b_;
                        hair_rgb(vi, px * 1.6f, py, 0.80f, &r_, &g_, &b_);
                        blend_rgb(&tr, &tg, &tb, r_, g_, b_, t);
                    }
                }

                if (eyerow && ax > eyel && ax < eyer) {
                    const float dx = ax - ex, q = 1.0f - dx * dx * iew2;
                    if (ball) {
                        t = cover(ell(dx, dy, ew, eh), fs);
                        if (t > 0.0f) {
                            float lx = px - (px < 0.0f ? -ex : ex) - look, d = g_sqrtf(lx * lx + dy * dy);
                            int32_t wr = 246, wg = 244, wb = 240;
                            blend_rgb(&wr, &wg, &wb, IRIS[vi][0], IRIS[vi][1], IRIS[vi][2], cover(ir - d, fs));
                            blend_rgb(&wr, &wg, &wb, 18, 16, 20, cover(ir * 0.52f - d, fs));
                            d = g_sqrtf((lx + ir * 0.36f) * (lx + ir * 0.36f) + (dy + ir * 0.40f) * (dy + ir * 0.40f));
                            blend_rgb(&wr, &wg, &wb, 255, 255, 255, cover(ir * 0.30f - d, fs));
                            if (dy < -eh * 0.35f) { wr = wr * 7 / 8; wg = wg * 7 / 8; wb = wb * 7 / 8; }   /* the lid's shadow */
                            blend_rgb(&tr, &tg, &tb, wr, wg, wb, t);
                        }
                    }
                    /* the upper lid's line; a woman's lashes */
                    if (lids && fm_fabsf(dx) < ew + 3.5f && (q > 0.0f || (woman && dx > 0.0f))) {
                        float lw = woman ? 2.3f : 1.4f, lid = q > 0.0f ? -g_sqrtf(q) * eh : 0.0f;
                        if (woman && dx > 0.0f) { lid -= dx * 0.16f; lw += dx * 0.11f; }
                        t = cover(lw * 0.5f + 0.2f - fm_fabsf(dy - lid + lw * 0.25f), fs);
                        if (t > 0.0f)
                            blend_rgb(&tr, &tg, &tb, 62, 38, 34, t * 0.92f);
                    }
                    if (brows && fm_fabsf(dx) < bw) {
                        float by = bry + dx * dx * 0.035f + (man ? -dx * 0.05f : 0.0f);
                        t = cover(bth * (1.0f - 0.35f * (dx + bw) / (2.0f * bw)) - fm_fabsf(py - by), fs);
                        if (t > 0.0f) {
                            int32_t r_, g_, b_;
                            hair_rgb(vi, px, py, 0.62f, &r_, &g_, &b_);
                            blend_rgb(&tr, &tg, &tb, r_, g_, b_, t);
                        }
                    }
                }
                if (h >= 1.0f) {
                    cr = tr; cg = tg; cb = tb;
                    a = 1.0f;
                } else {
                    blend_rgb(&cr, &cg, &cb, tr, tg, tb, a > 0.0f ? h : 1.0f);
                    a = fm_maxf(a, h);
                }
            } else {
                h = 0.0f;
            }

            if (hh > 0.0f) {                        /* the soft edge of the hair in front */
                blend_rgb(&cr, &cg, &cb, hr, hg, hb, a > 0.0f ? hh : 1.0f);
                a = fm_maxf(a, hh);
            }
            if (bows) {
                float bx = fm_fabsf(ax - 49.0f);
                t = cover(fm_minf(6.5f - bx, bx * 0.75f + 1.6f - fm_fabsf(py + 18.0f)), fs);
                if (t > 0.0f) {
                    blend_rgb(&cr, &cg, &cb, 226, 62, 92, a > 0.0f ? t : 1.0f);
                    a = fm_maxf(a, t);
                }
            }
            if (a <= 0.004f)
                continue;
            if (lips && h > 0.0f && dxp < lipx && dxp > -lipx)
                lips_pixel(pal, p, x, fy, dxp * p->inv_rx, &cr, &cg, &cb);
            put_px(row + x, cr, cg, cb, a, lit, swap_be);
        }
    }
}

static void robot_row(const mgfx_state_t *g, const mgfx_prep_t *p, uint32_t vi, float fy,
                      int32_t s[][2], uint32_t n, uint16_t *row, const int32_t lit[2], int swap_be)
{
    /* steel, copper, and a small mint one */
    static const uint8_t METAL[CDSP_NKINDS][3] = {{150, 168, 186}, {214, 150, 126}, {120, 204, 176}};
    static const uint8_t LED[CDSP_NKINDS][3] = {{84, 226, 255}, {255, 116, 178}, {255, 214, 84}};
    static const uint8_t BARS[7] = {58, 92, 74, 100, 82, 96, 62};
    const int man = p->kind == CDSP_MAN, woman = p->kind == CDSP_WOMAN, kid = p->kind == CDSP_KID;
    const float fs = p->fs, inv = p->inv_fs, e = 0.5f * inv + 0.05f, py = (fy - p->fcy) * inv, cx = (float)p->cx;
    const uint8_t *mt = METAL[p->kind], *ld = LED[p->kind];
    const float hw = 45.0f, hh = kid ? 46.0f : 53.0f, rad = woman ? 25.0f : kid ? 21.0f : 13.0f, beat = 0.55f + 0.45f * p->beat;
    const int aerial = py < -hh + 2.0f && py > -hh - 23.0f - e, ears = fm_fabsf(py + 6.0f) < 13.0f + e;
    const int jaw = py > 0.0f && py < 53.0f + 13.0f * p->jaw + e, body = fm_fabsf(py) < hh + 1.5f + e;
    const int flat = fm_fabsf(py) <= hh - rad;      /* no round corner in this row */
    const float edge = hh - fm_fabsf(py), seam = fm_fabsf(py + 27.0f) < 0.7f ? 0.72f : 1.0f;
    const int rivets = fm_fabsf(py + 36.0f) < 2.6f, eyes = py < 6.0f && py > -26.0f, mouth = py > 4.0f && jaw;
    const float my = 27.0f + 5.0f * p->jaw, mh = 10.0f + 9.0f * p->jaw, rd = man ? 3.0f : 9.0f, ew = kid ? 13.0f : 12.0f;
    const float eyh = fm_maxf(1.2f, 7.5f * p->eye), eyr = fm_minf(rd, fm_maxf(1.0f, 7.0f * p->eye)), dy = py + 10.0f;
    const float glint = clamp01(p->eye * 2.0f - 0.8f) * beat;
    float bars[7], ext = 0.0f;
    uint32_t si;
    int32_t x, xl, xr, k;

    if (ears) ext = hw + 10.0f + e;
    else if (body || jaw) ext = hw + e;
    else if (aerial) ext = (man ? 0.0f : woman ? 26.0f : 14.0f) + 5.6f + e;
    else return;
    if (mouth)
        for (k = 0; k < 7; k++)
            bars[k] = fm_minf(mh, 1.3f + mh * p->jaw * (float)BARS[k] * 0.0105f
                      * (0.72f + 0.28f * fm_sin_turns(g->idle_time * (2.1f + 0.37f * (float)k) + 0.31f * (float)(k + (int32_t)vi)))) - fm_fabsf(py - my);
    ext = ext * fs + 1.0f;
    xl = p->cx - (int32_t)ext - 1;
    xr = p->cx + (int32_t)ext + 2;

#define PUT(R, G, B, H) do { float h_ = (H); if (h_ > 0.0f) { \
        blend_rgb(&cr, &cg, &cb, (int32_t)(R), (int32_t)(G), (int32_t)(B), a > 0.0f ? h_ : 1.0f); a = fm_maxf(a, h_); } } while (0)

    for (si = 0u; si < n; si++) {
        int32_t xa = s[si][0] > xl ? s[si][0] : xl, xb = s[si][1] < xr ? s[si][1] : xr;
        for (x = xa; x < xb; x++) {
            const float px = ((float)x - cx) * inv, ax = fm_fabsf(px);
            float a = 0.0f, h = -1.0f, d, l, hc = 0.0f;
            int32_t cr = 0, cg = 0, cb = 0;

            if (body) {
                h = flat || ax <= hw - rad ? fm_minf(hw - ax, edge) : rbox(px, py, hw, hh, rad);
                hc = cover(h, fs);
            }
            if (hc < 1.0f) {
                if (aerial) {                       /* one on a man, two on a woman or a child, the tip lit by the voice */
                    d = man ? px : ax - (woman ? 26.0f : 14.0f);
                    PUT(110, 118, 128, cover(fm_minf(1.7f - fm_fabsf(d), py + hh + 15.0f), fs));
                    l = 0.35f + 0.65f * p->beat;
                    PUT((float)ld[0] * l, (float)ld[1] * l, (float)ld[2] * l,
                        cover(5.6f - g_sqrtf(d * d + (py + hh + 17.0f) * (py + hh + 17.0f)), fs));
                }
                if (ears && ax > hw - 6.0f) {       /* bolts */
                    l = (0.74f - 0.02f * py) * 0.7f;
                    PUT((float)mt[0] * l, (float)mt[1] * l, (float)mt[2] * l, cover(rbox(ax - hw - 3.0f, py + 6.0f, 7.0f, 13.0f, 3.0f), fs));
                }
                if (jaw) {                          /* the jaw drops below the head */
                    l = 0.62f - 0.10f * (px + 10.0f) * 0.02f;
                    PUT((float)mt[0] * l, (float)mt[1] * l, (float)mt[2] * l, cover(rbox(px, py - 28.0f - 13.0f * p->jaw, hw - 5.0f, 25.0f, 9.0f), fs));
                }
            }
            if (hc > 0.0f) {
                int32_t li;
                l = 1.02f - 0.0052f * (py + hh) - 0.0030f * (px + hw) + 0.16f * bell((px + py * 0.35f + 30.0f) * 0.075f);
                if (h < 3.2f) l *= 0.66f + 0.10f * fm_maxf(h, 0.0f);       /* the rounded edge */
                l *= seam;
                if (rivets && ax > 33.0f && ax < 39.0f
                    && (ax - 36.0f) * (ax - 36.0f) + (py + 36.0f) * (py + 36.0f) < 2.6f * 2.6f) l *= 0.60f;
                li = (int32_t)(l * 1024.0f);
                if (hc >= 1.0f) {
                    cr = ((mt[0] * li) >> 10) + 10; cg = ((mt[1] * li) >> 10) + 10; cb = ((mt[2] * li) >> 10) + 12;
                    a = 1.0f;
                } else {
                    PUT(((mt[0] * li) >> 10) + 10, ((mt[1] * li) >> 10) + 10, ((mt[2] * li) >> 10) + 12, hc);
                }
            }
            if (a <= 0.0f)
                continue;

            /* eyes: lamps in dark sockets */
            if (eyes && ax < 20.5f + ew && ax > 18.5f - ew) {
                const float dx = ax - 19.5f;
                PUT(20, 24, 32, cover(rbox(dx, dy, ew, 11.0f, rd), fs));
                PUT((float)ld[0] * beat, (float)ld[1] * beat, (float)ld[2] * beat, cover(rbox(dx, dy, ew - 3.5f, eyh, eyr), fs));
                if (glint > 0.0f && dx < 1.0f)
                    PUT(255, 255, 255, cover(2.4f - g_sqrtf((dx + 3.0f) * (dx + 3.0f) + (dy + 2.5f) * (dy + 2.5f)), fs) * glint);
            }
            /* the mouth: a level meter */
            if (mouth && ax < 33.0f) {
                float cell = (px + 28.0f) * (1.0f / 8.0f);
                PUT(16, 19, 26, cover(rbox(px, py - my, 32.0f, mh + 3.0f, 6.0f), fs));
                k = (int32_t)fm_floorf(cell);
                if (k >= 0 && k < 7) {
                    l = 0.60f + 0.40f * p->jaw;
                    PUT((float)ld[0] * l, (float)ld[1] * l, (float)ld[2] * l,
                        cover(fm_minf(2.7f - fm_fabsf(cell - (float)k - 0.5f) * 8.0f, bars[k]), fs));
                }
            }
            put_px(row + x, cr, cg, cb, a, lit, swap_be);
        }
    }
#undef PUT
}
