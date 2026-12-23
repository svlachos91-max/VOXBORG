/* SPDX-License-Identifier: MIT
 * CHOIR-1 one-track performance sequencer: see seq.h. */
#include "seq.h"
/* the FM-1 has no libc headers; its runtime gives the calls these may become */
#define memcpy __builtin_memcpy
#define memset __builtin_memset

#define SEQ_MAGIC 0x31515343u       /* "CSQ1" */
#define SEQ_VER 1u
#define PRS_GAP 30u                 /* ticks between two pressure-only events at least */
#define ARTIC 20u                   /* ticks of silence kept before a repeated note once quantized */

typedef struct {
    uint32_t magic;
    uint8_t ver, part, parts, quant;
    uint16_t gen, n;
    uint32_t len;
    uint16_t bpm;
    uint8_t loop, click;
    uint32_t sum;                   /* of all the track's events */
    uint32_t rsv;
} seq_hdr_t;                        /* 28 bytes */

typedef char seq_hdr_size[sizeof(seq_hdr_t) == 28u ? 1 : -1];
typedef char seq_ev_size[sizeof(seq_ev_t) == 16u ? 1 : -1];
typedef char seq_part_size[sizeof(seq_hdr_t) + SEQ_PART_EVENTS * sizeof(seq_ev_t) <= SEQ_PART_BYTES ? 1 : -1];

static void set_off(seq_t *s)
{
    s->cur.gf &= (uint8_t)SEQ_F_LAG;
    s->cur.prs[0] = s->cur.prs[1] = 0u;
    s->cur.chord = SEQ_NO_CHORD;
}

void seq_init(seq_t *s)
{
    uint32_t v;
    memset(s, 0, sizeof *s);
    s->bpm = 100u;
    s->loop = 1u;
    for (v = 0u; v < SEQ_VOICES; v++)
        s->cur.note[v] = -1;
    set_off(s);
}

static uint32_t grid(uint32_t quant)
{
    return quant == SEQ_Q_4 ? SEQ_PPQ : quant == SEQ_Q_8 ? SEQ_PPQ / 2u : quant == SEQ_Q_16 ? SEQ_PPQ / 4u : 0u;
}

/* Playback times. Onsets go to the grid; what follows an onset (pressure, releases) moves with it, so note lengths
 * are kept, except where that would run into the next onset. The take itself is never changed. */
static void rebuild(seq_t *s)
{
    uint32_t q = grid(s->quant), i, on = 0u, eff_on = 0u, next = 0xFFFFFFFFu;

    for (i = 0u; i < s->n; i++) {
        uint32_t t = s->ev[i].t;
        if (!q) {
            s->eff[i] = t;
        } else if (s->ev[i].gf & SEQ_F_ONSET) {
            on = t;
            eff_on = ((t + q / 2u) / q) * q;
            s->eff[i] = eff_on;
        } else {
            s->eff[i] = eff_on + (t - on);
        }
    }
    if (!q)
        return;
    for (i = s->n; i-- > 0u;) {
        if (s->ev[i].gf & SEQ_F_ONSET) {
            next = s->eff[i];
        } else if (next != 0xFFFFFFFFu) {
            uint32_t lim = next > ARTIC ? next - ARTIC : 0u;
            if (s->eff[i] > lim) s->eff[i] = lim;
        }
    }
    /* Two onsets on one grid step: what lies between them stays in order. */
    for (i = 1u; i < s->n; i++)
        if (s->eff[i] < s->eff[i - 1u]) s->eff[i] = s->eff[i - 1u];
}

static void seek(seq_t *s, uint32_t pos)
{
    s->pos = pos;
    s->idx = 0u;
    set_off(s);
    while (s->idx < s->n && s->eff[s->idx] <= pos)
        s->cur = s->ev[s->idx++];
    s->force = 1u;
}

void seq_requantize(seq_t *s)
{
    if (s->state == SEQ_REC)
        return;                     /* seq_finish does it */
    rebuild(s);
    if (s->state == SEQ_PLAY)
        seek(s, s->pos);
}

void seq_arm(seq_t *s)
{
    s->state = SEQ_IDLE;
    set_off(s);
    s->acc = 0u;
    s->pos = 0u;
    s->click_req = 0u;
    if (s->click) {
        s->click_req = 2u;
        s->state = SEQ_COUNT;
    } else {
        s->state = SEQ_ARMED;
    }
}

void seq_stop(seq_t *s)
{
    s->state = SEQ_IDLE;
    s->pos = 0u;
    set_off(s);
}

void seq_clear(seq_t *s)
{
    seq_stop(s);
    s->n = 0u;
    s->len = 0u;
    s->click_req = 0u;
}

int seq_play(seq_t *s)
{
    if (!s->n || !s->len)
        return 0;
    s->acc = 0u;
    seek(s, 0u);
    s->state = SEQ_PLAY;
    return 1;
}

int seq_finish(seq_t *s, int play)
{
    uint32_t pos = s->pos;
    s->state = SEQ_IDLE;
    if (!s->n) {
        s->len = 0u;
        seq_stop(s);
        return 0;
    }
    if (s->quant || s->click) {     /* on a grid: whole bars */
        uint32_t bars = (pos + SEQ_BAR / 2u) / SEQ_BAR;
        s->len = (bars ? bars : 1u) * SEQ_BAR;
    } else {
        s->len = pos ? pos : 1u;    /* free: exactly as long as it was played */
    }
    rebuild(s);
    if (!play) {
        seq_stop(s);
        return 1;
    }
    seek(s, pos >= s->len ? pos - s->len : pos);    /* the time goes on: no hiccup at the join */
    s->state = SEQ_PLAY;
    return 1;
}

int seq_feed(seq_t *s, const seq_ev_t *now)
{
    seq_ev_t e = *now;
    const seq_ev_t *last;
    uint32_t v, gates = now->gf & 15u, lg, onset = 0u, voice = 0u, expr = 0u;

    e.gf &= (uint8_t)~SEQ_F_ONSET;
    if (s->state == SEQ_ARMED) {
        if (!gates)
            return 0;
        s->n = 0u;
        s->pos = 0u;
        s->acc = 0u;
        s->state = SEQ_REC;
    }
    if (s->state != SEQ_REC)
        return 0;
    e.t = s->pos;
    if (!s->n) {
        if (!gates)
            return 0;               /* a silent start is the loop's own */
        e.gf |= SEQ_F_ONSET;
        s->ev[s->n++] = e;
        return 0;
    }
    last = &s->ev[s->n - 1u];
    lg = last->gf & 15u;
    for (v = 0u; v < SEQ_VOICES; v++) {
        uint32_t g = (gates >> v) & 1u, a = seq_prs(&e, v), b = seq_prs(last, v);
        if (g && (!((lg >> v) & 1u) || e.note[v] != last->note[v]))
            onset = 1u;
        if (g && ((a > b ? a - b : b - a) >= 2u || (!a && b)))
            expr = 1u;
    }
    voice = onset || gates != lg;
    if (!voice && !(expr && e.t - last->t >= PRS_GAP))
        return 0;
    if (onset)
        e.gf |= SEQ_F_ONSET;
    if (s->n == SEQ_MAX_EVENTS)
        return 1;
    if (!voice && s->n >= SEQ_MAX_EVENTS - SEQ_MAX_EVENTS / 8u)
        return 0;                   /* nearly full: the room left is for notes */
    if (s->n == SEQ_MAX_EVENTS - 1u) {      /* the last slot ends every note */
        e.gf &= (uint8_t)~(15u | SEQ_F_ONSET);
        s->ev[s->n++] = e;
        return 1;
    }
    s->ev[s->n++] = e;
    return 0;
}

uint32_t seq_advance(seq_t *s, uint32_t frames)
{
    uint32_t chg = 0u, st = s->state, old, pos, d;

    if (s->force) {
        s->force = 0u;
        chg = SEQ_CHG_VOICE | SEQ_CHG_EXPR;
    }
    if (st == SEQ_IDLE || st == SEQ_ARMED)
        return chg;

    /* ticks = frames * bpm * PPQ / (60 * SR), the remainder kept: no drift */
    s->acc += frames * s->bpm * SEQ_PPQ;
    d = s->acc / (60u * SEQ_SR);
    s->acc -= d * (60u * SEQ_SR);

    if (st != SEQ_PLAY) {
        old = s->pos;
        pos = old + d;
        if (st == SEQ_COUNT && pos >= SEQ_BAR) {
            pos -= SEQ_BAR;
            s->n = 0u;
            s->state = SEQ_REC;
        }
        if (s->click && pos / SEQ_PPQ != old / SEQ_PPQ)
            s->click_req = (pos / SEQ_PPQ) % 4u ? 1u : 2u;
        s->pos = pos;
        return chg;
    }

    /* Events due now play before the clock moves on, so one at tick 0 sounds at once. */
    pos = s->pos;
    for (;;) {
        while (s->idx < s->n && s->eff[s->idx] <= pos && s->eff[s->idx] < s->len) {
            const seq_ev_t *e = &s->ev[s->idx++];
            if ((e->gf & SEQ_F_ONSET) || (e->gf & 15u) != (s->cur.gf & 15u))
                chg |= SEQ_CHG_VOICE;
            if (e->gf & SEQ_F_ONSET)
                s->onsets++;
            chg |= SEQ_CHG_EXPR;
            s->cur = *e;
        }
        if (!d)
            break;
        pos += d;
        d = 0u;
        if (pos >= s->len) {
            if (!s->loop) {
                seq_stop(s);
                return SEQ_CHG_VOICE | SEQ_CHG_EXPR;
            }
            pos %= s->len;
            s->idx = 0u;
            if (s->eff[0] != 0u) {  /* the loop starts with a silence */
                set_off(s);
                chg |= SEQ_CHG_VOICE | SEQ_CHG_EXPR;
            }
        }
    }
    s->pos = pos;
    return chg;
}

/* --------------------------------------------------------------- storage --- */
static uint32_t sum_events(const seq_t *s)
{
    const uint8_t *p = (const uint8_t *)s->ev;
    uint32_t h = 2166136261u, i, n = s->n * (uint32_t)sizeof(seq_ev_t);
    for (i = 0u; i < n; i++)
        h = (h ^ p[i]) * 16777619u;
    return h;
}

uint32_t seq_parts(const seq_t *s)
{
    return s->n ? (s->n + SEQ_PART_EVENTS - 1u) / SEQ_PART_EVENTS : 1u;
}

uint32_t seq_pack(const seq_t *s, uint32_t p, uint8_t *buf)
{
    seq_hdr_t h;
    uint32_t first = p * SEQ_PART_EVENTS, n = s->n > first ? s->n - first : 0u;
    if (n > SEQ_PART_EVENTS) n = SEQ_PART_EVENTS;
    memset(&h, 0, sizeof h);
    h.magic = SEQ_MAGIC;
    h.ver = SEQ_VER;
    h.part = (uint8_t)p;
    h.parts = (uint8_t)seq_parts(s);
    h.quant = s->quant;
    h.gen = s->gen;
    h.n = (uint16_t)s->n;
    h.len = s->len;
    h.bpm = s->bpm;
    h.loop = s->loop;
    h.click = s->click;
    h.sum = sum_events(s);
    memcpy(buf, &h, sizeof h);
    memcpy(buf + sizeof h, &s->ev[first], n * sizeof(seq_ev_t));
    return (uint32_t)(sizeof h + n * sizeof(seq_ev_t));
}

static int sane(const seq_t *s)
{
    uint32_t i, v;
    if (s->n && !s->len) return 0;
    for (i = 0u; i < s->n; i++) {
        const seq_ev_t *e = &s->ev[i];
        if (i && e->t < s->ev[i - 1u].t) return 0;
        for (v = 0u; v < SEQ_VOICES; v++)
            if (e->note[v] < -1 || e->vel[v] > 127u) return 0;
    }
    return 1;
}

int seq_unpack(seq_t *s, int (*get)(uint32_t p, uint8_t *buf, uint32_t cap), uint8_t *buf)
{
    seq_hdr_t h, h0;
    uint32_t p = 0u, parts = 1u;

    seq_init(s);
    memset(&h0, 0, sizeof h0);
    for (p = 0u; p < parts; p++) {
        int got = get(p, buf, SEQ_PART_BYTES);
        uint32_t first = p * SEQ_PART_EVENTS, n;
        if (got < (int)sizeof h)
            goto bad;
        memcpy(&h, buf, sizeof h);
        if (h.magic != SEQ_MAGIC || h.ver != SEQ_VER || h.part != p)
            goto bad;
        if (!p) {
            h0 = h;
            if (h.n > SEQ_MAX_EVENTS || h.quant >= SEQ_NQ || h.loop > 1u || h.click > 1u ||
                h.bpm < SEQ_BPM_MIN || h.bpm > SEQ_BPM_MAX)
                goto bad;
            s->n = h.n;
            parts = seq_parts(s);
        }
        if (h.gen != h0.gen || h.n != h0.n || h.sum != h0.sum || h.parts != parts)
            goto bad;               /* a save cut short: parts of two takes */
        n = h0.n - first;
        if (n > SEQ_PART_EVENTS) n = SEQ_PART_EVENTS;
        if ((uint32_t)got != sizeof h + n * sizeof(seq_ev_t))
            goto bad;
        memcpy(&s->ev[first], buf + sizeof h, n * sizeof(seq_ev_t));
    }
    s->len = h0.len;
    if (sum_events(s) != h0.sum || !sane(s))
        goto bad;
    s->gen = h0.gen;
    s->bpm = h0.bpm;
    s->quant = h0.quant;
    s->loop = h0.loop;
    s->click = h0.click;
    rebuild(s);
    return 1;
bad:
    seq_init(s);
    return 0;
}
