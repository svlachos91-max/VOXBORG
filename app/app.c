/* SPDX-License-Identifier: MIT
 * CHOIR-1 — standalone FM-1 vocal ensemble firmware inspired by David Li's Adult Swim Choir.
 * Compiled inside fm1-base's unity build after gfx.c and announce.c. */
#include "fastmath.h"
#include "harmonizer.h"
#include "choir_dsp.h"
#include "mouth_gfx.h"
#include "presets.h"
#include "seq.h"

#define SET_MAGIC 0x43485231u /* "CHR1" */
#define SET_VER 3u            /* 1: without what follows presets[] in settings_t; 2: without eq[] */

enum {
    PG_SING = 0, /* HOME */
    PG_HARM = 1, /* EDIT */
    PG_VOICE = 2,/* ENV */
    PG_VIB = 3,  /* LFO */
    PG_SPACE = 4,/* FX */
    PG_TOUCH = 5,/* GLO */
    PG_TRACK = 6,/* SEQ (nothing held) */
    PG_CHOIR = 7,/* ENV again */
    PG_VOC = 8,  /* FX again */
    PG_LOOK = 9, /* GLO again */
    PG_EQ = 10,  /* FX a third time */
    PG_CHOP = 11,/* SEQ again */
    NPAGES = 12
};

static const char *const PAGE_NAME[NPAGES] = {
    "SING", "HARMONY", "VOICE", "VIBRATO", "SPACE", "TOUCH", "TRACK", "CHOIR", "VOCODER", "LOOK", "VOICE EQ", "SAMPLE"
};
static const uint8_t PAGE_BTN[NPAGES] = {
    B_HOME, B_EDIT, B_ENV, B_LFO, B_FX, B_GLO, B_SEQ, B_ARP, B_FX, B_GLO, B_FX, B_SEQ
};
static const char *const PRS_TGT_NAME[PRS_NTGTS] = {
    "OPEN", "VOWEL", "VIB", "PITCH", "BOTH"
};

/* Who sings and the vocoder, a preset's own. men + women + kids = its voice_count. */
typedef struct {
    uint8_t men, women, kids, size;
    uint8_t voc_mix;         /* 0 = off .. 100 */
    uint8_t voc_src;         /* VOC_SRC_* */
    uint8_t voc_level;       /* 0..100, 50 = as levelled */
    int8_t voc_shift;        /* semitones */
} choir_mix_t;

enum { HEADS_AUTO = 0, HEADS_FACES, HEADS_ROBOTS, HEADS_LIPS, HEADS_N };
static const char *const HEADS_NAME[HEADS_N] = {"AUTO", "FACES", "ROBOTS", "LIPS"};

typedef struct {
    uint32_t magic;
    uint8_t ver;
    int8_t octave;           /* -2 .. +2 */
    uint8_t cur_preset;      /* 0 .. CHOIR_NPRESETS - 1 */
    uint8_t prs_target;      /* PRS_TGT_* */
    uint8_t prs_depth;       /* 0..100 */
    int8_t prs_sens;         /* -5..+5 -> touch_sens() */
    uint8_t vel_depth;       /* 0..100 */
    uint8_t rsv;
    choir_preset_t presets[CHOIR_NPRESETS];
    choir_mix_t mix[CHOIR_NPRESETS];
    uint8_t heads;           /* HEADS_* */
    uint8_t rsv2[3];
    int8_t eq[CHOIR_NPRESETS][VOC_EQS]; /* the vocoder's equalizer, dB, a preset's own */
} settings_t;
#define SET_V1_BYTES ((int)__builtin_offsetof(settings_t, mix))
#define SET_V2_BYTES ((int)__builtin_offsetof(settings_t, eq))

static settings_t set;
static uint8_t set_dirty;

/* Large buffers live in .pool to keep main SRAM lean. */
static cdsp_pool_t dsp_pool PLAT_POOL;
static mgfx_state_t mgfx PLAT_POOL;
static cdsp_t dsp;
static harm_state_t harm;

/* The recorded track: the render plays it, the main loop records and edits it under plat_lock. */
static seq_t seq PLAT_POOL;
static uint8_t seq_io[SEQ_PART_BYTES] PLAT_POOL __attribute__((aligned(4)));
static uint8_t seq_dirty;

/* The voice of the take: what the vocoder said, a frame every vft ticks (about 100 a second), so it follows the
 * tempo with the chords and keeps its pitch. The render writes and reads it. */
#define VREC_MAX 6000u                  /* a minute */
#define VREC_MAGIC 0x31435643u          /* "CVC1" */
static uint8_t vrec[VREC_MAX][VOC_FRAME] PLAT_POOL;
static volatile uint32_t vrec_n;
static volatile uint32_t vrec_ft = 8u;
static uint8_t vrec_peak;
static uint8_t vrec_dirty;
typedef struct { uint32_t magic, n, ft, sum; uint16_t gen, rsv; } vrec_hdr_t;
static uint8_t live_prs[CDSP_VOICES];   /* 0..15, what publish_audio last gave each voice */
static const char *const QUANT_NAME[SEQ_NQ] = {"OFF", "1/4", "1/8", "1/16"};

/* Lock-free main-loop -> audio-ISR snapshot (single writer, single reader). */
typedef struct {
    cdsp_params_t params;
    int8_t notes[CDSP_VOICES];
    uint8_t gate_mask;
    uint8_t enabled_mask;
    uint8_t vel[CDSP_VOICES];
    uint8_t use_lag;
    float v_mod[CDSP_VOICES];
    float s_mod[CDSP_VOICES];
    float vib_mod[CDSP_VOICES];
    float p_mod[CDSP_VOICES];
    uint8_t prs_target;      /* for the track's own pressure */
    float prs_depth;
    uint8_t want_mic;
} audio_snap_t;

static audio_snap_t snap_buf[2];
static volatile uint8_t snap_idx;
static volatile uint32_t snap_seq;
static uint32_t snap_applied;
static volatile uint8_t panic_req;

/* UI / interaction state. */
static struct {
    uint8_t page;
    uint32_t hud_until;
    uint32_t vowel_until;
    uint32_t msg_until;
    char msg[2][24];
    int8_t last_knob;        /* 0..3 for K1..K4 highlight */
    uint32_t knob_until;

    uint32_t keys;
    uint32_t btn;
    uint8_t vel[NKEYS];
    uint8_t prs[NKEYS];
    int32_t last_key;

    /* Long-press timers (0 = not held or already triggered) */
    uint32_t sel_t;
    uint32_t arp_t;
    uint32_t save_t;
    uint32_t play_t;
    uint32_t rec_t;
    uint8_t rec_told;

    /* The track as last seen by the main loop */
    seq_ev_t trk;            /* what it sings */
    uint8_t trk_on;          /* it is heard (playing, no key held) */
    uint8_t trk_state;
    uint32_t trk_pos, trk_onsets;

    /* External MIDI live modulation */
    float midi_bend;         /* -2..+2 st */
    float midi_ch_at;        /* 0..1 channel aftertouch */
    float midi_cc_vowel;     /* -1..+1 (CC1 offset? mapped 0..1 override when active) */
    float midi_cc_stretch;
    uint8_t midi_has_cc1;
    uint8_t midi_has_cc11;
    uint32_t midi_in_count;

    uint32_t last_frame_ms;
    uint32_t last_draw_ms;
    int32_t last_reharm_ok;
} ui;

/* ----------------------------------------------------------- tiny strings --- */
static void s_copy(char *d, uint32_t cap, const char *s)
{
    uint32_t i = 0u;
    if (!cap) return;
    while (i + 1u < cap && s && s[i]) {
        d[i] = s[i];
        i++;
    }
    d[i] = 0;
}

static void s_cat(char *d, uint32_t cap, const char *s)
{
    uint32_t i = 0u, j = 0u;
    if (!cap || !s) return;
    while (i < cap && d[i]) i++;
    while (i + 1u < cap && s[j]) d[i++] = s[j++];
    d[i] = 0;
}

static void s_int(int32_t v, char *b)
{
    char t[12];
    int n = 0;
    uint32_t u = (uint32_t)(v < 0 ? -v : v);
    do t[n++] = (char)('0' + u % 10u);
    while ((u /= 10u) && n < 11);
    if (v < 0) *b++ = '-';
    while (n) *b++ = t[--n];
    *b = 0;
}

static const char *vowel_label(uint8_t v, uint8_t stretch)
{
    if (stretch <= 10u) return "MM";
    if (v < 13u) return "OO";
    if (v < 38u) return "OH";
    if (v < 63u) return "AH";
    if (v < 88u) return "EH";
    return "EE";
}

static inline choir_preset_t *cur_p(void)
{
    return &set.presets[set.cur_preset % CHOIR_NPRESETS];
}

static inline choir_mix_t *cur_m(void)
{
    return &set.mix[set.cur_preset % CHOIR_NPRESETS];
}

static inline int8_t *cur_eq(void)
{
    return set.eq[set.cur_preset % CHOIR_NPRESETS];
}

static void mix_default(choir_mix_t *m, uint32_t voices)
{
    m->men = voices >= 4u ? 2u : voices >= 2u ? 1u : 0u;
    m->women = voices >= 3u ? 2u : 1u;
    m->kids = 0u;
    m->size = 1u;
    m->voc_mix = 0u;
    m->voc_src = VOC_SRC_MIC;
    m->voc_level = 50u;
    m->voc_shift = 0;
}

/* Men take the lowest of the singing slots, children the highest. */
static void mix_kinds(const choir_mix_t *m, uint8_t enabled, uint8_t kind[CDSP_VOICES])
{
    uint32_t v, n = 0u;
    for (v = 0u; v < CDSP_VOICES; v++) {
        if (!((enabled >> v) & 1u)) {
            kind[v] = v < 2u ? CDSP_MAN : CDSP_WOMAN;
            continue;
        }
        kind[v] = n < m->men ? CDSP_MAN : n < (uint32_t)m->men + m->women ? CDSP_WOMAN : CDSP_KID;
        n++;
    }
}

/* A child cannot sing the bass's low C: backing notes too deep for the singer go up an octave, if that stays at or
 * under the melody. */
static int32_t fold_note(int32_t note, int32_t lead, uint32_t slot, uint8_t kind, int choir)
{
    int32_t lo = kind == CDSP_KID ? 57 : kind == CDSP_WOMAN ? 48 : 0;
    if (choir && slot < 3u && note >= 0)
        while (note < lo && note + 12 <= lead)
            note += 12;
    return note;
}

/* --------------------------------------------------------- the microphone --- */
/* RemoteFM1 hands the visitor's audio input over (host/rfm1.c: rfm1_audio_in); on an FM-1 it is what the computer plays
 * to it over USB (plat_usb_audio_in). */
#ifdef PLAT_HOST
#define MIC_NAME "MIC"
#else
#define MIC_NAME "USB"                  /* the FM-1 has no microphone of its own */
#endif
static float mic_buf[APP_BLOCK];
static volatile uint8_t mic_live;       /* there is an input */
#ifdef PLAT_RFM1
#define MIC_FIFO 2048u
static float mic_fifo[MIC_FIFO];
static uint32_t mic_w, mic_r;
void app_audio_in(const int16_t *lr, uint32_t n)
{
    while (n--) {
        mic_fifo[mic_w++ % MIC_FIFO] = ((float)lr[0] + (float)lr[1]) * (0.5f / 32768.0f);
        lr += 2;
    }
    if (mic_w - mic_r > 1024u)
        mic_r = mic_w - 256u;           /* fell behind: back to the shortest delay */
}
void app_audio_in_info(uint32_t state, uint32_t latency)
{
    (void)latency;
    mic_live = state ? 1u : 0u;
    mic_r = mic_w;
}
static const float *mic_take(uint32_t n)
{
    uint32_t i;
    if (!mic_live) return 0;
    if (mic_w - mic_r < n)
        for (i = 0u; i < n; i++) mic_buf[i] = 0.0f;
    else
        for (i = 0u; i < n; i++) mic_buf[i] = mic_fifo[mic_r++ % MIC_FIFO];
    return mic_buf;
}
#else
static const float *mic_take(uint32_t n)
{
    static uint32_t quiet = SEQ_SR;
    const int32_t *in = plat_usb_audio_in();
    uint32_t i, any = 0u;
    if (in)
        for (i = 0u; i < n; i++) {
            any |= (uint32_t)in[2u * i] | (uint32_t)in[2u * i + 1u];
            mic_buf[i] = ((float)in[2u * i] + (float)in[2u * i + 1u]) * (0.5f / 8388608.0f);
        }
    /* A computer that plays nothing sends plain zeros; an open microphone never does. */
    quiet = any ? 0u : quiet < SEQ_SR ? quiet + n : quiet;
    mic_live = in && quiet < SEQ_SR ? 1u : 0u;
    return mic_live ? mic_buf : 0;
}
#endif

/* ------------------------------------------------------- param conversion --- */
static uint8_t count_to_mask(uint8_t cnt)
{
    switch (cnt) {
    case 1: return 0x08u;
    case 2: return 0x09u;
    case 3: return 0x0Du;
    default: return 0x0Fu;
    }
}

static void preset_to_dsp(const choir_preset_t *pr, cdsp_params_t *dp)
{
    float gn = (float)pr->glide * 0.01f;
    float an = (float)pr->attack * 0.01f;
    float rn = (float)pr->release * 0.01f;

    dp->vowel = ui.midi_has_cc1 ? ui.midi_cc_vowel : ((float)pr->vowel * 0.01f);
    dp->stretch = ui.midi_has_cc11 ? ui.midi_cc_stretch : ((float)pr->stretch * 0.01f);
    dp->glide_ms = gn * gn * 500.0f;
    dp->breath = (float)pr->breath * 0.01f;
    dp->head_size = 0.72f + ((float)pr->head_size * 0.01f) * 0.66f;
    dp->attack_ms = 8.0f + an * an * 592.0f;
    dp->release_ms = 40.0f + rn * rn * 1960.0f;
    dp->choir_lag_ms = (float)pr->choir_lag * 1.2f;
    dp->vib_depth = (float)pr->vib_depth * 0.01f;
    dp->vib_rate_hz = 2.5f + ((float)pr->vib_rate * 0.01f) * 5.5f;
    dp->humanize = (float)pr->humanize * 0.01f;
    dp->vib_delay_s = (float)pr->vib_delay * 0.014f;
    dp->rev_mix = (float)pr->rev_mix * 0.01f;
    dp->rev_size = (float)pr->rev_size * 0.01f;
    dp->rev_damp = (float)pr->rev_damp * 0.01f;
    dp->width = (float)pr->width * 0.01f;
    dp->pitch_bend = ui.midi_bend;
    {
        const choir_mix_t *m = cur_m();
        uint32_t k;
        for (k = 0u; k < VOC_EQS; k++)
            dp->voc_eq[k] = cur_eq()[k];
        mix_kinds(m, count_to_mask(pr->voice_count), dp->kind);
        dp->size = m->size;
        dp->voc_src = m->voc_src;
        dp->voc_shift = m->voc_shift;
        dp->voc_mix = (float)m->voc_mix * 0.01f;
        dp->voc_drive = (float)m->voc_level * 0.02f;
        dp->voc_rate = (float)seq.bpm * (2.0f / 60.0f);     /* the robot speaks in eighths */
    }
}

static void look_heads(void)
{
    uint8_t h = set.heads;
    mgfx_set_heads(&mgfx, h == HEADS_LIPS ? MGFX_HEAD_LIPS
                          : h == HEADS_ROBOTS || (h == HEADS_AUTO && cur_m()->voc_mix >= 50u) ? MGFX_HEAD_ROBOTS
                          : MGFX_HEAD_FACES);
}

static void sync_harm_cfg(void)
{
    const choir_preset_t *pr = cur_p();
    harm_cfg_t hc;
    hc.mode = pr->mode;
    hc.key = pr->key;
    hc.style = pr->style;
    hc.surprise = pr->surprise;
    hc.voice_count = pr->voice_count;
    hc.scale_lock = pr->scale_lock;
    harm_set_cfg(&harm, &hc);
    mgfx_set_style(&mgfx, pr->layout, pr->palette);
    look_heads();
}

/* Pressure vp (0..1, depth applied) into a voice's modulations. */
static void prs_to_mods(uint8_t target, float vp, float *vow, float *str, float *vib, float *pit)
{
    *vow = *str = *vib = *pit = 0.0f;
    switch (target) {
    case PRS_TGT_STRETCH: *str = vp * 0.72f; break;
    case PRS_TGT_VOWEL:   *vow = vp * 0.75f; break;
    case PRS_TGT_VIB:     *vib = vp * 0.90f; break;
    case PRS_TGT_PITCH:   *pit = vp; break; /* +1 semitone expressive scoop */
    case PRS_TGT_STRETCH_VOW:
    default:
        *str = vp * 0.62f;
        *vow = vp * 0.55f;
        break;
    }
}

static void track_feed(void);

static void publish_audio(void)
{
    const choir_preset_t *pr = cur_p();
    uint8_t next = (uint8_t)(snap_idx ^ 1u);
    audio_snap_t *s = &snap_buf[next];
    uint32_t v, k;
    float max_p = ui.midi_ch_at;
    float depth = (float)set.prs_depth * 0.01f;

    /* Find strongest active key pressure (in Auto-Choir) for lead & gentle backing follow. */
    for (k = 0u; k < NKEYS; k++) {
        if ((ui.keys >> k) & 1u) {
            float pf = (float)ui.prs[k] * (1.0f / 127.0f);
            if (pf > max_p) max_p = pf;
        }
    }

    preset_to_dsp(pr, &s->params);
    s->gate_mask = harm.out.gate_mask;
    s->enabled_mask = count_to_mask(pr->voice_count);
    s->use_lag = (pr->mode == HARM_MODE_CHOIR) ? 1u : 0u;
    s->prs_target = set.prs_target;
    s->prs_depth = depth;
    s->want_mic = (cur_m()->voc_mix && cur_m()->voc_src == VOC_SRC_MIC) ? 1u : 0u;

    for (v = 0u; v < CDSP_VOICES; v++) {
        float vp = max_p;
        if (pr->mode == HARM_MODE_POLY && harm.poly_raw[v] >= 0) {
            int32_t key_idx = (int32_t)harm.poly_raw[v] - (53 + 12 * set.octave);
            vp = ui.midi_ch_at;
            if (key_idx >= 0 && key_idx < NKEYS && ((ui.keys >> (uint32_t)key_idx) & 1u)) {
                float kp = (float)ui.prs[key_idx] * (1.0f / 127.0f);
                if (kp > vp) vp = kp;
            }
        } else if (pr->mode == HARM_MODE_CHOIR && v < 3u) {
            /* Backing mouths empathetically follow 75% of the lead's mouth stretch! */
            vp = max_p * 0.75f;
        }
        live_prs[v] = (uint8_t)clamp((int32_t)(vp * 15.0f + 0.5f), 0, 15);
        vp *= depth;

        s->notes[v] = harm.out.notes[v];
        s->vel[v] = harm.out.vel[v];
        prs_to_mods(set.prs_target, vp, &s->v_mod[v], &s->s_mod[v], &s->vib_mod[v], &s->p_mod[v]);
    }

    __asm__ volatile("" ::: "memory");
    snap_idx = next;
    snap_seq++;
    track_feed();
}

/* ------------------------------------------------------------------ track --- */
static uint8_t demo_on;                 /* the track is the build's example */
static void track_finish(int play, const char *why)
{
    uint32_t f = plat_lock();
    int ok = seq_finish(&seq, play);
    if (!ok || vrec_peak < 24u)
        vrec_n = 0u;                    /* nobody spoke: the vocoder stays live over the loop */
    plat_unlock(f);
    demo_on = 0u;
    seq_dirty = 1u;
    vrec_dirty = 1u;
    app_say(why ? why : play && ok ? "PLAY" : "RECORDED", !ok ? "EMPTY" : vrec_n ? "CHORDS + VOICE" : "CHORDS");
}

/* The live voices to the take, whenever they change (and while a take waits for its first note). */
static void track_feed(void)
{
    seq_ev_t e;
    uint32_t v, f;
    int full;
    uint8_t st = seq.state;
    if (st != SEQ_ARMED && st != SEQ_REC)
        return;
    e.t = 0u;
    e.prs[0] = (uint8_t)(live_prs[0] | (live_prs[1] << 4));
    e.prs[1] = (uint8_t)(live_prs[2] | (live_prs[3] << 4));
    for (v = 0u; v < SEQ_VOICES; v++) {
        e.note[v] = harm.out.notes[v];
        e.vel[v] = harm.out.vel[v] > 127u ? 127u : harm.out.vel[v];
    }
    e.gf = (uint8_t)((harm.out.gate_mask & 15u) | (cur_p()->mode == HARM_MODE_CHOIR ? SEQ_F_LAG : 0u));
    e.chord = (cur_p()->mode == HARM_MODE_CHOIR && harm.out.chord.root >= 0)
              ? (uint8_t)(((uint32_t)harm.out.chord.root << 4) | harm.out.chord.qual) : SEQ_NO_CHORD;
    f = plat_lock();
    full = seq_feed(&seq, &e);
    plat_unlock(f);
    if (st == SEQ_ARMED && seq.state == SEQ_REC)
        seq_dirty = 1u;
    if (full)
        track_finish(0, "TRACK FULL");
}

static void track_stop(void)
{
    uint32_t f = plat_lock();
    seq_stop(&seq);
    plat_unlock(f);
}

/* What the track does now, one coherent copy for the lights, the mouths and the screen. */
static void track_look(void)
{
    uint32_t f = plat_lock();
    ui.trk = seq.cur;
    ui.trk_state = seq.state;
    ui.trk_pos = seq.pos;
    ui.trk_on = (seq.state == SEQ_PLAY && !harm.out.gate_mask) ? 1u : 0u;
    plat_unlock(f);
    if (ui.trk_onsets != seq.onsets) {
        ui.trk_onsets = seq.onsets;
        if (ui.trk_on)
            mgfx_impulse(&mgfx, (uint8_t)(ui.trk.gf & 15u), 0.45f + 0.55f * ((float)ui.trk.vel[3] * (1.0f / 127.0f)));
    }
}

static int track_get(uint32_t p, uint8_t *buf, uint32_t cap)
{
    return plat_store_load(OBJ_TRACK0 + p, buf, cap);
}

/* The voice is too long for a store object: it has sectors of the data area, its header written last. */
#define VREC_AT ((PLAT_DATA_LO + 0xFFFu) & ~0xFFFu)
static uint32_t vrec_sum(const uint8_t *p, uint32_t n)
{
    uint32_t h = 2166136261u;
    while (n--) h = (h ^ *p++) * 16777619u;
    return h;
}
static int vrec_store(void)
{
    vrec_hdr_t h;
    uint32_t bytes = vrec_n * VOC_FRAME, off;
    if (plat_data_erase(VREC_AT)) return -1;
    if (!bytes) return 0;
    for (off = 0x1000u; off < bytes + 32u; off += 0x1000u)
        if (plat_data_erase(VREC_AT + off)) return -1;
    for (off = 0u; off < bytes; off += 256u)
        if (plat_data_write(VREC_AT + 32u + off, &vrec[0][0] + off, bytes - off < 256u ? bytes - off : 256u)) return -1;
    h.magic = VREC_MAGIC; h.n = vrec_n; h.ft = vrec_ft; h.sum = vrec_sum(&vrec[0][0], bytes); h.gen = 0u; h.rsv = 0u;
    return plat_data_write(VREC_AT, &h, sizeof h) ? -1 : 0;
}
static void vrec_load(void)
{
    const uint8_t *p = plat_data(VREC_AT);
    vrec_hdr_t h;
    uint32_t i;
    vrec_n = 0u;
    if (!p || !seq.n) return;
    for (i = 0u; i < sizeof h; i++) ((uint8_t *)&h)[i] = p[i];
    if (h.magic != VREC_MAGIC || !h.n || h.n > VREC_MAX || h.ft < 4u || h.ft > 400u) return;
    for (i = 0u; i < h.n * VOC_FRAME; i++) (&vrec[0][0])[i] = p[32u + i];
    if (vrec_sum(&vrec[0][0], h.n * VOC_FRAME) != h.sum) return;
    vrec_ft = h.ft;
    vrec_n = h.n;
}

#include "chop.inc"

/* An example track, when the build has one (app/demo_track.inc): there while nothing is recorded, never saved. */
#if defined(__has_include)
#if __has_include("demo_track.inc")
#include "demo_track.inc"
#define HAS_DEMO 1
static int demo_get(uint32_t p, uint8_t *buf, uint32_t cap)
{
    uint32_t i;
    if (p || sizeof DEMO_SEQ > cap) return -1;
    for (i = 0u; i < sizeof DEMO_SEQ; i++) buf[i] = DEMO_SEQ[i];
    return (int)sizeof DEMO_SEQ;
}
#endif
#endif
static int demo_load(void)
{
#ifdef HAS_DEMO
    uint32_t i, f;
    int ok;
    if (seq.n || seq.state != SEQ_IDLE)
        return 0;
    vrec_n = 0u;
    for (i = 0u; i < DEMO_FRAMES * VOC_FRAME; i++)
        (&vrec[0][0])[i] = DEMO_VOICE[i];
    f = plat_lock();
    ok = seq_unpack(&seq, demo_get, seq_io);
    if (ok) {
        vrec_ft = DEMO_FT;
        vrec_n = DEMO_FRAMES;
    }
    plat_unlock(f);
    demo_on = ok ? 1u : 0u;
    return ok;
#else
    return 0;
#endif
}

static int track_save(void)
{
    uint32_t p;
    if (demo_on) {                      /* the example, changed: saved whole, as the player's own */
        demo_on = 0u;
        vrec_dirty = 1u;
    }
    seq.gen++;
    for (p = 0u; p < seq_parts(&seq); p++) {
        uint32_t n = seq_pack(&seq, p, seq_io);
        if (plat_store_save(OBJ_TRACK0 + p, seq_io, n) != 0)
            return -1;
    }
    if (vrec_dirty && vrec_store() != 0)
        return -1;
    vrec_dirty = 0u;
    seq_dirty = 0u;
    return 0;
}

static uint8_t sung_gates(void) { return ui.trk_on ? (uint8_t)(ui.trk.gf & 15u) : harm.out.gate_mask; }

static uint8_t scale_vel(uint32_t raw_vel)
{
    uint32_t d = set.vel_depth; /* 0 = flat 105, 100 = full touch range */
    uint32_t v = (105u * (100u - d) + raw_vel * d) / 100u;
    if (v < 18u) v = 18u;
    if (v > 127u) v = 127u;
    return (uint8_t)v;
}

/* ----------------------------------------------------------- audio render --- */
static struct { uint32_t left; int32_t ph; uint32_t inc; int32_t amp; } clk;

/* The metronome: a short triangle blip that fades out, at the MASTER level, only while recording. */
static void render_click(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    uint32_t i;
    if (seq.click_req) {
        clk.inc = seq.click_req == 2u ? 2900u : 1950u;      /* ~1950 Hz on the bar, ~1310 Hz on the beat */
        clk.amp = seq.click_req == 2u ? 26 : 18;
        clk.ph = 0;
        clk.left = 1024u;
        seq.click_req = 0u;
    }
    for (i = 0u; i < n && clk.left; i++, clk.left--) {
        int32_t tri = clk.ph < 32768 ? clk.ph - 16384 : 49152 - clk.ph;        /* +-16384 */
        int32_t x = ((tri * clk.amp) >> 10) * (int32_t)clk.left;               /* +-426000, 24-bit scale */
        x = (x >> 6) * (int32_t)(master_q12 > 4096u ? 4096u : master_q12) >> 6;
        clk.ph = (clk.ph + (int32_t)clk.inc) & 65535;
        lr[2u * i] = clamp(lr[2u * i] + x, -8388608, 8388607);
        lr[2u * i + 1u] = clamp(lr[2u * i + 1u] + x, -8388608, 8388607);
    }
}

void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    static uint8_t was_track;
    const audio_snap_t *s;
    uint32_t v, sseq, chg;
    uint8_t track;
    int fresh, swap;

    if (panic_req) {
        panic_req = 0u;
        cdsp_panic(&dsp);
    }
    chg = seq_advance(&seq, n);
    sseq = snap_seq;
    fresh = sseq != snap_applied;
    s = &snap_buf[snap_idx];
    snap_applied = sseq;
    if (fresh)
        cdsp_set_params(&dsp, &s->params);

    /* Played keys come first; the track sings on as soon as they are let go. */
    track = (seq.state == SEQ_PLAY && !s->gate_mask) ? 1u : 0u;
    swap = track != was_track;
    was_track = track;
    cdsp_set_modulator(&dsp, s->want_mic && n <= APP_BLOCK ? mic_take(n) : 0);
    if (track && vrec_n) {              /* the take's own voice; a key held gives the live one back */
        uint32_t at = seq.pos / vrec_ft, nv = vrec_n;
        voc_play(&dsp.voc, at < nv ? vrec[at] : 0, at + 1u < nv ? vrec[at + 1u] : 0,
                 (float)(seq.pos - at * vrec_ft) / (float)vrec_ft);
    } else if (!track && chop_on()) {
        chop_play(&dsp.voc, n);
    } else {
        voc_live(&dsp.voc);
    }
    for (v = 0u; v < CDSP_VOICES; v++) {
        uint8_t en = (uint8_t)((s->enabled_mask >> v) & 1u), kind = s->params.kind[v];
        if (track) {
            const int lag = (seq.cur.gf & SEQ_F_LAG) ? 1 : 0;
            const int32_t note = fold_note(seq.cur.note[v], seq.cur.note[3], v, kind, lag);
            if (swap || (chg & SEQ_CHG_VOICE) || dsp.v[v].req_enabled != en || (fresh && note >= 0 && dsp.v[v].lag_note != note))
                cdsp_set_voice(&dsp, v, note, (uint8_t)((seq.cur.gf >> v) & 1u), en, seq.cur.vel[v], lag);
            if (swap || fresh || chg) {
                float vow, str, vib, pit;
                prs_to_mods(s->prs_target, (float)seq_prs(&seq.cur, v) * (1.0f / 15.0f) * s->prs_depth,
                            &vow, &str, &vib, &pit);
                cdsp_set_voice_expr(&dsp, v, vow, str, vib, pit);
            }
        } else if (fresh || swap) {
            cdsp_set_voice(&dsp, v, fold_note(s->notes[v], s->notes[3], v, kind, s->use_lag), (uint8_t)((s->gate_mask >> v) & 1u),
                           en, s->vel[v], s->use_lag);
            cdsp_set_voice_expr(&dsp, v, s->v_mod[v], s->s_mod[v], s->vib_mod[v], s->p_mod[v]);
        }
    }
    cdsp_render(&dsp, lr, n, master_q12);
    {
        static uint8_t was_rec;
        const uint8_t rec = seq.state == SEQ_REC ? 1u : 0u;
        if (rec && !was_rec) {
            vrec_n = 0u;
            vrec_peak = 0u;
            vrec_ft = seq.bpm * 8u / 100u;          /* 480 ticks a beat: about 10 ms */
        }
        was_rec = rec;
        if (rec) {
            const uint32_t at = seq.pos / vrec_ft;
            while (vrec_n <= at && vrec_n < VREC_MAX) {
                uint8_t *q = vrec[vrec_n];
                uint32_t b;
                if (dsp.s_voc > 0.02f) voc_store(&dsp.voc, q);
                else for (b = 0u; b < VOC_FRAME; b++) q[b] = 0u;
                if (q[VOC_BANDS + 1u] > vrec_peak) vrec_peak = q[VOC_BANDS + 1u];
                vrec_n++;
            }
        }
    }
    render_click(lr, n, master_q12);
}

void app_panic(void)
{
    if (seq.state == SEQ_REC)
        track_finish(0, 0);
    track_stop();
    harm_all_notes_off(&harm);
    panic_req = 1u;
    publish_audio();
}

/* --------------------------------------------------------------- settings --- */
static void settings_extras(void)       /* what version 1 did not have */
{
    uint32_t i;
    __builtin_memset(set.eq, 0, sizeof set.eq);
    set.ver = SET_VER;
    set.heads = HEADS_AUTO;
    set.rsv2[0] = set.rsv2[1] = set.rsv2[2] = 0u;
    for (i = 0u; i < CHOIR_NPRESETS; i++)
        mix_default(&set.mix[i], set.presets[i].voice_count);
}

static void settings_defaults(void)
{
    uint32_t i;
    set.magic = SET_MAGIC;
    set.ver = SET_VER;
    set.octave = 0;
    set.cur_preset = 0u;
    set.prs_target = PRS_TGT_STRETCH;
    set.prs_depth = 80u;
    set.prs_sens = 1;
    set.vel_depth = 65u;
    set.rsv = 0u;
    for (i = 0u; i < CHOIR_NPRESETS; i++)
        set.presets[i] = FACTORY_PRESETS[i];
    settings_extras();
}

static int settings_valid(const settings_t *s)
{
    uint32_t i;
    if (s->magic != SET_MAGIC || s->ver != SET_VER || s->heads >= HEADS_N) return 0;
    if (s->octave < -2 || s->octave > 2) return 0;
    if (s->cur_preset >= CHOIR_NPRESETS) return 0;
    if (s->prs_target >= PRS_NTGTS) return 0;
    if (s->prs_depth > 100u || s->vel_depth > 100u) return 0;
    if (s->prs_sens < -5 || s->prs_sens > 5) return 0;
    for (i = 0u; i < CHOIR_NPRESETS; i++) {
        const choir_preset_t *p = &s->presets[i];
        if (p->mode >= HARM_NMODES || p->key >= 12u || p->style >= HARM_NSTYLES) return 0;
        if (p->voice_count < 1u || p->voice_count > 4u) return 0;
        if (p->layout >= MGFX_NLAYOUTS || p->palette >= MGFX_NPALS) return 0;
        if (p->vowel > 100u || p->stretch > 100u || p->rev_mix > 100u) return 0;
        {
            const choir_mix_t *m = &s->mix[i];
            if ((uint32_t)m->men + m->women + m->kids != p->voice_count) return 0;
            if (m->size < 1u || m->size > CDSP_MAX_SIZE || m->voc_mix > 100u || m->voc_level > 100u) return 0;
            uint32_t k;
            if (m->voc_src >= VOC_NSRC || m->voc_shift < -12 || m->voc_shift > 12) return 0;
            for (k = 0u; k < VOC_EQS; k++)
                if (s->eq[i][k] < -VOC_EQ_MAX || s->eq[i][k] > VOC_EQ_MAX) return 0;
        }
    }
    return 1;
}

static void settings_load(void)
{
    int n = plat_store_load(OBJ_SETTINGS, &set, sizeof set);
    if (n == SET_V1_BYTES && set.ver == 1u) {       /* saved before the choir could be chosen: kept, and completed */
        uint32_t i;
        for (i = 0u; i < CHOIR_NPRESETS; i++)
            if (set.presets[i].voice_count < 1u || set.presets[i].voice_count > 4u) set.presets[i].voice_count = 4u;
        settings_extras();
        n = (int)sizeof set;
    } else if (n == SET_V2_BYTES && set.ver == 2u) {        /* before the equalizer: flat */
        set.ver = SET_VER;
        __builtin_memset(set.eq, 0, sizeof set.eq);
        n = (int)sizeof set;
    }
    if (n != (int)sizeof set || !settings_valid(&set))
        settings_defaults();
}

void app_init(void)
{
    settings_load();
    (void)seq_unpack(&seq, track_get, seq_io);
    vrec_load();
    chop_load();
    (void)demo_load();
    harm_init(&harm, 0x2026C401u);
    cdsp_init(&dsp, &dsp_pool, 0x2026C401u);
    mgfx_init(&mgfx);
    sync_harm_cfg();
    publish_audio();
}

/* ----------------------------------------------------------- announcements --- */
void app_say(const char *a, const char *b)
{
    char t[56];
    s_copy(ui.msg[0], sizeof(ui.msg[0]), a ? a : "");
    s_copy(ui.msg[1], sizeof(ui.msg[1]), b ? b : "");
    ui.msg_until = plat_ms() + 1250u;
    if (ann_on()) {
        t[0] = 0;
        s_cat(t, sizeof(t), ui.msg[0]);
        if (ui.msg[1][0]) {
            s_cat(t, sizeof(t), " ");
            s_cat(t, sizeof(t), ui.msg[1]);
        }
        ann_say(t, 0, ANN_NOW);
    }
}

static void speak_status(void)
{
    if (ann_on() && ann_where()) {
        char t[96];
        const choir_preset_t *pr = cur_p();
        t[0] = 0;
        s_cat(t, sizeof(t), APP_NAME ". ");
        s_cat(t, sizeof(t), pr->name);
        s_cat(t, sizeof(t), ". ");
        s_cat(t, sizeof(t), pr->mode == HARM_MODE_POLY ? "POLY" : harm_style_name(pr->style));
        s_cat(t, sizeof(t), ". VOWEL ");
        s_cat(t, sizeof(t), vowel_label(pr->vowel, pr->stretch));
        ann_say(t, 0, ANN_NOW);
    }
    ann_tick(plat_ms());
}

/* ------------------------------------------------------------- MIDI input --- */
static void poll_midi(void)
{
    uint32_t pkt;
    int port;
    int dirty_audio = 0;
    choir_preset_t *pr = cur_p();

    while (plat_midi_in(&pkt, &port)) {
        uint32_t st = (pkt >> 8) & 0xFFu;
        uint32_t d1 = (pkt >> 16) & 0x7Fu;
        uint32_t d2 = (pkt >> 24) & 0x7Fu;
        uint32_t hi = st & 0xF0u;
        (void)port;
        if (st >= 0xF8u)
            continue;
        ui.midi_in_count++;

        if (hi == 0x90u && d2 > 0u) {
            harm_note_on(&harm, (int32_t)d1, scale_vel(d2));
            chop_trig++;
            mgfx_impulse(&mgfx, harm.out.gate_mask, 0.55f + 0.45f * ((float)d2 * (1.0f / 127.0f)));
            dirty_audio = 1;
        } else if (hi == 0x80u || (hi == 0x90u && d2 == 0u)) {
            harm_note_off(&harm, (int32_t)d1);
            dirty_audio = 1;
        } else if (hi == 0xE0u) {
            int32_t pb = (int32_t)((d2 << 7) | d1) - 8192;
            ui.midi_bend = (float)pb * (2.0f / 8192.0f);
            dirty_audio = 1;
        } else if (hi == 0xD0u) {
            ui.midi_ch_at = (float)d1 * (1.0f / 127.0f);
            dirty_audio = 1;
        } else if (hi == 0xA0u) {
            ui.midi_ch_at = (float)d2 * (1.0f / 127.0f);
            dirty_audio = 1;
        } else if (hi == 0xB0u) {
            uint8_t pct = (uint8_t)(d2 * 100u / 127u);
            switch (d1) {
            case 1u:  /* Mod wheel -> Vowel */
                ui.midi_cc_vowel = (float)d2 * (1.0f / 127.0f);
                ui.midi_has_cc1 = 1u;
                pr->vowel = pct;
                dirty_audio = 1;
                break;
            case 2u:  /* Breath controller */
            case 11u: /* Expression -> Stretch/Openness */
                ui.midi_cc_stretch = (float)d2 * (1.0f / 127.0f);
                ui.midi_has_cc11 = 1u;
                pr->stretch = pct;
                dirty_audio = 1;
                break;
            case 5u:  /* Portamento / Glide */
                pr->glide = pct;
                dirty_audio = 1;
                break;
            case 64u: /* Sustain -> Hold/Drone */
                harm_set_hold(&harm, d2 >= 64u ? 1u : 0u);
                dirty_audio = 1;
                break;
            case 71u: /* Breath noise */
                pr->breath = pct;
                dirty_audio = 1;
                break;
            case 91u: /* Reverb mix */
                pr->rev_mix = pct;
                dirty_audio = 1;
                break;
            case 120u:
            case 123u:
                harm_all_notes_off(&harm);
                dirty_audio = 1;
                break;
            default:
                break;
            }
        }
    }
    if (dirty_audio)
        publish_audio();
}

/* ----------------------------------------------------------- knob editing --- */
static uint8_t step_u8(uint8_t cur, int32_t d, int32_t lo, int32_t hi, int32_t mul)
{
    return (uint8_t)clamp((int32_t)cur + d * mul, lo, hi);
}

static void chop_mode(int32_t m)
{
    chop.mode = (uint8_t)clamp(m, 0, CHOP_NMODES - 1);
    chop_dirty = 1u;
    if (chop.mode && !cur_m()->voc_mix) {           /* it is the vocoder that says it */
        cur_m()->voc_mix = 100u;
        set_dirty = 1u;
        look_heads();
    }
}

static void knob_edit(int k, int32_t d)
{
    choir_preset_t *pr = cur_p();
    int32_t now = (int32_t)plat_ms();
    int sync_h = 0;

    ui.last_knob = (int8_t)k;
    ui.knob_until = (uint32_t)now + 700u;
    ui.hud_until = (uint32_t)now + 2600u;

    switch (ui.page) {
    case PG_SING:
        if (k == 0) { pr->vowel = step_u8(pr->vowel, d, 0, 100, 3); ui.midi_has_cc1 = 0u; }
        else if (k == 1) { pr->stretch = step_u8(pr->stretch, d, 0, 100, 3); ui.midi_has_cc11 = 0u; }
        else if (k == 2) pr->glide = step_u8(pr->glide, d, 0, 100, 3);
        else pr->breath = step_u8(pr->breath, d, 0, 100, 3);
        break;
    case PG_HARM:
        if (k == 0) { pr->mode = (uint8_t)((pr->mode + (d > 0 ? 1 : HARM_NMODES - 1)) % HARM_NMODES); sync_h = 1; }
        else if (k == 1) { pr->key = (uint8_t)((pr->key + (d % 12) + 12) % 12); sync_h = 1; }
        else if (k == 2) { pr->style = (uint8_t)((pr->style + (d % HARM_NSTYLES) + HARM_NSTYLES) % HARM_NSTYLES); sync_h = 1; }
        else { pr->surprise = step_u8(pr->surprise, d, 0, 100, 4); sync_h = 1; }
        break;
    case PG_VOICE:
        if (k == 0) pr->head_size = step_u8(pr->head_size, d, 0, 100, 3);
        else if (k == 1) pr->attack = step_u8(pr->attack, d, 0, 100, 3);
        else if (k == 2) pr->release = step_u8(pr->release, d, 0, 100, 3);
        else pr->choir_lag = step_u8(pr->choir_lag, d, 0, 100, 4);
        break;
    case PG_VIB:
        if (k == 0) pr->vib_depth = step_u8(pr->vib_depth, d, 0, 100, 3);
        else if (k == 1) pr->vib_rate = step_u8(pr->vib_rate, d, 0, 100, 3);
        else if (k == 2) pr->humanize = step_u8(pr->humanize, d, 0, 100, 3);
        else pr->vib_delay = step_u8(pr->vib_delay, d, 0, 100, 4);
        break;
    case PG_SPACE:
        if (k == 0) pr->rev_mix = step_u8(pr->rev_mix, d, 0, 100, 3);
        else if (k == 1) pr->rev_size = step_u8(pr->rev_size, d, 0, 100, 3);
        else if (k == 2) pr->rev_damp = step_u8(pr->rev_damp, d, 0, 100, 3);
        else pr->width = step_u8(pr->width, d, 0, 100, 3);
        break;
    case PG_TOUCH:
        if (k == 0) set.prs_target = (uint8_t)((set.prs_target + (d % PRS_NTGTS) + PRS_NTGTS) % PRS_NTGTS);
        else if (k == 1) set.prs_depth = step_u8(set.prs_depth, d, 0, 100, 4);
        else if (k == 2) {
            set.prs_sens = (int8_t)clamp(set.prs_sens + d, -5, 5);
            touch_sens(set.prs_sens);
        } else {
            set.vel_depth = step_u8(set.vel_depth, d, 0, 100, 4);
        }
        break;
    case PG_CHOIR: {
        choir_mix_t *m = cur_m();
        uint8_t *who[3];
        who[0] = &m->men; who[1] = &m->women; who[2] = &m->kids;
        if (k == 3) {
            m->size = step_u8(m->size, d > 0 ? 1 : -1, 1, CDSP_MAX_SIZE, 1);
            break;
        }
        if (d > 0 && *who[k] < 4u) {
            ++*who[k];
            if ((uint32_t)m->men + m->women + m->kids > 4u) {         /* four mouths: the larger other group gives one up */
                uint8_t *a = who[(k + 1) % 3], *b = who[(k + 2) % 3];
                --*(*a >= *b ? a : b);
            }
        } else if (d < 0 && *who[k] && (uint32_t)m->men + m->women + m->kids > 1u) {
            --*who[k];
        }
        pr->voice_count = (uint8_t)(m->men + m->women + m->kids);
        sync_h = 1;
        break;
    }
    case PG_VOC: {
        choir_mix_t *m = cur_m();
        if (k == 0) m->voc_mix = step_u8(m->voc_mix, d, 0, 100, 5);
        else if (k == 1) m->voc_src = d > 0 ? VOC_SRC_ROBOT : VOC_SRC_MIC;
        else if (k == 2) m->voc_level = step_u8(m->voc_level, d, 0, 100, 4);
        else m->voc_shift = (int8_t)clamp(m->voc_shift + d, -12, 12);
        look_heads();
        break;
    }
    case PG_CHOP: {
        static uint32_t t0;             /* START and LENGTH: a hundredth of a second a step, faster when turned faster */
        const uint32_t ago = (uint32_t)now - t0;
        const int32_t fast = d * (ago < 45u ? 8 : ago < 110u ? 3 : 1);
        if (k < 2) t0 = (uint32_t)now;
        if (k == 2) chop_mode(chop.mode + (d > 0 ? 1 : -1));
        else if (k == 3) { chop.speed = step_u8(chop.speed, d, 25, 200, 5); chop_dirty = 1u; }
        else if (!vrec_n) app_say("NO VOICE", "IN THE TRACK");
        else if (k == 0) chop_take((int32_t)chop.start + fast, chop.n ? chop.n : 40);
        else chop_take((int32_t)chop.start, (int32_t)chop.n + fast);
        publish_audio();
        return;
    }
    case PG_EQ:
        cur_eq()[k] = (int8_t)clamp(cur_eq()[k] + d, -VOC_EQ_MAX, VOC_EQ_MAX);
        break;
    case PG_LOOK:
        if (k == 0) set.heads = (uint8_t)clamp(set.heads + (d > 0 ? 1 : -1), 0, HEADS_N - 1);
        else if (k == 1) pr->palette = (uint8_t)clamp(pr->palette + (d > 0 ? 1 : -1), 0, MGFX_NPALS - 1);
        else if (k == 2) pr->layout = (uint8_t)clamp(pr->layout + (d > 0 ? 1 : -1), 0, MGFX_NLAYOUTS - 1);
        sync_h = 1;
        break;
    case PG_TRACK: {
        uint32_t f = plat_lock();
        if (k == 0) seq.bpm = (uint16_t)clamp((int32_t)seq.bpm + d, (int32_t)SEQ_BPM_MIN, (int32_t)SEQ_BPM_MAX);
        else if (k == 1) { seq.quant = step_u8(seq.quant, d > 0 ? 1 : -1, 0, SEQ_NQ - 1, 1); seq_requantize(&seq); }
        else if (k == 2) seq.loop = d > 0 ? 1u : 0u;
        else seq.click = d > 0 ? 1u : 0u;
        plat_unlock(f);
        seq_dirty = 1u;
        publish_audio();                /* (the robot speaks in time) */
        return;
    }
    default:
        break;
    }

    set_dirty = 1u;
    if (sync_h)
        sync_harm_cfg();
    publish_audio();
}

static void knob_info(int page, int k, const char **lbl, char *val, uint32_t cap, int32_t *pct)
{
    const choir_preset_t *pr = cur_p();
    char nb[12];
    val[0] = 0;
    *pct = 0;
    *lbl = "";

    switch (page) {
    case PG_SING:
        if (k == 0) { *lbl = "VOWEL"; s_copy(val, cap, vowel_label(pr->vowel, pr->stretch)); *pct = pr->vowel; }
        else if (k == 1) { *lbl = "OPEN"; s_int(pr->stretch, nb); s_copy(val, cap, nb); s_cat(val, cap, "%"); *pct = pr->stretch; }
        else if (k == 2) {
            int32_t ms = ((int32_t)pr->glide * (int32_t)pr->glide * 500) / 10000;
            *lbl = "GLIDE"; s_int(ms, nb); s_copy(val, cap, nb); s_cat(val, cap, "MS"); *pct = pr->glide;
        } else { *lbl = "BREATH"; s_int(pr->breath, nb); s_copy(val, cap, nb); s_cat(val, cap, "%"); *pct = pr->breath; }
        break;
    case PG_HARM:
        if (k == 0) {
            *lbl = "MODE";
            s_copy(val, cap, pr->mode == HARM_MODE_POLY ? "POLY" : "CHOIR");
            *pct = pr->mode == HARM_MODE_POLY ? 100 : 35;
        } else if (k == 1) {
            *lbl = "KEY"; s_copy(val, cap, harm_key_name(pr->key)); *pct = (int32_t)pr->key * 100 / 11;
        } else if (k == 2) {
            *lbl = "STYLE"; s_copy(val, cap, harm_style_name(pr->style)); *pct = (int32_t)pr->style * 100 / (HARM_NSTYLES - 1);
        } else {
            *lbl = "MOTION"; s_int(pr->surprise, nb); s_copy(val, cap, nb); s_cat(val, cap, "%"); *pct = pr->surprise;
        }
        break;
    case PG_VOICE:
        if (k == 0) {
            int32_t hm = 72 + ((int32_t)pr->head_size * 66) / 100;
            *lbl = "HEAD"; s_int(hm, nb); s_copy(val, cap, nb); s_cat(val, cap, "%"); *pct = pr->head_size;
        } else if (k == 1) {
            int32_t ms = 8 + ((int32_t)pr->attack * (int32_t)pr->attack * 592) / 10000;
            *lbl = "ATTACK"; s_int(ms, nb); s_copy(val, cap, nb); s_cat(val, cap, "MS"); *pct = pr->attack;
        } else if (k == 2) {
            int32_t ms = 40 + ((int32_t)pr->release * (int32_t)pr->release * 1960) / 10000;
            *lbl = "REL"; s_int(ms, nb); s_copy(val, cap, nb); s_cat(val, cap, "MS"); *pct = pr->release;
        } else {
            int32_t ms = ((int32_t)pr->choir_lag * 120) / 100;
            *lbl = "LAG"; s_int(ms, nb); s_copy(val, cap, nb); s_cat(val, cap, "MS"); *pct = pr->choir_lag;
        }
        break;
    case PG_VIB:
        if (k == 0) { *lbl = "DEPTH"; s_int(pr->vib_depth, nb); s_copy(val, cap, nb); s_cat(val, cap, "%"); *pct = pr->vib_depth; }
        else if (k == 1) {
            int32_t hz10 = 25 + ((int32_t)pr->vib_rate * 55) / 100;
            *lbl = "RATE"; s_int(hz10 / 10, nb); s_copy(val, cap, nb); s_cat(val, cap, ".");
            s_int(hz10 % 10, nb); s_cat(val, cap, nb); *pct = pr->vib_rate;
        } else if (k == 2) { *lbl = "HUMAN"; s_int(pr->humanize, nb); s_copy(val, cap, nb); s_cat(val, cap, "%"); *pct = pr->humanize; }
        else {
            int32_t d10 = ((int32_t)pr->vib_delay * 14) / 100;
            *lbl = "DELAY"; s_int(d10 / 10, nb); s_copy(val, cap, nb); s_cat(val, cap, ".");
            s_int(d10 % 10, nb); s_cat(val, cap, nb); s_cat(val, cap, "S"); *pct = pr->vib_delay;
        }
        break;
    case PG_SPACE:
        if (k == 0) { *lbl = "REVERB"; s_int(pr->rev_mix, nb); s_copy(val, cap, nb); s_cat(val, cap, "%"); *pct = pr->rev_mix; }
        else if (k == 1) { *lbl = "SIZE"; s_int(pr->rev_size, nb); s_copy(val, cap, nb); s_cat(val, cap, "%"); *pct = pr->rev_size; }
        else if (k == 2) { *lbl = "WARMTH"; s_int(pr->rev_damp, nb); s_copy(val, cap, nb); s_cat(val, cap, "%"); *pct = pr->rev_damp; }
        else { *lbl = "WIDTH"; s_int(pr->width, nb); s_copy(val, cap, nb); s_cat(val, cap, "%"); *pct = pr->width; }
        break;
    case PG_TOUCH:
        if (k == 0) {
            *lbl = "PRESS"; s_copy(val, cap, PRS_TGT_NAME[set.prs_target]);
            *pct = (int32_t)set.prs_target * 100 / (PRS_NTGTS - 1);
        } else if (k == 1) {
            *lbl = "DEPTH"; s_int(set.prs_depth, nb); s_copy(val, cap, nb); s_cat(val, cap, "%"); *pct = set.prs_depth;
        } else if (k == 2) {
            *lbl = "SENS";
            if (set.prs_sens > 0) s_copy(val, cap, "+");
            s_int(set.prs_sens, nb); s_cat(val, cap, nb);
            *pct = (set.prs_sens + 5) * 10;
        } else {
            *lbl = "VELOC"; s_int(set.vel_depth, nb); s_copy(val, cap, nb); s_cat(val, cap, "%"); *pct = set.vel_depth;
        }
        break;
    case PG_CHOIR: {
        const choir_mix_t *m = cur_m();
        uint8_t n = k == 0 ? m->men : k == 1 ? m->women : m->kids;
        if (k == 3) {
            *lbl = "SIZE"; s_copy(val, cap, "x"); s_int(m->size, nb); s_cat(val, cap, nb);
            *pct = (int32_t)m->size * 100 / (int32_t)CDSP_MAX_SIZE;
        } else {
            *lbl = k == 0 ? "MEN" : k == 1 ? "WOMEN" : "KIDS"; s_int(n, nb); s_copy(val, cap, nb); *pct = n * 25;
        }
        break;
    }
    case PG_VOC: {
        const choir_mix_t *m = cur_m();
        if (k == 0) {
            *lbl = "MIX";
            if (m->voc_mix) { s_int(m->voc_mix, nb); s_copy(val, cap, nb); s_cat(val, cap, "%"); } else s_copy(val, cap, "OFF");
            *pct = m->voc_mix;
        } else if (k == 1) {
            *lbl = "SOURCE"; s_copy(val, cap, m->voc_src == VOC_SRC_MIC ? MIC_NAME : "ROBOT"); *pct = m->voc_src ? 100 : 35;
        } else if (k == 2) {
            *lbl = "LEVEL"; s_int(m->voc_level, nb); s_copy(val, cap, nb); s_cat(val, cap, "%"); *pct = m->voc_level;
        } else {
            *lbl = "SHIFT"; if (m->voc_shift > 0) s_copy(val, cap, "+");
            s_int(m->voc_shift, nb); s_cat(val, cap, nb); *pct = (m->voc_shift + 12) * 100 / 24;
        }
        break;
    }
    case PG_CHOP:
        if (k < 2) {
            const uint32_t cs = (k ? (uint32_t)chop.n : chop.start) * chop.spf / 441u;      /* hundredths of a second */
            *lbl = k ? "LENGTH" : "START";
            s_int((int32_t)(cs / 100u), nb); s_copy(val, cap, nb); s_cat(val, cap, cs % 100u < 10u ? ".0" : ".");
            s_int((int32_t)(cs % 100u), nb); s_cat(val, cap, nb); s_cat(val, cap, " s");
            *pct = k ? (int32_t)chop.n * 100 / (int32_t)CHOP_MAX : vrec_n ? (int32_t)(chop.start * 100u / vrec_n) : 0;
        } else if (k == 2) {
            *lbl = "MODE"; s_copy(val, cap, CHOP_NAME[chop.mode]); *pct = chop.mode * 100 / (CHOP_NMODES - 1);
        } else {
            *lbl = "SPEED"; s_int(chop.speed, nb); s_copy(val, cap, nb); s_cat(val, cap, "%"); *pct = (chop.speed - 25) * 100 / 175;
        }
        break;
    case PG_EQ: {
        static const char *const EQ_NAME[VOC_EQS] = {"LOW", "LOW MID", "HIGH MID", "HIGH"};
        const int32_t db = cur_eq()[k];
        *lbl = EQ_NAME[k];
        if (db > 0) s_copy(val, cap, "+");
        s_int(db, nb); s_cat(val, cap, nb); s_cat(val, cap, " dB");
        *pct = (db + VOC_EQ_MAX) * 100 / (2 * VOC_EQ_MAX);
        break;
    }
    case PG_LOOK:
        if (k == 0) { *lbl = "HEADS"; s_copy(val, cap, HEADS_NAME[set.heads]); *pct = set.heads * 100 / (HEADS_N - 1); }
        else if (k == 1) { *lbl = "COLOR"; s_copy(val, cap, mgfx_palette_name(pr->palette)); *pct = pr->palette * 100 / (MGFX_NPALS - 1); }
        else if (k == 2) { *lbl = "LAYOUT"; s_copy(val, cap, mgfx_layout_name(pr->layout)); *pct = pr->layout * 100; }
        break;
    case PG_TRACK:
        if (k == 0) {
            *lbl = "TEMPO"; s_int(seq.bpm, nb); s_copy(val, cap, nb);
            *pct = ((int32_t)seq.bpm - (int32_t)SEQ_BPM_MIN) * 100 / (int32_t)(SEQ_BPM_MAX - SEQ_BPM_MIN);
        } else if (k == 1) {
            *lbl = "QUANT"; s_copy(val, cap, QUANT_NAME[seq.quant]); *pct = (int32_t)seq.quant * 100 / (SEQ_NQ - 1);
        } else if (k == 2) {
            *lbl = "LOOP"; s_copy(val, cap, seq.loop ? "ON" : "OFF"); *pct = seq.loop ? 100 : 0;
        } else {
            *lbl = "CLICK"; s_copy(val, cap, seq.click ? "ON" : "OFF"); *pct = seq.click ? 100 : 0;
        }
        break;
    default:
        break;
    }
}

/* ----------------------------------------------------------- panel & LEDs --- */
static void update_lights(uint32_t btn, uint32_t held_keys)
{
    uint32_t lit_btn = 0u, dim_btn = 0u;
    uint32_t lit_keys = held_keys;
    uint32_t dim_keys = 0u;
    int32_t base = 53 + 12 * set.octave;
    uint32_t v;

    /* Active page button bright; SAVE bright if dirty; PLAY green when Hold latched. */
    lit_btn |= (1u << PAGE_BTN[ui.page]);
    if (set_dirty || seq_dirty || chop_dirty) lit_btn |= (1u << B_SAVE);
    if (ui.trk_state == SEQ_PLAY) lit_btn |= LED_PLAY_GREEN;
    else if (harm.hold) lit_btn |= (1u << B_PLAY);
    if (ui.trk_state == SEQ_REC ||
        ((ui.trk_state == SEQ_ARMED || ui.trk_state == SEQ_COUNT) && (plat_ms() & 256u)))
        lit_btn |= (1u << B_REC);       /* blinks until the take starts */
    if (cur_p()->mode == HARM_MODE_POLY) lit_btn |= (1u << B_SEL);
    if (set.octave < 0) lit_btn |= (1u << B_OCTDN);
    if (set.octave > 0) lit_btn |= (1u << B_OCTUP);
    lit_btn |= (btn & ((1u << NB) - 1u));

    /* All other buttons subtly glow in the dark for legibility. */
    dim_btn = ((1u << NB) - 1u) & ~lit_btn;

    /* Show auto-harmonized chord tones softly across the 27 white/black key LEDs! */
    if (sung_gates()) {
        for (v = 0u; v < HARM_VOICES; v++) {
            int32_t n;
            if (!((sung_gates() >> v) & 1u)) continue;
            n = ui.trk_on ? ui.trk.note[v] : harm.out.notes[v];
            if (n < 0) continue;
            /* Fold bass/low notes up an octave if outside visible range so user still sees the harmony tone. */
            while (n < base) n += 12;
            while (n >= base + NKEYS) n -= 12;
            if (n >= base && n < base + NKEYS) {
                uint32_t bit = 1u << (uint32_t)(n - base);
                if (v == 3u && (harm.latched || ui.trk_on))
                    lit_keys |= bit;
                else if (!(lit_keys & bit))
                    dim_keys |= bit;
            }
        }
    }

    plat_lights(lit_btn, lit_keys, dim_btn, dim_keys, 2);
}

static void input(void)
{
    uint32_t keys, btn = plat_buttons(), k, now = plat_ms();
    int32_t e;
    int dirty_audio = 0;
    choir_preset_t *pr = cur_p();

    poll_midi();
    touch_poll();
    keys = touch_keys();

    /* 27 silicone keys (0 = F3 = MIDI 53). */
    for (k = 0u; k < NKEYS; k++) {
        uint32_t bit = 1u << k;
        int32_t note = 53 + (int32_t)k + 12 * set.octave;
        if ((keys & bit) && !(ui.keys & bit)) {
            uint8_t rv = touch_vel(k);
            uint8_t sv = scale_vel(rv);
            if (rv == 0u) rv = 96u;
            ui.vel[k] = rv;
            ui.prs[k] = touch_pressure(k);
            ui.last_key = (int32_t)k;
            harm_note_on(&harm, note, sv);
            chop_trig++;
            mgfx_impulse(&mgfx, harm.out.gate_mask, 0.45f + 0.55f * ((float)rv * (1.0f / 127.0f)));
            plat_midi_send(0x09u | (0x90u << 8) | ((uint32_t)note << 16) | ((uint32_t)rv << 24), TO_USB);
            dirty_audio = 1;
        } else if (!(keys & bit) && (ui.keys & bit)) {
            ui.prs[k] = 0u;
            harm_note_off(&harm, note);
            plat_midi_send(0x08u | (0x80u << 8) | ((uint32_t)note << 16), TO_USB);
            dirty_audio = 1;
        } else if ((keys & bit)) {
            uint8_t p_now = touch_pressure(k);
            if (p_now != ui.prs[k]) {
                ui.prs[k] = p_now;
                plat_midi_send(0x0Au | (0xA0u << 8) | ((uint32_t)note << 16) | ((uint32_t)p_now << 24), TO_USB);
                dirty_audio = 1;
            }
        }
    }

    /* Buttons (rising edge). */
    for (k = 0u; k < NB; k++) {
        uint32_t bit = 1u << k;
        int pg;
        if (!(btn & bit) || (ui.btn & bit))
            continue;

        for (pg = 0; pg < PG_TRACK; pg++) {
            if (PAGE_BTN[pg] == k) {
                /* ENV, FX and GLO have a second page: the same button again while the first shows. FX has a third. */
                int two = pg == PG_VOICE ? PG_CHOIR : pg == PG_SPACE ? PG_VOC : pg == PG_TOUCH ? PG_LOOK : pg;
                if (two != pg && ui.page == pg)
                    pg = two;
                else if (pg == PG_SPACE && ui.page == PG_VOC)
                    pg = PG_EQ;
                ui.page = (uint8_t)pg;
                ui.hud_until = now + 2600u;
                ui.last_knob = -1;
                if (ann_on()) ann_say(PAGE_NAME[pg], 0, ANN_NOW);
                break;
            }
        }
        if (pg != PG_TRACK)
            continue;

        if (k == B_OCTDN || k == B_OCTUP) {
            int32_t no = clamp(set.octave + (k == B_OCTUP ? 1 : -1), -2, 2);
            if (no != set.octave) {
                char ot[4];
                harm_all_notes_off(&harm);
                set.octave = (int8_t)no;
                set_dirty = 1u;
                ot[0] = no < 0 ? '-' : '+';
                ot[1] = (char)('0' + (no < 0 ? -no : no));
                ot[2] = 0;
                app_say("OCTAVE", ot);
                dirty_audio = 1;
            }
        } else if (k == B_PLAY) {
            /* Ending a take or a playback must be on time: at the press. Idle: tap = play, hold = drone. */
            uint8_t st = seq.state;
            if (st == SEQ_REC) {
                track_feed();
                track_finish(1, 0);
            } else if (st != SEQ_IDLE) {
                track_stop();
                app_say(st == SEQ_PLAY ? "STOP" : "REC", st == SEQ_PLAY ? "" : "CANCELLED");
            } else {
                ui.play_t = now ? now : 1u;
            }
        } else if (k == B_SEQ && !harm.out.gate_mask) {
            /* nothing held to re-harmonize: the track's page, then the sample's, where it finds the next syllable */
            const uint8_t was = ui.page;
            ui.page = was == PG_TRACK || was == PG_CHOP ? PG_CHOP : PG_TRACK;
            if (was == PG_CHOP) {
                if (!chop_next(chop.n ? chop.start + chop.n : 0u)) app_say("NO VOICE", "IN THE TRACK");
#ifdef HAS_DEMO
            } else if (ui.page == PG_CHOP && !chop.n && demo_on) {
                chop_take(DEMO_CHOP_AT, DEMO_CHOP_N);
                chop_mode(CHOP_ONCE);
                dirty_audio = 1;
#endif
            } else if (ui.page == PG_CHOP && !chop.n && chop_next(0u)) {
                chop_mode(CHOP_HOLD);
                dirty_audio = 1;
            }
            ui.hud_until = now + 2600u;
            ui.last_knob = -1;
            if (ann_on()) ann_say(PAGE_NAME[ui.page], 0, ANN_NOW);
        } else if (k == B_SEQ) {
            ui.last_reharm_ok = harm_reharmonize(&harm);
            if (ui.last_reharm_ok) {
                mgfx_impulse(&mgfx, 0x07u, 0.85f); /* bounce the 3 backing mouths! */
                app_say("CHORD", harm.out.chord_name);
                dirty_audio = 1;
            }
        } else if (k == B_REC) {
            ui.rec_t = now ? now : 1u;
            ui.rec_told = 0u;
            uint8_t st = seq.state;
            if (st == SEQ_REC) {
                track_feed();
                track_finish(0, 0);
            } else if (st == SEQ_ARMED || st == SEQ_COUNT) {
                track_stop();
                app_say("REC", "CANCELLED");
            } else {
                uint32_t f = plat_lock();
                seq_arm(&seq);
                plat_unlock(f);
                app_say("REC", seq.click ? "COUNT IN" : "WAITS FOR A NOTE");
                track_feed();           /* a note already held starts the take now */
            }
        } else if (k == B_SEL) {
            ui.sel_t = now ? now : 1u;
        } else if (k == B_ARP) {
            ui.arp_t = now ? now : 1u;
        } else if (k == B_SAVE) {
            ui.save_t = now ? now : 1u;
        }
    }

    /* REC held 0.9 s: the track is deleted (from the flash too at the next SAVE; until then a power-off brings the saved
     * one back). The press itself armed a take or ended one; a take a note started meanwhile is left alone. */
    if (ui.rec_t) {
        if (!((btn >> B_REC) & 1u) || seq.state == SEQ_REC || !seq.n) {
            ui.rec_t = 0u;
        } else if (now - ui.rec_t >= 900u) {
            uint32_t f = plat_lock();
            ui.rec_t = 0u;
            seq_clear(&seq);
            vrec_n = 0u;
            demo_on = 0u;
            plat_unlock(f);
            seq_dirty = 1u;
            vrec_dirty = 1u;
            app_say("TRACK", "DELETED");
        } else if (now - ui.rec_t >= 350u && !ui.rec_told) {
            ui.rec_told = 1u;
            app_say("HOLD TO", "DELETE");
        }
    }

    /* PLAY with the track stopped: short = play it, hold 0.6 s = Hold / Drone latch. */
    if (ui.play_t) {
        if ((btn >> B_PLAY) & 1u) {
            if (now - ui.play_t >= 600u) {
                ui.play_t = 0u;
                harm_set_hold(&harm, (uint8_t)!harm.hold);
                app_say("HOLD", harm.hold ? "ON" : "OFF");
                dirty_audio = 1;
            }
        } else {
            uint32_t f;
            int ok;
            ui.play_t = 0u;
            (void)demo_load();
            if (demo_on && !cur_m()->voc_mix) {
                cur_m()->voc_mix = 100u;        /* the example speaks */
                look_heads();
                dirty_audio = 1;
            }
            f = plat_lock();
            ok = seq_play(&seq);
            plat_unlock(f);
            app_say(ok ? "PLAY" : "NO TRACK", ok ? demo_on ? "EXAMPLE" : "" : "PRESS REC");
        }
    }

    /* Long/short press: SEL (short = CHOIR/POLY, hold 0.6s = Scale Lock). */
    if (ui.sel_t) {
        if ((btn >> B_SEL) & 1u) {
            if (now - ui.sel_t >= 600u) {
                ui.sel_t = 0u;
                pr->scale_lock ^= 1u;
                set_dirty = 1u;
                sync_harm_cfg();
                app_say("SCALE LOCK", pr->scale_lock ? "ON" : "OFF");
                dirty_audio = 1;
            }
        } else {
            ui.sel_t = 0u;
            pr->mode = (uint8_t)(pr->mode == HARM_MODE_CHOIR ? HARM_MODE_POLY : HARM_MODE_CHOIR);
            set_dirty = 1u;
            sync_harm_cfg();
            app_say("MODE", pr->mode == HARM_MODE_POLY ? "FREE POLY" : "AUTO CHOIR");
            dirty_audio = 1;
        }
    }

    /* Long/short press: ARP (short = who sings, hold 0.6s = next look: palettes, then layout). */
    if (ui.arp_t) {
        if ((btn >> B_ARP) & 1u) {
            if (now - ui.arp_t >= 600u) {
                ui.arp_t = 0u;
                pr->palette = (uint8_t)((pr->palette + 1u) % MGFX_NPALS);
                if (!pr->palette)
                    pr->layout = (uint8_t)((pr->layout + 1u) % MGFX_NLAYOUTS);
                mgfx_set_style(&mgfx, pr->layout, pr->palette);
                set_dirty = 1u;
                app_say(mgfx_layout_name(pr->layout), mgfx_palette_name(pr->palette));
            }
        } else {
            ui.arp_t = 0u;
            ui.page = PG_CHOIR;
            ui.hud_until = now + 5000u;
            ui.last_knob = -1;
            app_say("WHO SINGS?", "KNOBS 1-3");
        }
    }

    /* Long/short press: SAVE (short = save flash, hold 1.5s = reset current preset to factory). */
    if (ui.save_t) {
        if ((btn >> B_SAVE) & 1u) {
            if (now - ui.save_t >= 1500u) {
                ui.save_t = 0u;
                set.presets[set.cur_preset] = FACTORY_PRESETS[set.cur_preset];
                mix_default(cur_m(), cur_p()->voice_count);
                __builtin_memset(cur_eq(), 0, VOC_EQS);
                set_dirty = 1u;
                sync_harm_cfg();
                mgfx_impulse(&mgfx, 0x0Fu, 0.7f);
                app_say("RESET", cur_p()->name);
                dirty_audio = 1;
            }
        } else {
            ui.save_t = 0u;
            if (seq.state == SEQ_REC)
                track_finish(0, 0);
            if (seq_dirty || chop_dirty)
                track_stop();           /* the flash stops the sound for a moment: not in the middle of the loop */
            if (plat_store_save(OBJ_SETTINGS, &set, sizeof set) == 0 && (!seq_dirty || track_save() == 0)
                && (!chop_dirty || chop_store() == 0)) {
                set_dirty = 0u;
                app_say("SAVED", cur_p()->name);
            } else {
                app_say("SAVE", "FAILED");
            }
        }
    }

    /* Encoders: PRESET, ALGO (always vowel), SELECT (always style), K1..K4 (current page). */
    if ((e = plat_enc(EN_PRESET)) != 0) {
        int32_t np = ((int32_t)set.cur_preset + (e % (int32_t)CHOIR_NPRESETS) + (int32_t)CHOIR_NPRESETS)
                   % (int32_t)CHOIR_NPRESETS;
        set.cur_preset = (uint8_t)np;
        ui.midi_has_cc1 = 0u;
        ui.midi_has_cc11 = 0u;
        set_dirty = 1u;
        sync_harm_cfg();
        mgfx_impulse(&mgfx, 0x0Fu, 0.6f);
        app_say("PRESET", cur_p()->name);
        dirty_audio = 1;
    }
    if ((e = plat_enc(EN_ALGO)) != 0) {
        pr = cur_p();
        pr->vowel = step_u8(pr->vowel, e, 0, 100, 3);
        ui.midi_has_cc1 = 0u;
        ui.vowel_until = now + 1400u;
        set_dirty = 1u;
        dirty_audio = 1;
    }
    if ((e = plat_enc(EN_SELECT)) != 0) {
        pr = cur_p();
        pr->style = (uint8_t)(((int32_t)pr->style + (e % (int32_t)HARM_NSTYLES) + (int32_t)HARM_NSTYLES)
                              % (int32_t)HARM_NSTYLES);
        set_dirty = 1u;
        sync_harm_cfg();
        app_say("STYLE", harm_style_name(pr->style));
        dirty_audio = 1;
    }
    for (k = 0u; k < 4u; k++) {
        if ((e = plat_enc((int)(EN_K1 + k))) != 0)
            knob_edit((int)k, e);
    }

    ui.keys = keys;
    ui.btn = btn;
    if (dirty_audio)
        publish_audio();
    else
        track_feed();                   /* a count-in ending under a held note */
    track_look();
    {
        static uint8_t route;           /* the computer's sound is ours while the vocoder listens */
        uint8_t want = (cur_m()->voc_mix && cur_m()->voc_src == VOC_SRC_MIC) ? 1u : 0u;
        if (want != route) {
            route = want;
            plat_usb_audio_route(want);
        }
    }
    update_lights(btn, keys);
}

void app_input_only(void) { input(); }

/* --------------------------------------------------------------- drawing --- */
#define C_REC RGB(255, 72, 72)

/* The track: a line along the top edge (its position), and its state at the bottom left. */
static void draw_track_line(uint16_t accent)
{
    if (ui.trk_state == SEQ_PLAY && seq.len) {
        cv_rect(0, 0, 240, 2, RGB(44, 48, 56));
        cv_rect(0, 0, clamp((int32_t)(ui.trk_pos * 240u / seq.len), 1, 240), 2, accent);
    } else if (ui.trk_state == SEQ_REC) {
        cv_rect(0, 0, 240, 2, C_REC);
    }
}

static void draw_track_chip(int32_t by, int32_t bh, uint32_t now, uint16_t accent)
{
    char t[24], nb[12];
    uint32_t beat = ui.trk_pos / SEQ_PPQ;
    uint16_t col = ui.trk_state == SEQ_PLAY ? accent : C_REC;
    int32_t w;
    switch (ui.trk_state) {
    case SEQ_ARMED: s_copy(t, sizeof(t), "REC READY"); break;
    case SEQ_COUNT: s_copy(t, sizeof(t), "REC IN "); s_int(4 - (int32_t)beat, nb); s_cat(t, sizeof(t), nb); break;
    case SEQ_REC:
    case SEQ_PLAY:
        s_copy(t, sizeof(t), ui.trk_state == SEQ_REC ? "REC " : "PLAY ");
        s_int((int32_t)(beat / 4u) + 1, nb); s_cat(t, sizeof(t), nb); s_cat(t, sizeof(t), ".");
        s_int((int32_t)(beat % 4u) + 1, nb); s_cat(t, sizeof(t), nb);
        break;
    default: return;
    }
    w = text_w(&FONT_XS, t);
    mgfx_darken_rect(cv_px, by, bh, 5, 218, w + 22, 17, 6, 8, 12, 160, 1);
    if (ui.trk_state != SEQ_ARMED || (now & 256u))
        cv_rect(10, 223 - by, 7, 7, col);
    cv_text(21, 219 - by, &FONT_XS, t, col);
}

/* The vocoder: where its voice comes from, and how loud, under the badge at the top right. */
static void draw_voc_chip(int32_t by, int32_t bh, uint16_t accent)
{
    const choir_mix_t *m = cur_m();
    const char *t;
    int32_t w, lv;
    if (!m->voc_mix)
        return;
    t = chop_on() && !ui.trk_on ? "SAMPLE" : m->voc_src == VOC_SRC_ROBOT ? "ROBOT" : mic_live ? MIC_NAME : "NO " MIC_NAME;
    w = text_w(&FONT_XS, t);
    mgfx_darken_rect(cv_px, by, bh, 235 - (w + 44), 24, w + 44, 17, 6, 8, 12, 142, 1);
    cv_text(235 - w - 39, 25, &FONT_XS, t, m->voc_src == VOC_SRC_MIC && !mic_live && t[0] == 'N' ? C_REC : RGB(188, 196, 206));
    cv_rect(202, 31, 28, 3, RGB(58, 64, 74));
    lv = clamp((int32_t)(dsp.voc.level * 28.0f), 0, 28);
    if (lv) cv_rect(202, 31, lv, 3, accent);
}

static void draw_top_overlay(int32_t by, int32_t bh, uint32_t now, uint16_t accent)
{
    const choir_preset_t *pr = cur_p();
    char rbuf[24];
    int32_t rw;

    if (ui.msg_until && now < ui.msg_until) {
        /* Centered sleek toast pill. */
        char line[48];
        int32_t tw, px, pw;
        line[0] = 0;
        s_copy(line, sizeof(line), ui.msg[0]);
        if (ui.msg[1][0]) {
            s_cat(line, sizeof(line), " ");
            s_cat(line, sizeof(line), ui.msg[1]);
        }
        tw = text_w(&FONT_XS, line);
        pw = tw + 18;
        if (pw > 228) pw = 228;
        px = (240 - pw) / 2;
        mgfx_darken_rect(cv_px, by, bh, px, 4, pw, 19, 8, 10, 14, 212, 1);
        cv_rect(px, 4, pw, 1, accent);
        cv_text(px + (pw - tw) / 2, 6, &FONT_XS, line, C_WHITE);
        return;
    }

    /* Minimal chord / title pill (top-left). */
    char cname[12];
    const char *ltxt = (harm.out.gate_mask && pr->mode == HARM_MODE_CHOIR)
                       ? harm.out.chord_name
                       : (sung_gates() ? "POLY" : APP_NAME);
    uint16_t lcol = sung_gates() ? accent : RGB(190, 198, 206);
    if (ui.trk_on && sung_gates() && ui.trk.chord != SEQ_NO_CHORD) {
        harm_chord_t c;
        c.root = (int8_t)(ui.trk.chord >> 4);
        c.qual = (uint8_t)(ui.trk.chord & 15u);
        harm_format_chord(c, cname, sizeof(cname));
        ltxt = cname;
    }
    int32_t lw = text_w(&FONT_B, ltxt);
    mgfx_darken_rect(cv_px, by, bh, 5, 4, lw + 12, 20, 6, 8, 12, 138, 1);
    cv_text(11, 5, &FONT_B, ltxt, lcol);

    /* Minimal key / style / flags badge (top-right). */
    rbuf[0] = 0;
    if (pr->mode == HARM_MODE_POLY) {
        s_copy(rbuf, sizeof(rbuf), "POLY");
    } else {
        s_copy(rbuf, sizeof(rbuf), harm_key_name(pr->key));
        s_cat(rbuf, sizeof(rbuf), " ");
        s_cat(rbuf, sizeof(rbuf), harm_style_name(pr->style));
    }
    if (pr->scale_lock) s_cat(rbuf, sizeof(rbuf), " L");
    if (harm.hold) s_cat(rbuf, sizeof(rbuf), " H");
    rw = text_w(&FONT_XS, rbuf);
    mgfx_darken_rect(cv_px, by, bh, 235 - (rw + 10), 5, rw + 10, 17, 6, 8, 12, 142, 1);
    cv_text(235 - rw - 5, 6, &FONT_XS, rbuf, harm.hold ? RGB(130, 240, 162) : RGB(188, 196, 206));
}

#include "chop_ui.inc"

/* The equalizer over the deck: what each of the 16 bands says now, and the curve of the four knobs across them. */
static void draw_eq(int32_t by, int32_t bh, uint32_t now, uint16_t accent)
{
    const int32_t top = 122 - by, mid = top + 26, h = 46;
    static float peak[VOC_BANDS];                   /* bars rise at once and fall slowly */
    const int8_t *db = cur_eq();
    int32_t b, x, k, last = 0;
    mgfx_darken_rect(cv_px, by, bh, 0, 122, 240, 54, 7, 9, 13, 196, 1);
    for (b = 0; b < (int32_t)VOC_BANDS; b++) {
        const float lv = cur_m()->voc_mix ? voc_band_level(&dsp.voc, (uint32_t)b) : 0.0f;
        int32_t bar;
        peak[b] = fm_maxf(lv, peak[b] - 0.035f);
        bar = (int32_t)(fm_maxf(peak[b], 0.0f) * (float)h);
        cv_rect(8 + b * 14, top + 50 - h, 12, h, RGB(24, 28, 35));
        if (bar) cv_rect(8 + b * 14, top + 50 - bar, 12, bar, RGB(74, 92, 112));
    }
    cv_rect(8, mid, 222, 1, RGB(70, 76, 88));       /* 0 dB */
    for (x = 8; x < 230; x++) {                     /* the knobs sit on bands 1.5, 5.5, 9.5 and 13.5 */
        int32_t p = clamp((x - 8 - 28) * 256 / 56, 0, 768), i = p >= 512 ? 2 : p >> 8, y;
        y = mid - ((int32_t)db[i] * 256 + ((int32_t)db[i + 1] - db[i]) * (p - i * 256)) * 22 / (VOC_EQ_MAX * 256);
        if (x == 8) last = y;
        cv_rect(x, y < last ? y : last, 1, (y < last ? last - y : y - last) + 2, accent);
        last = y;
    }
    for (k = 0; k < (int32_t)VOC_EQS; k++)
        cv_rect(8 + 28 + k * 56 - 3, mid - (int32_t)db[k] * 22 / VOC_EQ_MAX - 2, 7, 6,
                ui.last_knob == k && now < ui.knob_until ? C_WHITE : accent);
    if (!cur_m()->voc_mix)
        cv_text((240 - text_w(&FONT_XS, "VOCODER IS OFF")) / 2, top + 6, &FONT_XS, "VOCODER IS OFF", C_WHITE);
}

static void draw_bottom_overlay(int32_t by, int32_t bh, uint32_t now, uint16_t accent)
{
    const choir_preset_t *pr = cur_p();
    int show_hud = (ui.hud_until && now < ui.hud_until) || ui.page == PG_EQ || ui.page == PG_CHOP;       /* these two stay */
    int show_vow = (!show_hud && ui.vowel_until && now < ui.vowel_until);

    if (show_vow) {
        /* Compact floating vowel morph bar (OO - OH - AH - EH - EE) when ALGO turns. */
        static const char *const VN[5] = {"OO", "OH", "AH", "EH", "EE"};
        int32_t i, bar_y = 208 - by;
        int32_t cx = 24 + ((int32_t)pr->vowel * 192) / 100;
        mgfx_darken_rect(cv_px, by, bh, 12, 202, 216, 32, 8, 10, 14, 198, 1);
        cv_rect(12, 202 - by, 216, 1, accent);
        for (i = 0; i < 5; i++) {
            int32_t lx = 24 + i * 48 - text_w(&FONT_XS, VN[i]) / 2;
            cv_text(lx, bar_y, &FONT_XS, VN[i], RGB(180, 186, 196));
        }
        cv_rect(24, bar_y + 15, 192, 3, RGB(58, 64, 74));
        cv_rect(24, bar_y + 15, cx - 24, 3, accent);
        cv_rect(cx - 3, bar_y + 12, 6, 9, C_WHITE);
        return;
    }

    if (!show_hud) {
        /* Tiny unobtrusive bottom-right vowel chip when playing fullscreen mouths. */
        draw_track_chip(by, bh, now, accent);
        if (sung_gates() || pr->voice_count < 4u) {
            char chip[14];
            char nb[4];
            int32_t cw;
            s_copy(chip, sizeof(chip), vowel_label(pr->vowel, pr->stretch));
            if (pr->voice_count < 4u) {
                s_cat(chip, sizeof(chip), " x");
                s_int(pr->voice_count, nb);
                s_cat(chip, sizeof(chip), nb);
            }
            cw = text_w(&FONT_XS, chip);
            mgfx_darken_rect(cv_px, by, bh, 235 - (cw + 10), 218, cw + 10, 17, 6, 8, 12, 136, 1);
            cv_text(235 - cw - 5, 219 - by, &FONT_XS, chip, RGB(214, 218, 224));
        }
        return;
    }

    /* Full translucent parameter deck: y = 176..240 (local row 56..120 inside bottom strip). */
    const int32_t top = 176;
    const int32_t ly = top - by;
    int32_t i;
    char ptag[20];
    char nb[4];

    mgfx_darken_rect(cv_px, by, bh, 0, top, 240, 240 - top, 7, 9, 13, 214, 1);
    cv_rect(0, ly, 240, 1, accent);

    /* Deck header: page name, 6 tiny page dots, preset number & name. */
    cv_text(8, ly + 3, &FONT_XS, PAGE_NAME[ui.page], accent);
    if (ui.page == PG_VOICE || ui.page == PG_SPACE || ui.page == PG_TOUCH || ui.page == PG_VOC
        || ui.page == PG_TRACK || ui.page == PG_CHOP) {
        /* there is more behind the same button: say so */
        const char *more = ui.page == PG_VOICE ? "ENV AGAIN: CHOIR" : ui.page == PG_SPACE ? "FX AGAIN: VOCODER"
                           : ui.page == PG_VOC ? "FX AGAIN: EQ" : ui.page == PG_TRACK ? "SEQ AGAIN: SAMPLE"
                           : ui.page == PG_CHOP ? "SEQ: NEXT SOUND" : "GLO AGAIN: LOOK";
        cv_text(ui.page == PG_VOC ? 66 : 52, ly + 5, &FONT_T, more, C_WHITE);
    } else {
        for (i = 0; i < NPAGES; i++)
            cv_rect(68 + i * 7, ly + 8, 4, 4, i == ui.page ? accent : RGB(68, 74, 84));
    }
    s_int(set.cur_preset + 1, nb);
    s_copy(ptag, sizeof(ptag), nb);
    s_cat(ptag, sizeof(ptag), " ");
    s_cat(ptag, sizeof(ptag), pr->name);
    cv_text(233 - text_w(&FONT_XS, ptag), ly + 3, &FONT_XS, ptag, RGB(180, 188, 198));
    cv_rect(6, ly + 19, 228, 1, RGB(44, 48, 56));

    if (ui.page == PG_CHOP)
        draw_chop(by, bh, accent);
    if (ui.page == PG_EQ)
        draw_eq(by, bh, now, accent);

    /* 4 knob columns (K1..K4): FONT_T micro label + FONT_XS value + accent bar. */
    for (i = 0; i < 4; i++) {
        const char *lbl;
        char val[16];
        int32_t pct;
        int32_t cx = 6 + i * 58;
        int32_t bw = 52;
        int active = (ui.last_knob == i && now < ui.knob_until);
        int32_t fill;

        knob_info(ui.page, i, &lbl, val, sizeof(val), &pct);
        pct = clamp(pct, 0, 100);
        fill = (pct * bw) / 100;

        cv_text(cx + (bw - text_w(&FONT_T, lbl)) / 2, ly + 22, &FONT_T, lbl,
                active ? C_WHITE : RGB(154, 162, 174));
        cv_text(cx + (bw - text_w(&FONT_XS, val)) / 2, ly + 35, &FONT_XS, val,
                active ? accent : C_WHITE);
        cv_rect(cx, ly + 53, bw, 5, RGB(42, 46, 54));
        if (fill > 0)
            cv_rect(cx, ly + 53, fill, 5, active ? C_WHITE : accent);
    }
}

static void draw_frame(uint32_t now)
{
    uint16_t accent = mgfx_accent_rgb565(cur_p()->palette);

    mgfx_prepare_frame(&mgfx);

    /* Strip 0: top half (y = 0..119) */
    lcd_sync();
    cv_w = 240u; cv_h = 120u; cv_oy = 0; cv_y0 = 0; cv_y1 = 120;
    mgfx_render_band(&mgfx, cv_px, 0, 120, 1);
    draw_top_overlay(0, 120, now, accent);
    draw_track_line(accent);
    draw_voc_chip(0, 120, accent);
    cv_blit(0, 0);

    /* Strip 1: bottom half (y = 120..239) — CPU draws while top DMA may still transfer?
     * cv_px is shared so wait cleanly via lcd_sync right before writing strip 1. */
    lcd_sync();
    cv_w = 240u; cv_h = 120u; cv_oy = 0; cv_y0 = 0; cv_y1 = 120;
    mgfx_render_band(&mgfx, cv_px, 120, 120, 1);
    draw_bottom_overlay(120, 120, now, accent);
    cv_blit(0, 120);
}

void app_ui_init(void)
{
    touch_sens(set.prs_sens);
    touch_on(1);
    ui.page = PG_SING;
    ui.last_knob = -1;
    ui.last_frame_ms = plat_ms();
    mgfx_set_style(&mgfx, cur_p()->layout, cur_p()->palette);
    lcd_fill(0, 0, 240, 240, C_BLACK);
    draw_frame(plat_ms());
}

void app_frame(void)
{
    uint32_t now = plat_ms();
    uint32_t elapsed = now - ui.last_frame_ms;
    float dt = elapsed > 0u ? (float)elapsed * 0.001f : (1.0f / 60.0f);
    cdsp_voice_telem_t telem_copy[CDSP_VOICES];
    uint32_t i;

    ui.last_frame_ms = now;
    input();
    speak_status();

    for (i = 0u; i < CDSP_VOICES; i++)
        telem_copy[i] = dsp.telem[i];
    mgfx_step(&mgfx, telem_copy, dt);
    /* The keys, the springs and the lights run at every pass; the picture at 30 a second is smooth, and drawing it is
     * most of the work (and, with RemoteFM1, most of what goes over the cable to the FM-1). */
    if (now - ui.last_draw_ms >= 32u) {
        ui.last_draw_ms = now;
        draw_frame(now);
    }
}

/* -------------------------------------------------- host simulator checks --- */
#ifdef PLAT_HOST
int app_expect(const char *what, int *got)
{
    const choir_preset_t *pr = cur_p();
    if (!strcmp(what, "octave"))      *got = set.octave;
    else if (!strcmp(what, "preset")) *got = (int)set.cur_preset;
    else if (!strcmp(what, "vowel"))  *got = (int)pr->vowel;
    else if (!strcmp(what, "stretch"))*got = (int)pr->stretch;
    else if (!strcmp(what, "mode"))   *got = (int)pr->mode;
    else if (!strcmp(what, "style"))  *got = (int)pr->style;
    else if (!strcmp(what, "key"))    *got = (int)pr->key;
    else if (!strcmp(what, "scale"))  *got = (int)pr->scale_lock;
    else if (!strcmp(what, "mouths")) *got = (int)pr->voice_count;
    else if (!strcmp(what, "layout")) *got = (int)pr->layout;
    else if (!strcmp(what, "palette"))*got = (int)pr->palette;
    else if (!strcmp(what, "page"))   *got = (int)ui.page;
    else if (!strcmp(what, "hold"))   *got = (int)harm.hold;
    else if (!strcmp(what, "gates"))  *got = (int)harm.out.gate_mask;
    else if (!strcmp(what, "lead"))   *got = (int)harm.out.notes[3];
    else if (!strcmp(what, "chord_root")) *got = (int)harm.out.chord.root;
    else if (!strcmp(what, "reharm")) *got = (int)ui.last_reharm_ok;
    else if (!strcmp(what, "dirty"))  *got = (int)set_dirty;
    else if (!strcmp(what, "vel"))    *got = (int)ui.vel[ui.last_key];
    else if (!strcmp(what, "prs"))    *got = (int)ui.prs[ui.last_key];
    else if (!strcmp(what, "open_pct")) *got = (int)(mgfx.m[3].open.pos * 100.0f);
    else if (!strcmp(what, "men"))    *got = (int)cur_m()->men;
    else if (!strcmp(what, "women"))  *got = (int)cur_m()->women;
    else if (!strcmp(what, "kids"))   *got = (int)cur_m()->kids;
    else if (!strcmp(what, "vrec"))   *got = (int)vrec_n;
    else if (!strcmp(what, "voc_play")) *got = (int)dsp.voc.play;
    else if (!strcmp(what, "voc_level")) *got = (int)(dsp.voc.level * 100.0f);
    else if (!strcmp(what, "voc"))    *got = (int)cur_m()->voc_mix;
    else if (!strcmp(what, "chop_n")) *got = (int)chop.n;
    else if (!strcmp(what, "chop_at")) *got = (int)chop.start;
    else if (!strcmp(what, "chop_mode")) *got = (int)chop.mode;
    else if (!strcmp(what, "eq_low")) *got = cur_eq()[0];
    else if (!strcmp(what, "eq_high")) *got = cur_eq()[3];
    else if (!strcmp(what, "mic"))    *got = (int)mic_live;
    else if (!strcmp(what, "heads"))  *got = (int)mgfx.heads;
    else if (!strcmp(what, "bass"))   *got = (int)dsp.v[0].lag_note;
    else if (!strcmp(what, "seq"))    *got = (int)seq.state;
    else if (!strcmp(what, "seq_n"))  *got = (int)seq.n;
    else if (!strcmp(what, "seq_len"))*got = (int)seq.len;
    else if (!strcmp(what, "seq_pos"))*got = (int)seq.pos;
    else if (!strcmp(what, "seq_dirty")) *got = (int)seq_dirty;
    else if (!strcmp(what, "bpm"))    *got = (int)seq.bpm;
    else if (!strcmp(what, "quant"))  *got = (int)seq.quant;
    else if (!strcmp(what, "sung"))   *got = (int)sung_gates();
    else if (!strcmp(what, "sung_lead")) *got = (int)ui.trk.note[3];
    else if (!strcmp(what, "sung_chord")) *got = (int)ui.trk.chord;
    else if (!strcmp(what, "live_chord")) *got = (int)(((uint32_t)harm.out.chord.root << 4) | harm.out.chord.qual);
    else return 0;
    return 1;
}
#endif
