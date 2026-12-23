/* SPDX-License-Identifier: MIT
 * CHOIR-1 procedural 240x240 RGB565 elastic singing mouths renderer.
 * Sculpted fleshy floating heads with cupid's bow lips, wet lower-lip specular sheen,
 * curved ivory teeth, shaded tongue, and underdamped elastic spring physics. */
#include "mouth_gfx.h"
#include "fastmath.h"

typedef struct {
    const char *name;
    /* Background studio gradient (top center -> bottom / vignette edge) */
    uint8_t bg_top[3];
    uint8_t bg_bot[3];
    uint8_t bg_glow[3];
    /* Fleshy head skin: shadow, mid, highlight */
    uint8_t skin_sh[3];
    uint8_t skin_mid[3];
    uint8_t skin_hi[3];
    /* Rim backlight around head silhouette */
    uint8_t rim[3];
    /* Lips: dark inner, rich mid, upper/specular tint */
    uint8_t lip_dk[3];
    uint8_t lip_mid[3];
    uint8_t lip_hi[3];
    /* Tongue base + highlight */
    uint8_t tng_dk[3];
    uint8_t tng_hi[3];
    /* UI HUD accent */
    uint8_t accent[3];
} mgfx_pal_t;

static const mgfx_pal_t PALS[MGFX_NPALS] = {
    {   /* STUDIO: Adult Swim moody slate-teal backdrop + lifelike rosy silicone flesh */
        "STUDIO",
        { 22,  34,  42}, { 10,  14,  19}, { 46,  68,  80},
        {118,  74,  66}, {214, 152, 134}, {246, 202, 184},
        {112, 154, 170},
        { 86,  24,  30}, {188,  72,  76}, {238, 136, 134},
        {116,  34,  44}, {204,  88,  96},
        {248, 178, 148}
    },
    {   /* VELVET: Deep burgundy theater + warm peach glow */
        "VELVET",
        { 40,  16,  32}, { 14,   6,  14}, { 78,  30,  58},
        {126,  72,  62}, {224, 156, 128}, {252, 210, 182},
        {178,  98, 138},
        { 82,  16,  28}, {194,  54,  70}, {246, 128, 138},
        {112,  26,  42}, {208,  78,  92},
        {255, 186, 124}
    },
    {   /* NOIR: Charcoal chiaroscuro + porcelain pale skin + bold crimson lips */
        "NOIR",
        { 24,  24,  28}, {  8,   8,  10}, { 54,  54,  62},
        { 86,  76,  78}, {188, 172, 170}, {234, 222, 220},
        {138, 144, 158},
        { 72,  10,  16}, {178,  28,  38}, {236,  92,  98},
        { 92,  18,  28}, {176,  56,  68},
        {238,  98, 104}
    },
    {   /* PASTEL: Soft dreamy twilight indigo + warm coral lips */
        "PASTEL",
        { 38,  34,  64}, { 18,  16,  34}, { 78,  68, 118},
        {128,  84,  88}, {226, 168, 158}, {252, 216, 206},
        {162, 148, 224},
        { 98,  34,  48}, {214,  88, 102}, {252, 156, 162},
        {126,  42,  58}, {220, 104, 118},
        {182, 198, 255}
    }
};

static const char *const LAYOUT_NAMES[MGFX_NLAYOUTS] = {"STAGE", "QUARTET"};

/* Draw order: in STAGE mode paint backing voices first (Bass top-center, Alto, Tenor),
 * then big foreground Soprano (3) on top so overlapping silhouettes layer naturally. */
static const uint8_t DRAW_ORDER[MGFX_VOICES] = {0u, 2u, 1u, 3u};

/* Subtle per-voice skin hue shift so the 4 singers feel like distinct quirky individuals. */
static const int8_t SKIN_TINT[MGFX_VOICES][3] = {
    {-10,  -8,  -4}, /* Bass: slightly deeper warm olive-bronze */
    { -4,  -2,   2}, /* Tenor: neutral warm */
    {  6,   4,   6}, /* Alto: slightly fairer */
    {  4,   2,   0}, /* Soprano (Lead): vibrant studio skin */
};

static inline float clamp01(float x) { return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x; }
static inline float smoothstep(float a, float b, float x)
{
    float t = clamp01((x - a) / (b - a));
    return t * t * (3.0f - 2.0f * t);
}

/* Compact C1 bell curve on [-1, 1], zero outside. Much faster than expf. */
static inline float bell(float x)
{
    float a = 1.0f - x * x;
    return a > 0.0f ? a * a : 0.0f;
}

static inline uint16_t pack565(int32_t r, int32_t g, int32_t b, int swap_be)
{
    if (r < 0) r = 0; else if (r > 255) r = 255;
    if (g < 0) g = 0; else if (g > 255) g = 255;
    if (b < 0) b = 0; else if (b > 255) b = 255;
    uint16_t c = (uint16_t)((((uint32_t)r & 0xF8u) << 8)
                          | (((uint32_t)g & 0xFCu) << 3)
                          | (((uint32_t)b) >> 3));
    if (swap_be)
        c = (uint16_t)((c >> 8) | (c << 8));
    return c;
}

static inline void unpack565(uint16_t c, int swap_be, int32_t *r, int32_t *g, int32_t *b)
{
    if (swap_be)
        c = (uint16_t)((c >> 8) | (c << 8));
    *r = (int32_t)((c >> 8) & 0xF8u);
    *g = (int32_t)((c >> 3) & 0xFCu);
    *b = (int32_t)((c << 3) & 0xF8u);
}

static inline void spring_step(mgfx_spring_t *s, float target, float k, float damp, float dt)
{
    float acc = (target - s->pos) * k - s->vel * damp;
    s->vel += acc * dt;
    s->pos += s->vel * dt;
}

void mgfx_init(mgfx_state_t *g)
{
    uint32_t i;
    g->idle_time = 0.0f;
    g->layout = MGFX_LAYOUT_STAGE;
    g->palette = MGFX_PAL_STUDIO;
    g->heads = MGFX_HEAD_FACES;
    for (i = 0u; i < MGFX_VOICES; i++) {
        g->m[i].open.pos = 0.02f;   g->m[i].open.vel = 0.0f;
        g->m[i].width.pos = 0.86f;  g->m[i].width.vel = 0.0f;
        g->m[i].round.pos = 0.35f;  g->m[i].round.vel = 0.0f;
        g->m[i].y_pull.pos = 0.0f;  g->m[i].y_pull.vel = 0.0f;
        g->m[i].tongue.pos = 0.35f; g->m[i].tongue.vel = 0.0f;
        g->m[i].glow.pos = 0.0f;    g->m[i].glow.vel = 0.0f;
        g->m[i].vib = 0.0f;
        g->m[i].scale_cur = 1.0f;
        g->m[i].enabled = 1u;
        g->m[i].kind = i < 2u ? CDSP_MAN : CDSP_WOMAN;
        g->m[i].env = 0.0f;
        g->m[i].lift = 0.0f;
    }
    mgfx_prepare_frame(g);
}

void mgfx_set_style(mgfx_state_t *g, uint8_t layout, uint8_t palette)
{
    g->layout = layout < MGFX_NLAYOUTS ? layout : 0u;
    g->palette = palette < MGFX_NPALS ? palette : 0u;
}

void mgfx_set_heads(mgfx_state_t *g, uint8_t heads)
{
    g->heads = heads < MGFX_NHEADS ? heads : 0u;
}

void mgfx_impulse(mgfx_state_t *g, uint32_t voice_mask, float strength)
{
    uint32_t i;
    strength = fm_clampf(strength, -2.0f, 2.0f);
    for (i = 0u; i < MGFX_VOICES; i++) {
        if (!((voice_mask >> i) & 1u))
            continue;
        g->m[i].open.vel += 2.1f * strength;
        g->m[i].y_pull.vel += 1.6f * strength;
        g->m[i].width.vel -= 0.7f * strength;
    }
}

/* Map vowel (0=OO, 0.25=OH, 0.5=AH, 0.75=EH, 1=EE) to target mouth shape factors. */
static void vowel_shape(float vowel, float *w_out, float *o_mul, float *round_out, float *tongue_out)
{
    /* Cardinal targets:       OO     OH     AH     EH     EE */
    static const float W[5] = {0.48f, 0.68f, 0.96f, 1.12f, 1.18f};
    static const float O[5] = {0.58f, 0.80f, 1.08f, 0.68f, 0.36f};
    static const float R[5] = {1.00f, 0.78f, 0.42f, 0.16f, 0.04f};
    static const float T[5] = {0.36f, 0.26f, 0.14f, 0.68f, 0.96f};
    float p = clamp01(vowel) * 4.0f;
    int i0 = (int)p;
    float f = p - (float)i0;
    if (i0 >= 4) { i0 = 4; f = 0.0f; }
    *w_out = W[i0] + (W[i0 + (i0 < 4)] - W[i0]) * f;
    *o_mul = O[i0] + (O[i0 + (i0 < 4)] - O[i0]) * f;
    *round_out = R[i0] + (R[i0 + (i0 < 4)] - R[i0]) * f;
    *tongue_out = T[i0] + (T[i0 + (i0 < 4)] - T[i0]) * f;
}

void mgfx_step(mgfx_state_t *g, const cdsp_voice_telem_t telem[MGFX_VOICES], float dt)
{
    uint32_t i;
    if (dt <= 0.0f) dt = 0.016f;
    if (dt > 0.033f) dt = 0.033f;
    g->idle_time += dt;
    if (g->idle_time > 1000.0f)
        g->idle_time -= 1000.0f;

    for (i = 0u; i < MGFX_VOICES; i++) {
        mgfx_mouth_t *m = &g->m[i];
        const cdsp_voice_telem_t *t = &telem[i];
        float vw, vom, vr, vt;
        float breath = 0.5f + 0.5f * fm_sin_turns(g->idle_time * (0.21f + (float)i * 0.031f) + (float)i * 0.29f);
        float env = t->enabled ? clamp01(t->env) : 0.0f;
        float str = clamp01(t->stretch_eff);
        float pitch = clamp01(t->pitch_norm);
        float active = smoothstep(0.01f, 0.18f, env);

        vowel_shape(t->vowel_eff, &vw, &vom, &vr, &vt);

        /* Blend resting closed breathing lips toward singing elastic mouth. */
        float tgt_open = (0.012f + 0.020f * breath) * (t->enabled ? 1.0f : 0.0f);
        float sing_open = (0.14f + 0.86f * (0.35f + 0.65f * str)) * vom * (0.55f + 0.55f * env);
        /* Higher pitch pulls the rubber lower lip farther open, matching Adult Swim Choir! */
        sing_open *= (0.86f + 0.28f * pitch);
        tgt_open = tgt_open * (1.0f - active) + clamp01(sing_open) * active;

        /* Closed hum (str near 0) keeps lips nearly sealed even while humming loudly. */
        if (active > 0.01f)
            tgt_open *= (0.12f + 0.88f * fm_sqrtf(str));

        float rest_w = 0.86f + 0.025f * breath;
        float tgt_w = rest_w * (1.0f - active) + (0.86f * (1.0f - str * 0.85f) + vw * (str * 0.85f)) * active;
        float tgt_r = 0.30f * (1.0f - active) + vr * active;
        float tgt_pull = active * (0.20f + 0.62f * tgt_open + 0.24f * pitch);
        float tgt_tng = 0.35f * (1.0f - active) + vt * active;
        float tgt_glow = active * (0.45f + 0.55f * str);

        /* Underdamped rubbery springs — lead feels slightly snappier, bass chunkier. */
        float k_base = (i == 3u) ? 245.0f : (185.0f + (float)i * 18.0f);
        float d_base = (i == 3u) ?  15.5f : ( 14.0f + (float)i * 0.8f);

        spring_step(&m->open, tgt_open, k_base, d_base, dt);
        spring_step(&m->width, tgt_w, k_base * 0.85f, d_base * 1.05f, dt);
        spring_step(&m->round, tgt_r, k_base * 0.80f, d_base * 1.15f, dt);
        spring_step(&m->y_pull, tgt_pull, k_base * 0.72f, d_base * 0.90f, dt);
        spring_step(&m->tongue, tgt_tng, 160.0f, 16.0f, dt);
        spring_step(&m->glow, tgt_glow, 90.0f, 15.0f, dt);

        /* Soft clamp so extreme overshoot never collapses or explodes geometry. */
        m->open.pos = fm_clampf(m->open.pos, 0.0f, 1.18f);
        m->width.pos = fm_clampf(m->width.pos, 0.40f, 1.26f);
        m->round.pos = fm_clampf(m->round.pos, 0.0f, 1.05f);
        m->y_pull.pos = fm_clampf(m->y_pull.pos, -0.15f, 1.20f);
        m->tongue.pos = fm_clampf(m->tongue.pos, 0.0f, 1.0f);
        m->glow.pos = fm_clampf(m->glow.pos, 0.0f, 1.0f);

        m->vib = t->vib_sig * active;
        m->enabled = t->enabled;
        m->kind = t->kind < CDSP_NKINDS ? t->kind : 0u;
        m->env += (env - m->env) * fm_minf(1.0f, dt * 14.0f);
        m->lift += (active * pitch - m->lift) * fm_minf(1.0f, dt * 9.0f);

        float sc_tgt = t->enabled ? 1.0f : 0.86f;
        m->scale_cur += (sc_tgt - m->scale_cur) * (dt * 7.5f);
    }
}

void mgfx_prepare_frame(mgfx_state_t *g)
{
    /* Screen anchors (cx, cy, base_scale, depth_lighting) for 0=B, 1=T, 2=A, 3=S. */
    static const float STAGE_POS[4][4] = {
        {120.0f,  58.0f, 0.56f, 0.76f}, /* 0: Bass — high center back */
        {191.0f,  84.0f, 0.58f, 0.82f}, /* 1: Tenor — upper right */
        { 49.0f,  84.0f, 0.58f, 0.82f}, /* 2: Alto — upper left */
        {120.0f, 156.0f, 1.02f, 1.00f}, /* 3: Soprano (Lead) — big front center */
    };
    static const float QUART_POS[4][4] = {
        { 62.0f, 174.0f, 0.68f, 0.94f}, /* 0: Bass — bottom left */
        {178.0f, 174.0f, 0.68f, 0.94f}, /* 1: Tenor — bottom right */
        { 62.0f,  72.0f, 0.68f, 0.96f}, /* 2: Alto — top left */
        {178.0f,  72.0f, 0.68f, 1.00f}, /* 3: Soprano — top right */
    };
    /* Whole heads: the middle of each face (cx, cy, scale, depth). */
    static const float STAGE_FACE[4][4] = {
        {120.0f,  56.0f, 0.60f, 0.86f},
        {197.0f,  68.0f, 0.62f, 0.90f},
        { 43.0f,  68.0f, 0.62f, 0.90f},
        {120.0f, 158.0f, 0.98f, 1.00f},
    };
    static const float QUART_FACE[4][4] = {
        { 62.0f, 178.0f, 0.74f, 0.96f},
        {178.0f, 178.0f, 0.74f, 0.96f},
        { 62.0f,  74.0f, 0.74f, 0.98f},
        {178.0f,  74.0f, 0.74f, 1.00f},
    };
    const int whole = g->heads != MGFX_HEAD_LIPS;
    uint32_t i;

    for (i = 0u; i < MGFX_VOICES; i++) {
        const float *anchor = (g->layout == MGFX_LAYOUT_QUARTET) ? QUART_POS[i] : STAGE_POS[i];
        const mgfx_mouth_t *m = &g->m[i];
        mgfx_prep_t *p = &g->prep[i];

        float sc = anchor[2] * m->scale_cur;
        float open = clamp01(m->open.pos + m->vib * 0.032f);
        float width = m->width.pos;
        float rnd = clamp01(m->round.pos);
        float pull = m->y_pull.pos;
        float tng = m->tongue.pos;

        /* Subtle head bob & jaw elongation as the elastic mouth stretches open. */
        float stretch_y = open * 24.0f * sc;
        float bob_y = (pull * 4.5f + m->vib * 1.1f) * sc;
        float cx = anchor[0];
        float cy = anchor[1] + bob_y;

        /* Sculpted floating fleshy blob/head behind the lips (elongates vertically when opened!). */
        float head_rx = (56.0f - open * 4.5f + (width - 0.85f) * 6.0f) * sc;
        float head_ry = (44.0f + stretch_y * 0.66f) * sc;
        float head_cy = cy + stretch_y * 0.22f - 2.0f * sc;

        float rx = 38.0f * width * sc;
        if (rx < 10.0f) rx = 10.0f;

        if (whole) {
            float fs = anchor[2] * m->scale_cur;
            const float *fa = (g->layout == MGFX_LAYOUT_QUARTET) ? QUART_FACE[i] : STAGE_FACE[i];
            /* a blink every few seconds, each head in its own time */
            float bt = g->idle_time * (0.23f + 0.031f * (float)i) + 0.37f * (float)i;
            float ph = bt - fm_floorf(bt);
            float blink = ph < 0.035f ? fm_fabsf(ph - 0.0175f) * 57.0f : 1.0f;
            anchor = fa;
            fs = fa[2] * m->scale_cur * (m->kind == CDSP_KID ? 0.86f : 1.0f);
            p->fs = fs;
            p->inv_fs = 1.0f / fs;
            p->frx = m->kind == CDSP_KID ? 48.0f : m->kind == CDSP_MAN ? 47.0f : 44.0f;
            p->fry = m->kind == CDSP_KID ? 54.0f : 60.0f;
            p->fchin = (m->kind == CDSP_KID ? 50.0f : 58.0f) + 15.0f * open;
            p->fcy = fa[1] + bob_y * 0.6f + (m->kind == CDSP_KID ? 7.0f * fa[2] : 0.0f);
            p->eye = blink * (1.0f - 0.45f * open * m->env);
            p->brow = 3.0f * m->lift + 3.0f * open;
            p->jaw = open;
            p->beat = m->env;
            p->kind = m->kind;
            cx = fa[0];
            cy = p->fcy + (m->kind == CDSP_KID ? 24.0f : 27.0f) * fs;
            sc = fs * (m->kind == CDSP_KID ? 0.60f : 0.66f);
            rx = fm_maxf(7.0f, 38.0f * width * sc);
            head_rx = 74.0f * fs;
            head_ry = 80.0f * fs;
            head_cy = p->fcy;
        }

        /* Bounding box around full head with 2px feather margin. */
        int32_t x0 = (int32_t)fm_floorf(cx - head_rx - 2.5f);
        int32_t x1 = (int32_t)fm_floorf(cx + head_rx + 3.5f);
        int32_t y0 = (int32_t)fm_floorf(head_cy - head_ry - 2.5f);
        int32_t y1 = (int32_t)fm_floorf(head_cy + head_ry + 3.5f);

        if (x0 < 0) x0 = 0;
        if (x1 > MGFX_W) x1 = MGFX_W;
        if (x1 - x0 > MGFX_MAX_SPAN) {
            int32_t mid = (x0 + x1) / 2;
            x0 = mid - MGFX_MAX_SPAN / 2;
            x1 = x0 + MGFX_MAX_SPAN;
        }
        if (y0 < 0) y0 = 0;
        if (y1 > MGFX_H) y1 = MGFX_H;

        p->cx = (int32_t)cx;
        p->cy = (int32_t)cy;
        p->x0 = x0;
        p->x1 = x1;
        p->y0 = y0;
        p->y1 = y1;
        p->head_rx = head_rx;
        p->head_ry = head_ry;
        p->head_cy = head_cy;
        p->inv_hrx = 1.0f / fm_maxf(1.0f, head_rx);
        p->inv_hry = 1.0f / fm_maxf(1.0f, head_ry);
        p->rx = rx;
        p->inv_rx = 1.0f / rx;
        p->scale = sc;
        p->depth = anchor[3] * (m->enabled ? 1.0f : 0.62f);
        p->active_glow = m->glow.pos;
        p->enabled = m->enabled;

        /* Upper and lower cavity opening around mouth line.
         * Lower lip stretches much farther downward (the signature Adult Swim Choir pull!). */
        float open_up = (1.0f + open * (9.5f + 2.5f * rnd)) * sc * (open > 0.02f ? 1.0f : open * 50.0f);
        float open_dn = (open * (28.0f + 5.0f * (1.0f - rnd * 0.25f))) * sc;
        p->open_px = open_up + open_dn;

        /* Plump upper & lower lip thickness (slightly fuller on OO pucker, thinner when pulled wide). */
        float up_thick = (8.8f + 2.6f * rnd - 1.6f * open) * sc;
        float dn_thick = (11.8f + 3.2f * rnd - 2.0f * open) * sc;
        if (up_thick < 3.0f * sc) up_thick = 3.0f * sc;
        if (dn_thick < 4.0f * sc) dn_thick = 4.0f * sc;

        /* Corner lift (slight upward smile on EE, relaxed neutral on AH/OO). */
        float smile = (1.0f - rnd) * (0.4f + 0.6f * open) * 4.5f * sc - 1.2f * sc;
        float mouth_y = cy - open_dn * 0.14f;

        int32_t x;
        for (x = x0; x < x1; x++) {
            float nx = ((float)x - cx) * p->inv_rx;
            float u = fm_fabsf(nx);
            int32_t idx = x - x0;

            if (u >= 1.18f) {
                p->y_out_top[idx] = mouth_y;
                p->y_in_top[idx]  = mouth_y;
                p->y_in_bot[idx]  = mouth_y;
                p->y_out_bot[idx] = mouth_y;
                p->y_teeth_top[idx] = mouth_y - 4.0f;
                p->y_teeth_bot[idx] = mouth_y + 4.0f;
                p->y_tongue[idx] = mouth_y + 10.0f;
                continue;
            }

            float u_cl = u < 1.0f ? u : 1.0f;
            float base = 1.0f - u_cl * u_cl; /* smooth arch 1 -> 0 at corners */
            float arch = fm_sqrtf(base);     /* fuller rounded side curve */
            /* Blend between smooth oval and plump round O-ring based on vowel rounding. */
            float cav_curve = base * (1.0f - 0.78f * rnd) + arch * (0.78f * rnd);
            float corner_y = mouth_y - smile * (u_cl * u_cl);

            /* Subtle center tubercle dip on inner upper lip for lifelike anatomy. */
            float tubercle = bell(u * 4.8f) * (1.7f * sc) * (1.0f - 0.60f * open) * (1.0f - 0.45f * rnd);
            float y_it = corner_y - open_up * cav_curve + tubercle;
            float bot_curve = arch * (0.62f + 0.30f * rnd) + base * (0.38f - 0.30f * rnd);
            float y_ib = corner_y + open_dn * bot_curve;
            if (y_ib < y_it) {
                float mid = 0.5f * (y_it + y_ib);
                y_it = mid;
                y_ib = mid;
            }

            /* Sculpted Cupid's bow on outer upper lip (softens smoothly into plump pucker on OO). */
            float bow_amt = 1.0f - 0.55f * rnd;
            float bow_peak = bell((u - 0.27f) * 3.8f) * (0.28f * bow_amt);
            float bow_dip  = bell(u * 5.2f) * (0.18f * bow_amt);
            float lip_env_u = base * 0.32f + arch * 0.68f;
            float y_ot = y_it - up_thick * lip_env_u * (0.88f + bow_peak - bow_dip);

            /* Plump rounded pillow lower lip (fuller toward sides for lush rubbery look). */
            float lip_env_d = base * 0.22f + arch * 0.78f;
            float y_ob = y_ib + dn_thick * lip_env_d * (0.94f + 0.12f * base);

            /* Upper teeth hang behind upper lip; lower teeth peek when opened wide. */
            float teeth_arch = (1.0f - u_cl * u_cl * 0.68f);
            float t_top_show = fm_minf(p->open_px * 0.58f, (6.2f + 2.2f * (1.0f - rnd)) * sc);
            float y_tt = (mouth_y - open_up * 0.72f) + t_top_show * teeth_arch - (1.8f * rnd * sc);

            float t_bot_show = open > 0.42f ? (open - 0.42f) * 7.2f * sc * teeth_arch : 0.0f;
            float y_tb = y_ib - t_bot_show;

            /* Wet pink tongue rising inside lower cavity (height & breadth reflect vowel). */
            float tng_u = u / (0.76f + 0.16f * tng);
            float tng_dome = tng_u < 1.0f ? (1.0f - tng_u * tng_u) : 0.0f;
            float furrow = bell(u * 6.5f) * 1.4f * sc; /* center groove */
            float tng_rise = p->open_px * (0.28f + 0.34f * tng) * fm_sqrtf(tng_dome) - furrow;
            float y_tg = y_ib - fm_maxf(0.0f, tng_rise) + 1.5f * sc;

            p->y_out_top[idx] = y_ot;
            p->y_in_top[idx]  = y_it;
            p->y_in_bot[idx]  = y_ib;
            p->y_out_bot[idx] = y_ob;
            p->y_teeth_top[idx] = y_tt;
            p->y_teeth_bot[idx] = y_tb;
            p->y_tongue[idx] = y_tg;
        }
    }
}

static inline void blend_rgb(int32_t *r, int32_t *g, int32_t *b,
                             int32_t sr, int32_t sg, int32_t sb, float a)
{
    int32_t ai = (int32_t)(clamp01(a) * 256.0f);
    int32_t ia = 256 - ai;
    *r = (*r * ia + sr * ai) >> 8;
    *g = (*g * ia + sg * ai) >> 8;
    *b = (*b * ia + sb * ai) >> 8;
}

#include "faces.inc"

void mgfx_render_band(const mgfx_state_t *g, uint16_t *dst, int32_t band_y, int32_t band_h, int swap_be)
{
    const mgfx_pal_t *pal = &PALS[g->palette < MGFX_NPALS ? g->palette : 0u];
    int32_t y_end = band_y + band_h;
    int32_t y, x;
    uint32_t di;

    if (band_h <= 0)
        return;

    /* 1. Paint smooth moody studio backdrop with radial spotlight vignette + 2x2 Bayer dither. */
    static const int8_t BAYER2[4] = {-3, 2, 3, -2};
    for (y = band_y; y < y_end; y++) {
        uint16_t *row = dst + (uint32_t)(y - band_y) * MGFX_W;
        int32_t ty = (y * 256) / MGFX_H;
        int32_t br0 = pal->bg_top[0] + (((int32_t)pal->bg_bot[0] - pal->bg_top[0]) * ty >> 8);
        int32_t bg0 = pal->bg_top[1] + (((int32_t)pal->bg_bot[1] - pal->bg_top[1]) * ty >> 8);
        int32_t bb0 = pal->bg_top[2] + (((int32_t)pal->bg_bot[2] - pal->bg_top[2]) * ty >> 8);
        int32_t dy = y - 108;
        int32_t dy2 = dy * dy;
        int32_t by = (y & 1) << 1;

        for (x = 0; x < MGFX_W; x++) {
            int32_t dx = x - 120;
            int32_t d2 = dx * dx + dy2;
            int32_t glow = 256 - (d2 >> 7); /* radius ~180 px soft studio key pool */
            if (glow < 0) glow = 0;
            int32_t dth = BAYER2[by | (x & 1)];
            int32_t r = br0 + (((int32_t)pal->bg_glow[0] - br0) * glow >> 9) + dth;
            int32_t gv = bg0 + (((int32_t)pal->bg_glow[1] - bg0) * glow >> 9) + (dth >> 1);
            int32_t b = bb0 + (((int32_t)pal->bg_glow[2] - bb0) * glow >> 9) + dth;
            row[x] = pack565(r, gv, b, swap_be);
        }
    }

    /* 2. Paint each floating elastic head + mouth back-to-front, clipped to [band_y, y_end). */
    for (di = 0u; di < MGFX_VOICES; di++) {
        uint32_t vi = DRAW_ORDER[di];
        const mgfx_prep_t *p = &g->prep[vi];
        int32_t ry0 = p->y0 > band_y ? p->y0 : band_y;
        int32_t ry1 = p->y1 < y_end ? p->y1 : y_end;
        if (ry0 >= ry1 || p->x0 >= p->x1)
            continue;

        /* Slight illumination lift while this voice is actively singing! */
        float lit_mul = p->depth * (0.92f + 0.14f * p->active_glow);
        int32_t tr_off = SKIN_TINT[vi][0];
        int32_t tg_off = SKIN_TINT[vi][1];
        int32_t tb_off = SKIN_TINT[vi][2];
        float aa_px = 1.35f;
        /* Whose lips: a man's are close to his skin, a child's small and pink. */
        mgfx_pal_t own = PALS[g->palette < MGFX_NPALS ? g->palette : 0u];
        const mgfx_pal_t *pal = &own;
        const int whole = g->heads != MGFX_HEAD_LIPS;
        if (whole && p->kind != CDSP_WOMAN) {
            int32_t w = p->kind == CDSP_MAN ? 150 : 90, q;
            for (q = 0; q < 3; q++) {
                own.lip_dk[q] = (uint8_t)((own.lip_dk[q] * (256 - w) + own.skin_sh[q] * w) >> 8);
                own.lip_mid[q] = (uint8_t)((own.lip_mid[q] * (256 - w) + own.skin_mid[q] * w * 7 / 8) >> 8);
                own.lip_hi[q] = (uint8_t)((own.lip_hi[q] * (256 - w) + own.skin_hi[q] * w * 7 / 8) >> 8);
            }
        }

        for (y = ry0; y < ry1; y++) {
            uint16_t *row = dst + (uint32_t)(y - band_y) * MGFX_W;
            float fy = (float)y;
            float hy = (fy - p->head_cy) * p->inv_hry;
            float hy2 = hy * hy;
            if (!whole && hy2 >= 1.09f)
                continue;

            for (x = p->x0; x < p->x1; x++) {
                float hx = ((float)x - (float)p->cx) * p->inv_hrx;
                float r2 = hx * hx + hy2;
                int32_t sr, sg, sb;
                float head_alpha = 1.0f;
                int mouth = 1;
                if (whole) {
                    head_alpha = g->heads == MGFX_HEAD_ROBOTS
                                 ? robot_pixel(g, p, vi, (float)x, fy, &sr, &sg, &sb)
                                 : face_pixel(g, pal, p, vi, (float)x, fy, &sr, &sg, &sb, &mouth);
                    if (head_alpha <= 0.004f)
                        continue;
                    if (g->heads == MGFX_HEAD_ROBOTS)
                        mouth = 0;
                    goto features;
                }
                if (r2 >= 1.08f)
                    continue;

                /* Soft anti-aliased head/pillow silhouette. */
                if (r2 > 0.90f) {
                    head_alpha = clamp01((1.06f - r2) * 6.25f);
                    if (head_alpha <= 0.004f)
                        continue;
                }

                /* Fake 3D sphere normal (hx, hy, hz) with overhead-left studio key light. */
                float hz = r2 < 1.0f ? fm_sqrtf(1.0f - r2) : 0.0f;
                float ndl = clamp01(-0.24f * hx - 0.56f * hy + 0.80f * hz);
                /* Subtle rubbery sheen on upper cheeks / brow. */
                float spec_skin = ndl > 0.78f ? (ndl - 0.78f) * (ndl - 0.78f) * 3.8f : 0.0f;
                /* Soft cool backlight rim along silhouette edge. */
                float rim = (1.0f - hz);
                rim = rim * rim * rim * (0.35f + 0.45f * clamp01(-hy + 0.35f));

                /* Smooth 3-stop skin shading: shadow -> mid -> highlight. */
                if (ndl < 0.52f) {
                    float t = ndl * (1.0f / 0.52f);
                    sr = (int32_t)(pal->skin_sh[0] + (pal->skin_mid[0] - pal->skin_sh[0]) * t);
                    sg = (int32_t)(pal->skin_sh[1] + (pal->skin_mid[1] - pal->skin_sh[1]) * t);
                    sb = (int32_t)(pal->skin_sh[2] + (pal->skin_mid[2] - pal->skin_sh[2]) * t);
                } else {
                    float t = (ndl - 0.52f) * (1.0f / 0.48f);
                    sr = (int32_t)(pal->skin_mid[0] + (pal->skin_hi[0] - pal->skin_mid[0]) * t);
                    sg = (int32_t)(pal->skin_mid[1] + (pal->skin_hi[1] - pal->skin_mid[1]) * t);
                    sb = (int32_t)(pal->skin_mid[2] + (pal->skin_hi[2] - pal->skin_mid[2]) * t);
                }
                sr += tr_off + (int32_t)(spec_skin * 34.0f + rim * (float)pal->rim[0] * 0.42f);
                sg += tg_off + (int32_t)(spec_skin * 28.0f + rim * (float)pal->rim[1] * 0.42f);
                sb += tb_off + (int32_t)(spec_skin * 24.0f + rim * (float)pal->rim[2] * 0.42f);

            features:;
                /* Evaluate mouth features for this column. */
                int32_t idx = x - p->x0;
                float nx = ((float)x - (float)p->cx) * p->inv_rx;
                float u = fm_fabsf(nx);

                if (mouth && u < 1.18f) {
                    float y_ot = p->y_out_top[idx];
                    float y_it = p->y_in_top[idx];
                    float y_ib = p->y_in_bot[idx];
                    float y_ob = p->y_out_bot[idx];

                    /* Subtle philtrum indent above cupid's bow. */
                    if (fy < y_ot && fy > y_ot - 13.0f * p->scale && u < 0.24f) {
                        float pf = bell(u * 4.5f) * clamp01(1.0f - (y_ot - fy) / (13.0f * p->scale));
                        sr -= (int32_t)(pf * 16.0f);
                        sg -= (int32_t)(pf * 13.0f);
                        sb -= (int32_t)(pf * 11.0f);
                    }

                    /* Soft ambient-occlusion shadow under the plump lower lip (gives instant 3D pop!). */
                    if (fy >= y_ob && fy < y_ob + 10.0f * p->scale && u < 0.96f) {
                        float sh = (1.0f - (fy - y_ob) / (10.0f * p->scale)) * (1.0f - u * u);
                        float sf = 1.0f - sh * 0.36f;
                        sr = (int32_t)((float)sr * sf);
                        sg = (int32_t)((float)sg * sf);
                        sb = (int32_t)((float)sb * sf);
                    }

                    /* Cheek dimple crease hugging the outer mouth corners. */
                    if (u > 0.84f && u < 1.16f) {
                        float dy_c = fm_fabsf(fy - 0.5f * (y_it + y_ib));
                        float rad_c = 6.5f * p->scale;
                        if (dy_c < rad_c) {
                            float df = bell((u - 1.0f) * 6.0f) * (1.0f - dy_c / rad_c);
                            float sf = 1.0f - df * 0.38f;
                            sr = (int32_t)((float)sr * sf);
                            sg = (int32_t)((float)sg * sf);
                            sb = (int32_t)((float)sb * sf);
                        }
                    }

                    /* Inside the outer lip envelope (with soft 1.35px anti-aliased vermilion edge). */
                    if (u < 1.04f && fy >= y_ot - aa_px && fy <= y_ob + aa_px) {
                        float corner_fade = u > 0.92f ? clamp01((1.03f - u) * 9.0f) : 1.0f;
                        float edge_top = clamp01((fy - (y_ot - aa_px)) / (aa_px * 1.4f));
                        float edge_bot = clamp01(((y_ob + aa_px) - fy) / (aa_px * 1.4f));
                        float lip_cov = fm_minf(edge_top, edge_bot) * corner_fade;

                        int32_t mr = sr, mg = sg, mb = sb;
                        float cav_h = y_ib - y_it;

                        if (cav_h > 0.6f && fy > y_it && fy < y_ib && u < 0.90f) {
                            /* --- ORAL CAVITY (throat, teeth, wet tongue) --- */
                            float v_cav = (fy - y_it) / cav_h; /* 0 = under upper lip, 1 = above lower lip */
                            /* Deep crimson-black throat gradient (darkest toward upper-middle back). */
                            float depth_c = (1.0f - u * u * 0.55f) * (0.35f + 0.65f * bell((v_cav - 0.42f) * 1.6f));
                            mr = (int32_t)(52.0f - 40.0f * depth_c);
                            mg = (int32_t)(12.0f - 10.0f * depth_c);
                            mb = (int32_t)(18.0f - 14.0f * depth_c);

                            float y_tt = p->y_teeth_top[idx];
                            float y_tb = p->y_teeth_bot[idx];
                            float y_tg = p->y_tongue[idx];

                            /* Wet curved pink tongue inside lower half. */
                            if (fy >= y_tg && u < 0.86f) {
                                float tv = clamp01((fy - y_tg) / fm_maxf(3.0f, y_ib - y_tg));
                                float arch_l = clamp01(1.0f - u * u * 0.95f);
                                float crest = bell((tv - 0.24f) * 1.85f) * arch_l;
                                float sulcus = bell(u * 9.0f) * 0.22f * (1.0f - tv * 0.5f);
                                float tl = clamp01(0.28f + 0.68f * crest - sulcus - tv * 0.24f);
                                int32_t tnr = (int32_t)(pal->tng_dk[0] + (pal->tng_hi[0] - pal->tng_dk[0]) * tl);
                                int32_t tng = (int32_t)(pal->tng_dk[1] + (pal->tng_hi[1] - pal->tng_dk[1]) * tl);
                                int32_t tnb = (int32_t)(pal->tng_dk[2] + (pal->tng_hi[2] - pal->tng_dk[2]) * tl);
                                /* Subtle wet specular glint on tongue dome. */
                                if (crest > 0.62f) {
                                    float sp = (crest - 0.62f) * (crest - 0.62f) * 145.0f;
                                    tnr += (int32_t)sp; tng += (int32_t)(sp * 0.78f); tnb += (int32_t)(sp * 0.82f);
                                }
                                float ta = clamp01((fy - y_tg) * 0.85f);
                                blend_rgb(&mr, &mg, &mb, tnr, tng, tnb, ta);
                            }

                            /* Upper ivory teeth with soft dental arch falloff & delicate tooth seams. */
                            if (fy <= y_tt + 1.0f && u < 0.78f && y_tt > y_it + 0.6f) {
                                float tooth_pos = fm_fabsf(nx * 3.85f); /* ~7-8 visible front teeth */
                                float frac = tooth_pos - fm_floorf(tooth_pos);
                                float seam_d = fm_minf(frac, 1.0f - frac);
                                float seam = seam_d < 0.14f ? (0.14f - seam_d) * 2.1f : 0.0f;
                                /* Curved bottom scallop of each tooth tip. */
                                float tip_cut = (y_tt - seam * 1.15f * p->scale);
                                if (fy <= tip_cut + 0.8f) {
                                    float lip_sh = clamp01((fy - y_it) / (3.4f * p->scale));
                                    float side_sh = clamp01(1.0f - u * u * 1.15f);
                                    float lum = (0.58f + 0.42f * lip_sh) * (0.48f + 0.52f * side_sh) * (1.0f - seam * 0.24f);
                                    int32_t tr = (int32_t)(244.0f * lum);
                                    int32_t tg = (int32_t)(234.0f * lum);
                                    int32_t tb = (int32_t)(218.0f * lum);
                                    float ta = clamp01((tip_cut + 0.8f - fy) * 1.1f)
                                             * clamp01((0.78f - u) * 7.0f);
                                    blend_rgb(&mr, &mg, &mb, tr, tg, tb, ta);
                                }
                            }

                            /* Lower teeth peeking when mouth stretched wide. */
                            if (fy >= y_tb - 0.6f && u < 0.66f && y_tb < y_ib - 0.8f) {
                                float tooth_pos = fm_fabsf(nx * 4.6f);
                                float frac = tooth_pos - fm_floorf(tooth_pos);
                                float seam_d = fm_minf(frac, 1.0f - frac);
                                float seam = seam_d < 0.14f ? (0.14f - seam_d) * 1.8f : 0.0f;
                                float lip_sh = clamp01((y_ib - fy) / (3.0f * p->scale));
                                float side_sh = clamp01(1.0f - u * u * 1.35f);
                                float lum = (0.46f + 0.36f * lip_sh) * (0.46f + 0.54f * side_sh) * (1.0f - seam * 0.22f);
                                float ta = clamp01((fy - (y_tb - 0.6f)) * 1.1f)
                                         * clamp01((0.66f - u) * 7.0f);
                                blend_rgb(&mr, &mg, &mb, (int32_t)(232.0f * lum),
                                          (int32_t)(220.0f * lum), (int32_t)(204.0f * lum), ta);
                            }

                            /* Dark subtle inner lip occlusion line right at y_it & y_ib. */
                            float occ_t = clamp01((fy - y_it) / (1.8f * p->scale));
                            if (occ_t < 1.0f) {
                                mr = (int32_t)((float)mr * (0.45f + 0.55f * occ_t));
                                mg = (int32_t)((float)mg * (0.45f + 0.55f * occ_t));
                                mb = (int32_t)((float)mb * (0.45f + 0.55f * occ_t));
                            }
                        } else if (fy <= 0.5f * (y_it + y_ib)) {
                            /* --- UPPER LIP (angled gently downward -> softer darker midtone + bow rim) --- */
                            float th = fm_maxf(1.2f, y_it - y_ot);
                            float lv = clamp01((fy - y_ot) / th); /* 0 = outer bow, 1 = inner crease */
                            float side = clamp01(1.0f - u * u * 0.65f);
                            float shade = (0.76f - 0.52f * lv * lv) * (0.62f + 0.38f * side);
                            mr = (int32_t)(pal->lip_dk[0] + (pal->lip_mid[0] - pal->lip_dk[0]) * shade);
                            mg = (int32_t)(pal->lip_dk[1] + (pal->lip_mid[1] - pal->lip_dk[1]) * shade);
                            mb = (int32_t)(pal->lip_dk[2] + (pal->lip_mid[2] - pal->lip_dk[2]) * shade);
                            /* Fine glossy highlight along cupid's bow ridge. */
                            float ridge = bell((lv - 0.16f) * 4.5f) * bell(u * 1.9f);
                            if (ridge > 0.05f) {
                                mr += (int32_t)(ridge * 46.0f);
                                mg += (int32_t)(ridge * 38.0f);
                                mb += (int32_t)(ridge * 36.0f);
                            }
                            /* Closed-lip parting line shadow when mouth is shut. */
                            if (cav_h <= 0.9f && lv > 0.78f) {
                                float line = (lv - 0.78f) * (1.0f / 0.22f) * side;
                                float sf = 1.0f - line * 0.68f;
                                mr = (int32_t)((float)mr * sf);
                                mg = (int32_t)((float)mg * sf);
                                mb = (int32_t)((float)mb * sf);
                            }
                        } else {
                            /* --- LOWER LIP (plump curved pillow catching bright wet studio sheen!) --- */
                            float th = fm_maxf(1.2f, y_ob - y_ib);
                            float lv = clamp01((fy - y_ib) / th); /* 0 = inner wet rim, 1 = outer chin edge */
                            float side = clamp01(1.0f - u * u * 0.60f);
                            /* Cylinder shading peaking around lv = 0.34. */
                            float cyl = bell((lv - 0.34f) * 1.48f) * (0.58f + 0.42f * side);
                            if (cyl < 0.55f) {
                                float t = cyl * (1.0f / 0.55f);
                                mr = (int32_t)(pal->lip_dk[0] + (pal->lip_mid[0] - pal->lip_dk[0]) * t);
                                mg = (int32_t)(pal->lip_dk[1] + (pal->lip_mid[1] - pal->lip_dk[1]) * t);
                                mb = (int32_t)(pal->lip_dk[2] + (pal->lip_mid[2] - pal->lip_dk[2]) * t);
                            } else {
                                float t = (cyl - 0.55f) * (1.0f / 0.45f);
                                mr = (int32_t)(pal->lip_mid[0] + (pal->lip_hi[0] - pal->lip_mid[0]) * t);
                                mg = (int32_t)(pal->lip_mid[1] + (pal->lip_hi[1] - pal->lip_mid[1]) * t);
                                mb = (int32_t)(pal->lip_mid[2] + (pal->lip_hi[2] - pal->lip_mid[2]) * t);
                            }
                            /* Wet glossy specular highlight band (shifted gently toward left key light). */
                            float sp_y = bell((lv - 0.28f) * 4.2f);
                            float sp_x = bell((nx + 0.10f) * 1.75f);
                            /* Subtle fine vertical lip-grain break in the gloss. */
                            float grain = 0.80f + 0.20f * fm_sin_turns(nx * 11.0f);
                            float spec = sp_y * sp_x * grain;
                            if (spec > 0.04f) {
                                float s2 = spec * spec;
                                mr += (int32_t)(spec * 52.0f + s2 * 108.0f);
                                mg += (int32_t)(spec * 46.0f + s2 * 102.0f);
                                mb += (int32_t)(spec * 48.0f + s2 * 104.0f);
                            }
                            if (cav_h <= 0.9f && lv < 0.18f) {
                                float line = (0.18f - lv) * (1.0f / 0.18f) * side;
                                float sf = 1.0f - line * 0.62f;
                                mr = (int32_t)((float)mr * sf);
                                mg = (int32_t)((float)mg * sf);
                                mb = (int32_t)((float)mb * sf);
                            }
                        }

                        blend_rgb(&sr, &sg, &sb, mr, mg, mb, lip_cov);
                    }
                }

                /* Apply perspective depth/activity brightness (with slight cool atmospheric tint for back row). */
                if (lit_mul < 0.99f || lit_mul > 1.01f) {
                    sr = (int32_t)((float)sr * lit_mul);
                    sg = (int32_t)((float)sg * lit_mul);
                    sb = (int32_t)((float)sb * (lit_mul * (vi < 3u && g->layout == MGFX_LAYOUT_STAGE ? 1.06f : 1.0f)));
                }

                if (head_alpha < 0.996f) {
                    int32_t br, bg, bb;
                    unpack565(row[x], swap_be, &br, &bg, &bb);
                    blend_rgb(&br, &bg, &bb, sr, sg, sb, head_alpha);
                    row[x] = pack565(br, bg, bb, swap_be);
                } else {
                    row[x] = pack565(sr, sg, sb, swap_be);
                }
            }
        }
    }
}

void mgfx_darken_rect(uint16_t *dst, int32_t band_y, int32_t band_h,
                      int32_t rx, int32_t ry, int32_t rw, int32_t rh,
                      uint8_t tr, uint8_t tg, uint8_t tb, uint8_t alpha_255, int swap_be)
{
    int32_t x0 = rx < 0 ? 0 : rx;
    int32_t x1 = rx + rw > MGFX_W ? MGFX_W : rx + rw;
    int32_t y0 = ry > band_y ? ry : band_y;
    int32_t y1 = ry + rh < band_y + band_h ? ry + rh : band_y + band_h;
    int32_t a = (int32_t)alpha_255;
    int32_t ia = 255 - a;
    int32_t x, y;

    if (x0 >= x1 || y0 >= y1)
        return;

    for (y = y0; y < y1; y++) {
        uint16_t *row = dst + (uint32_t)(y - band_y) * MGFX_W;
        for (x = x0; x < x1; x++) {
            int32_t r, g, b;
            unpack565(row[x], swap_be, &r, &g, &b);
            r = (r * ia + (int32_t)tr * a) / 255;
            g = (g * ia + (int32_t)tg * a) / 255;
            b = (b * ia + (int32_t)tb * a) / 255;
            row[x] = pack565(r, g, b, swap_be);
        }
    }
}

const char *mgfx_layout_name(uint8_t layout)
{
    return layout < MGFX_NLAYOUTS ? LAYOUT_NAMES[layout] : LAYOUT_NAMES[0];
}

const char *mgfx_palette_name(uint8_t palette)
{
    return palette < MGFX_NPALS ? PALS[palette].name : PALS[0].name;
}

uint16_t mgfx_accent_rgb565(uint8_t palette)
{
    const mgfx_pal_t *p = &PALS[palette < MGFX_NPALS ? palette : 0u];
    return pack565(p->accent[0], p->accent[1], p->accent[2], 0);
}
