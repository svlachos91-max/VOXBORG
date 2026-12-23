/* SPDX-License-Identifier: MIT
 * CHOIR-1 one-track performance sequencer (looper).
 *
 * It records what the four mouths sang (notes, gates, velocities, pressure, chord), not the keys pressed: the
 * harmonizer depends on its history, so replaying keys would give other chords. Every event is a full snapshot of the
 * four voices, so any seek, loop wrap or stop lands on a known state and no note can hang.
 *
 * Pure C99, integer only. The audio render owns the clock (seq_advance); everything else is called from the main loop
 * with the audio interrupt locked out. */
#pragma once
#include <stdint.h>

#define SEQ_PPQ 480u
#define SEQ_BAR (SEQ_PPQ * 4u)
#define SEQ_SR 44100u
#define SEQ_VOICES 4u
#define SEQ_BPM_MIN 40u
#define SEQ_BPM_MAX 240u

#define SEQ_PARTS 4u                /* store objects a track may take */
#define SEQ_PART_BYTES 3840u        /* PLAT_STORE_MAX */
#define SEQ_PART_EVENTS 238u        /* (3840 - 28) / 16 */
#define SEQ_MAX_EVENTS (SEQ_PARTS * SEQ_PART_EVENTS)

enum { SEQ_IDLE = 0, SEQ_ARMED, SEQ_COUNT, SEQ_REC, SEQ_PLAY };
enum { SEQ_Q_OFF = 0, SEQ_Q_4, SEQ_Q_8, SEQ_Q_16, SEQ_NQ };
enum { SEQ_CHG_VOICE = 1, SEQ_CHG_EXPR = 2 };

#define SEQ_F_ONSET 0x10u           /* a voice started or changed note here */
#define SEQ_F_LAG 0x20u             /* sung in Auto-Choir: the backing mouths lag */
#define SEQ_NO_CHORD 0xFFu

typedef struct {
    uint32_t t;                     /* ticks from the start of the track */
    int8_t note[SEQ_VOICES];        /* -1 = never sung */
    uint8_t vel[SEQ_VOICES];
    uint8_t gf;                     /* gates in the low nibble, SEQ_F_* above */
    uint8_t chord;                  /* root << 4 | quality, SEQ_NO_CHORD */
    uint8_t prs[2];                 /* pressure per voice, 4 bits each */
} seq_ev_t;

typedef struct {
    seq_ev_t ev[SEQ_MAX_EVENTS];
    uint32_t eff[SEQ_MAX_EVENTS];   /* playback time of each event: ev.t, quantized */
    uint32_t n;
    uint32_t len;                   /* loop length in ticks, 0 = no track */

    uint16_t bpm;
    uint8_t quant, loop, click;

    volatile uint8_t state;
    volatile uint32_t pos;          /* ticks (SEQ_COUNT: ticks counted in) */
    uint32_t acc;                   /* fraction of a tick */
    uint32_t idx;                   /* next event to play */
    seq_ev_t cur;                   /* what the track sings now */
    volatile uint32_t onsets;       /* played onsets, for the mouths' bounce */
    uint8_t force;                  /* cur changed outside seq_advance */
    volatile uint8_t click_req;     /* 1 beat, 2 bar */
    uint16_t gen;                   /* save generation */
} seq_t;

void seq_init(seq_t *s);

/* Transport (main loop). */
void seq_arm(seq_t *s);                          /* waits for the first note, or counts a bar in with the click on */
void seq_stop(seq_t *s);                         /* stops playing, or gives up an armed take (the old track stays) */
void seq_clear(seq_t *s);                        /* no track any more; tempo, quantize, loop and click stay */
int seq_play(seq_t *s);                          /* from the top; 0 = nothing recorded */
int seq_finish(seq_t *s, int play);              /* closes the take; 0 = it was empty */
int seq_feed(seq_t *s, const seq_ev_t *now);     /* the live voices (t and SEQ_F_ONSET ignored); 1 = track full */
void seq_requantize(seq_t *s);                   /* after quant changed */

/* Audio render: n frames went by. Returns SEQ_CHG_*. */
uint32_t seq_advance(seq_t *s, uint32_t frames);

/* Storage: part p of the track into buf; its bytes. load: parts from get(), 1 = a whole, sane track. */
uint32_t seq_parts(const seq_t *s);
uint32_t seq_pack(const seq_t *s, uint32_t p, uint8_t *buf);
int seq_unpack(seq_t *s, int (*get)(uint32_t p, uint8_t *buf, uint32_t cap), uint8_t *buf);

static inline uint32_t seq_prs(const seq_ev_t *e, uint32_t v)
{
    return (uint32_t)(e->prs[v >> 1] >> ((v & 1u) * 4u)) & 15u;
}
