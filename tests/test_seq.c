/* SPDX-License-Identifier: MIT
 * Unit tests of the one-track sequencer (app/seq.c). */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "seq.h"

static seq_t s, r;
static uint8_t flash[SEQ_PARTS][SEQ_PART_BYTES];
static int flen[SEQ_PARTS];

static int get(uint32_t p, uint8_t *b, uint32_t cap)
{
    if (flen[p] < 0 || (uint32_t)flen[p] > cap) return -1;
    memcpy(b, flash[p], (size_t)flen[p]);
    return flen[p];
}
static void save(seq_t *q)
{
    q->gen++;
    for (uint32_t p = 0; p < seq_parts(q); p++) flen[p] = (int)seq_pack(q, p, flash[p]);
}
static seq_ev_t st(int n, int gates)
{
    seq_ev_t e;
    memset(&e, 0, sizeof e);
    for (int v = 0; v < 4; v++) { e.note[v] = (int8_t)(n - 12 * (3 - v) / 2); e.vel[v] = 100; }
    e.gf = (uint8_t)gates;
    e.chord = 3;
    return e;
}
static void feed(int n, int gates) { seq_ev_t e = st(n, gates); assert(!seq_feed(&s, &e)); }
static void to(uint32_t t) { while (s.pos < t) (void)seq_advance(&s, 64); }

int main(void)
{
    uint8_t buf[SEQ_PART_BYTES];
    static int lead[4000], gate[4000];
    uint32_t i;

    /* Free loop: what comes back is what was sung, block for block, over three passes. */
    seq_init(&s);
    assert(!seq_play(&s));
    seq_arm(&s);
    for (i = 0; i < 100; i++) (void)seq_advance(&s, 256);
    assert(s.state == SEQ_ARMED && s.n == 0);
    srand(7);
    int n = 60, g = 15;
    for (i = 0; i < 4000; i++) {
        if (i && rand() % 25 == 0) { n = 55 + rand() % 20; g = rand() % 4 ? 15 : 0; }
        feed(n, g);
        lead[i] = n; gate[i] = g;
        (void)seq_advance(&s, 256);
    }
    assert(s.state == SEQ_REC && s.n > 50);
    assert(seq_finish(&s, 1) && s.state == SEQ_PLAY);
    uint32_t bad = 0;
    for (i = 0; i < 12000; i++) {
        (void)seq_advance(&s, 256);
        uint32_t k = i % 4000;
        if ((s.cur.gf & 15) != gate[k] || (gate[k] && s.cur.note[3] != lead[k])) bad++;
    }
    printf("free loop: %u events, %u of 12000 blocks off by a block\n", s.n, bad);
    fflush(stdout);
    assert(bad < 12000 / 20);
    printf("PASS: loop sings the take back\n");

    /* Clock: a minute at 120 bpm is 120 beats, whatever the block size; no drift. */
    s.bpm = 120; s.len = 10000000; s.pos = 0; s.acc = 0; s.idx = s.n;
    for (i = 0; i < 60u * 44100u / 60u; i++) (void)seq_advance(&s, 60);
    assert(s.pos == 120 * SEQ_PPQ);
    printf("PASS: clock has no drift\n");

    /* Count-in, whole bars, quantize keeps lengths and repeated notes apart, and undoes. */
    seq_init(&s);
    s.click = 1; s.bpm = 120;
    seq_arm(&s);
    assert(s.state == SEQ_COUNT);
    while (s.state == SEQ_COUNT) (void)seq_advance(&s, 64);
    assert(s.pos < 5);
    to(25);   feed(60, 15); to(450);  feed(60, 0);
    to(515); feed(60, 15); to(750); feed(60, 0);
    to(940); feed(64, 15); to(1500); feed(64, 0);
    to(1850);
    s.quant = SEQ_Q_4;
    assert(seq_finish(&s, 1) && s.len == SEQ_BAR);
    assert(s.eff[0] == 0 && s.eff[2] == 480 && s.eff[4] == 960);
    assert(s.eff[1] == s.ev[1].t - s.ev[0].t && s.eff[1] <= 460);
    assert(s.eff[5] - s.eff[4] == s.ev[5].t - s.ev[4].t);
    s.quant = SEQ_Q_OFF;
    seq_requantize(&s);
    for (i = 0; i < s.n; i++) assert(s.eff[i] == s.ev[i].t);
    printf("PASS: count-in, bars and non-destructive quantize\n");

    /* One shot ends silent. */
    s.loop = 0;
    assert(seq_play(&s));
    for (i = 0; i < 10000; i++) (void)seq_advance(&s, 64);
    assert(s.state == SEQ_IDLE && !(s.cur.gf & 15));
    printf("PASS: loop off stops at the end, silent\n");

    /* An armed take given up keeps the old track. */
    i = s.n;
    s.click = 0; seq_arm(&s); seq_stop(&s);
    assert(s.n == i && seq_play(&s));
    s.click = 1; seq_arm(&s); (void)seq_advance(&s, 256); seq_stop(&s);
    assert(s.n == i);
    printf("PASS: cancelling keeps the old track\n");

    /* Full: it ends by itself, silent, and every quantize setting keeps time in order. */
    seq_init(&s);
    seq_arm(&s);
    int full = 0;
    for (i = 0; i < 200000 && !full; i++) {
        seq_ev_t e = st(50 + rand() % 30, 15);
        e.prs[0] = e.prs[1] = (uint8_t)rand();
        full = seq_feed(&s, &e);
        (void)seq_advance(&s, 64u + (uint32_t)rand() % 3000u);
    }
    assert(full && s.n == SEQ_MAX_EVENTS && !(s.ev[s.n - 1].gf & 15));
    for (uint8_t q = 0; q < SEQ_NQ; q++) {
        s.quant = q;
        s.state = SEQ_REC;
        assert(seq_finish(&s, 0));
        for (i = 1; i < s.n; i++) assert(s.eff[i] >= s.eff[i - 1]);
    }
    printf("PASS: a full track (%u events) ends clean\n", s.n);

    /* Saved and loaded whole; a torn save, a damaged byte or nothing at all is refused. */
    save(&s);
    assert(seq_parts(&s) == SEQ_PARTS && seq_unpack(&r, get, buf));
    assert(r.n == s.n && r.len == s.len && r.quant == s.quant && !memcmp(r.ev, s.ev, sizeof r.ev));
    flash[2][500] ^= 1;
    assert(!seq_unpack(&r, get, buf) && r.n == 0 && r.bpm == 100);
    flash[2][500] ^= 1;
    s.gen++;
    flen[0] = (int)seq_pack(&s, 0, flash[0]);
    assert(!seq_unpack(&r, get, buf));
    for (i = 0; i < SEQ_PARTS; i++) flen[i] = -1;
    assert(!seq_unpack(&r, get, buf));
    printf("PASS: storage\nALL SEQUENCER TESTS PASSED\n");
    return 0;
}
