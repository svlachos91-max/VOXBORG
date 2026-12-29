/* SPDX-License-Identifier: MIT
 * CHOIR-1 16-band channel vocoder: a voice (microphone, or the computer's audio on an FM-1) or a built-in talking robot
 * shapes the choir's held notes. Float only, no libm, block based. */
#pragma once
#include <stdint.h>

#define VOC_BANDS 16u
#define VOC_CHUNK 32u
#define VOC_EQS 4u                   /* the equalizer's knobs */
#define VOC_EQ_MAX 12                /* dB, up and down */
#define VOC_FRAME (VOC_BANDS + 2u)   /* bytes of one recorded moment: the bands, the hiss, the level */
enum { VOC_SRC_MIC = 0, VOC_SRC_ROBOT = 1, VOC_NSRC = 2 };

typedef struct { float b0, a1, a2; } voc_coef_t;
typedef struct { float s1, s2; } voc_st_t;

typedef struct {
    voc_coef_t an[VOC_BANDS], sy[VOC_BANDS];
    voc_st_t sa[VOC_BANDS][2], ss[VOC_BANDS][2];
    float env[VOC_BANDS];
    float tgt[VOC_BANDS];       /* the robot's */
    float tilt[VOC_BANDS];
    float eq[VOC_BANDS], eq_to[VOC_BANDS];      /* the equalizer: each band's gain, and where it is going */
    int8_t eq_db[VOC_EQS];
    int32_t shift;              /* semitones, of the filters in sy */
    float pre;                  /* pre-emphasis memory */
    float raw[VOC_BANDS];       /* the input's bands before the noise is taken out; env: after */
    float floor[VOC_BANDS];     /* the room's own noise in each band */
    float rms, agc;             /* input leveller */
    float hush;
    float room;                 /* the room's noise, all bands */
    float gate;                 /* 0 nobody speaks .. 1 */
    uint32_t hold;              /* samples the gate stays open after the voice */
    float lim;                  /* output limiter's gain */
    float hiss;                 /* 0..1: how much of the input is s, sh, f.. */
    float level;                /* 0..1: how loud it speaks now (the mouths follow) */
    float drive;                /* the last block's */
    float talk_ph;              /* the robot's syllable */
    uint32_t talk_n, rng;
    uint8_t from_mic;
    uint8_t play;               /* a recorded voice speaks (voc_play), not the microphone or the robot */
} voc_t;

void voc_init(voc_t *v);
/* What it says now into 18 bytes, without the drive (it is applied again on the way back, so a recorded voice can be
 * turned up and down), and back: between frames a and b (0 = silence), t 0..1. play off: voc_live. */
void voc_store(const voc_t *v, uint8_t *f);
void voc_play(voc_t *v, const uint8_t *a, const uint8_t *b, float t);
void voc_live(voc_t *v);
void voc_set_shift(voc_t *v, int32_t semitones);
/* Low, low mid, high mid, high, in dB: on the way out, so on a recorded voice too, which stays as it was said. */
void voc_set_eq(voc_t *v, const int8_t db[VOC_EQS]);
/* How loud band b sounds now, equalized: 0..1 over 60 dB, for a meter. */
float voc_band_level(const voc_t *v, uint32_t b);
/* n <= VOC_CHUNK samples: car the choir's raw tone, mod the speech or 0 (the robot then talks, rate syllables a
 * second); drive 0..2, 1 = as levelled. out: the vocoded tone, replaced. */
void voc_process(voc_t *v, const float *car, const float *mod, float *out, uint32_t n, float drive, float rate);
