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
static float run(int play, int mic, float drive, float *peak)
{
    static voc_t v;
    float car[N], mod[N], out[N], ph[3] = {0.0f, 0.0f, 0.0f}, mp = 0.0f;
    double sq = 0.0;
    uint32_t b, i, k, n = 0u;
    voc_init(&v);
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
    printf(fails ? "vocoder: %d FAILED\n" : "vocoder: all ok\n", fails);
    return fails != 0;
}
