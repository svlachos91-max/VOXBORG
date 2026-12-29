/* SPDX-License-Identifier: MIT
 * The vocoder's recorded voice: it comes back as loud as it was said, and LEVEL turns it up and down afterwards. */
#include <math.h>
#include <stdio.h>
#include "vocoder.h"

#define N 32u
#define BLOCKS 4134u            /* 3 s */
#define PER 14u                 /* a frame about every 10 ms */
static uint8_t rec[BLOCKS / PER + 2u][VOC_FRAME];
static int fails;
static void ok(int c, const char *what, float x) { printf("  %s %s (%.2f)\n", c ? "ok  " : "FAIL", what, (double)x); fails += !c; }

/* 3 s over a sawtooth chord; play: the recorded voice, else live (mic: a made-up voice, or the robot). Returns dB. */
static int8_t eq[VOC_EQS];
static float band[VOC_BANDS];
static float run(int play, int mic, float drive, float *peak)
{
    static voc_t v;
    float car[N], mod[N], out[N], ph[3] = {0.0f, 0.0f, 0.0f}, mp = 0.0f;
    double sq = 0.0;
    uint32_t b, i, k, n = 0u;
    voc_init(&v);
    voc_set_eq(&v, eq);
    *peak = 0.0f;
    for (b = 0u; b < BLOCKS; b++) {
        float t = (float)b * (float)N / 44100.0f, say = 0.5f - 0.5f * cosf(t * 18.0f);
        for (i = 0u; i < N; i++) {
            car[i] = 0.0f;
            for (k = 0u; k < 3u; k++) {
                ph[k] += (130.8f + 33.0f * (float)k) / 44100.0f;
                if (ph[k] >= 1.0f) ph[k] -= 1.0f;
                car[i] += (ph[k] - 0.5f) * 0.3f;
            }
            mp += 120.0f / 44100.0f;
            if (mp >= 1.0f) mp -= 1.0f;
            mod[i] = (mp - 0.5f) * 0.3f * say;
        }
        if (play)
            voc_play(&v, rec[b / PER], rec[b / PER + 1u], (float)(b % PER) / (float)PER);
        voc_process(&v, car, !play && mic ? mod : 0, out, N, drive, 4.0f);
        if (!play && b % PER == 0u)
            voc_store(&v, rec[b / PER]);
        if (b >= BLOCKS / 3u)
            for (i = 0u; i < N; i++, n++) {
                sq += (double)out[i] * (double)out[i];
                if (fabsf(out[i]) > *peak) *peak = fabsf(out[i]);
            }
    }
    for (b = 0u; b < VOC_BANDS; b++)
        band[b] = 20.0f * log10f(v.eq[b]);
    return (float)(10.0 * log10(sq / (double)n + 1e-12));
}

int main(void)
{
    static const float D[3] = {0.4f, 1.0f, 1.5f};
    float pk, live, back;
    int mic, d;
    for (mic = 0; mic < 2; mic++)
        for (d = 0; d < 3; d++) {
            live = run(0, mic, D[d], &pk);
            back = run(1, mic, D[d], &pk);
            printf("%s, drive %.1f: live %.1f dB, back %.1f dB\n", mic ? "voice" : "robot", (double)D[d], (double)live, (double)back);
            ok(fabsf(back - live) < 1.5f, "comes back as loud as it was", back - live);
        }
    run(0, 1, 1.0f, &pk);
    live = run(1, 1, 1.0f, &pk);
    back = run(1, 1, 0.5f, &pk);
    ok(back - live < -4.0f && back - live > -8.0f, "LEVEL 25%: about 6 dB down", back - live);
    back = run(1, 1, 2.0f, &pk);
    ok(back - live > 2.0f, "LEVEL 100%: louder", back - live);
    ok(pk < 0.85f, "and still limited", pk);
    back = run(1, 1, 0.0f, &pk);
    ok(back < -80.0f, "LEVEL 0: silent", back);
    {   /* the equalizer, on the recorded voice */
        float flat = run(1, 1, 1.0f, &pk);
        ok(flat == live, "flat: exactly the sound without it", flat - live);
        eq[0] = -12; eq[3] = 6;
        back = run(1, 1, 1.0f, &pk);
        ok(back < flat - 1.0f, "less low: quieter", back - flat);
        ok(fabsf(band[0] + 12.0f) < 0.1f && fabsf(band[15] - 6.0f) < 0.1f, "low -12 dB, high +6 dB", band[0]);
        ok(fabsf(band[7]) < 0.1f && band[3] > -12.0f && band[3] < -2.0f, "a slope in between", band[3]);
        eq[0] = eq[1] = eq[2] = eq[3] = 12;
        back = run(1, 1, 2.0f, &pk);
        ok(pk < 0.85f, "everything up: still limited", pk);
        eq[0] = eq[1] = eq[2] = eq[3] = 0;
        run(0, 1, 1.0f, &pk);
        live = run(1, 1, 1.0f, &pk);
        eq[0] = eq[1] = eq[2] = eq[3] = 9;
        run(0, 1, 1.0f, &pk);           /* recorded with it on.. */
        eq[0] = eq[1] = eq[2] = eq[3] = 0;
        ok(fabsf(run(1, 1, 1.0f, &pk) - live) < 0.01f, "it is not in the recording", pk);
    }
    printf(fails ? "vocoder: %d FAILED\n" : "vocoder: all ok\n", fails);
    return fails != 0;
}
