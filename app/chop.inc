/* SPDX-License-Identifier: MIT
 * The sample: a piece of the take's voice (an "oh", a word), said by every key at its own pitch.
 *
 * The vocoder's recording has no pitch, only what the mouth did, so a key gives the sample its note without making it
 * faster or slower. The piece is a copy: a new take can be recorded while it is played. Included by app.c. */

#define CHOP_MAX 200u                   /* frames, about 2 s */
#define CHOP_MAGIC 0x31504843u          /* "CHP1" */
#define CHOP_AT (VREC_AT + 0x1C000u)    /* a sector after the voice's (6000 * 18 + 32 bytes) */
enum { CHOP_OFF = 0, CHOP_ONCE, CHOP_HOLD, CHOP_LOOP, CHOP_REV, CHOP_NMODES };
static const char *const CHOP_NAME[CHOP_NMODES] = {"OFF", "ONCE", "HOLD", "LOOP", "REVERSE"};

typedef struct {
    uint32_t magic, sum;
    uint32_t start;                     /* where it was in the take */
    uint16_t n;                         /* its frames, 0 = none */
    uint16_t spf;                       /* samples a frame */
    uint8_t mode, speed;                /* CHOP_*; percent */
    uint16_t peak;                      /* its loudest frame: what HOLD stays on */
} chop_t;

static uint8_t chop_buf[CHOP_MAX][VOC_FRAME] PLAT_POOL;
static chop_t chop = {0u, 0u, 0u, 0u, 413u, CHOP_OFF, 100u, 0u};
static uint8_t chop_dirty;
static volatile uint32_t chop_trig;     /* a key went down */
static float chop_pos;                  /* the render's, in frames */

static int chop_on(void) { return chop.mode != CHOP_OFF && chop.n != 0u; }

/* The render, with keys held or let go (not while the track sings): n samples of the sample. */
static void chop_play(voc_t *v, uint32_t n)
{
    static uint32_t seen;
    const uint32_t len = chop.n;
    uint32_t at, nx;
    float t;
    if (seen != chop_trig) {
        seen = chop_trig;
        chop_pos = 0.0f;
    }
    if (chop.mode == CHOP_LOOP)
        while (chop_pos >= (float)len) chop_pos -= (float)len;
    if (chop.mode == CHOP_HOLD && chop_pos > (float)chop.peak)
        chop_pos = (float)chop.peak;    /* the vowel, for as long as the key */
    at = (uint32_t)chop_pos;
    t = chop_pos - (float)at;
    if (at >= len) {
        voc_play(v, 0, 0, 0.0f);        /* said: quiet until the next key */
        return;
    }
    nx = at + 1u < len ? at + 1u : chop.mode == CHOP_LOOP ? 0u : len;
    if (chop.mode == CHOP_REV)
        voc_play(v, chop_buf[len - 1u - at], nx < len ? chop_buf[len - 1u - nx] : 0, t);
    else
        voc_play(v, chop_buf[at], nx < len ? chop_buf[nx] : 0, t);
    chop_pos += (float)n * (float)chop.speed * 0.01f / (float)chop.spf;
}

/* Take [start, start + n) of the voice. */
static void chop_take(int32_t start, int32_t n)
{
    const int32_t total = (int32_t)vrec_n;
    uint32_t f, i, b;
    if (total < 8 || seq.state == SEQ_REC)
        return;
    n = clamp(n, 4, (int32_t)CHOP_MAX);
    if (n > total) n = total;
    start = clamp(start, 0, total - n);
    f = plat_lock();
    for (i = 0u; i < (uint32_t)n; i++)
        for (b = 0u; b < VOC_FRAME; b++)
            chop_buf[i][b] = vrec[(uint32_t)start + i][b];
    chop.peak = 0u;
    for (i = 1u; i < (uint32_t)n; i++)
        if (chop_buf[i][VOC_BANDS + 1u] > chop_buf[chop.peak][VOC_BANDS + 1u]) chop.peak = (uint16_t)i;
    chop.start = (uint32_t)start;
    chop.n = (uint16_t)n;
    chop.spf = (uint16_t)clamp((int32_t)(vrec_ft * 11025u / (2u * seq.bpm)), 64, 20000);        /* ticks -> samples */
    plat_unlock(f);
    chop_trig++;                        /* a held key says it at once */
    chop_dirty = 1u;
}

/* The next syllable after frame from (from the top again after the last): where the voice rises out of a dip, to its
 * next dip. 0 = nobody speaks. */
static int chop_next(uint32_t from)
{
    const uint32_t total = vrec_n;
    uint32_t i, pass, top = 0u, th;
    if (total < 8u)
        return 0;
    for (i = 0u; i < total; i++)
        if (vrec[i][VOC_BANDS + 1u] > top) top = vrec[i][VOC_BANDS + 1u];
    th = top / 4u;
    if (top < 24u)
        return 0;
    for (pass = 0u; pass < 2u; pass++) {
        uint32_t hi = 0u, lo = 0u;      /* the last peak; the valley after it (0 at the top: any voice is a start) */
        i = pass ? 0u : from;
        if (i) { hi = vrec[i][VOC_BANDS + 1u]; lo = hi; }
        for (; i < total; i++) {
            const uint32_t l = vrec[i][VOC_BANDS + 1u];
            if (l < lo) lo = l;
            if (l > hi) hi = l;
            if (l > th && l > lo + top / 5u && lo * 3u <= hi * 2u) {
                uint32_t pk = l, k = i, s = i;
                while (s && vrec[s - 1u][VOC_BANDS + 1u] < vrec[s][VOC_BANDS + 1u] && i - s < 12u) s--;
                for (; k < total && k - s < CHOP_MAX; k++) {
                    const uint32_t e = vrec[k][VOC_BANDS + 1u];
                    if (e > pk) pk = e;
                    if (k - s > 8u && e * 3u < pk && (e < th / 2u || (k + 1u < total && vrec[k + 1u][VOC_BANDS + 1u] >= e))) break;
                }
                chop_take((int32_t)s, (int32_t)(k - s) + 1);
                return 1;
            }
        }
    }
    return 0;
}

static int chop_store(void)
{
    chop_t h = chop;
    uint32_t off, bytes = (uint32_t)chop.n * VOC_FRAME;
    h.magic = CHOP_MAGIC;
    h.sum = vrec_sum(&chop_buf[0][0], bytes);
    if (plat_data_erase(CHOP_AT)) return -1;
    for (off = 0u; off < bytes; off += 256u)
        if (plat_data_write(CHOP_AT + 32u + off, &chop_buf[0][0] + off, bytes - off < 256u ? bytes - off : 256u)) return -1;
    if (plat_data_write(CHOP_AT, &h, sizeof h)) return -1;
    chop_dirty = 0u;
    return 0;
}

static void chop_load(void)
{
    const uint8_t *p = plat_data(CHOP_AT);
    chop_t h;
    uint32_t i;
    if (!p) return;
    for (i = 0u; i < sizeof h; i++) ((uint8_t *)&h)[i] = p[i];
    if (h.magic != CHOP_MAGIC || !h.n || h.n > CHOP_MAX || h.spf < 64u || h.peak >= h.n || h.mode >= CHOP_NMODES || h.speed < 25u || h.speed > 200u) return;
    for (i = 0u; i < h.n * VOC_FRAME; i++) (&chop_buf[0][0])[i] = p[32u + i];
    if (vrec_sum(&chop_buf[0][0], h.n * VOC_FRAME) != h.sum) return;
    chop = h;
}
