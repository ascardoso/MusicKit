/*
  dsp_native.c
  Defined In: The MusicKit

  Description:
    A native synthesis engine behind the libdsp API.

    The MusicKit was written for a Motorola DSP56001 running the Music Kit
    monitor: MKOrchestra allocates DSP memory, loads unit generator code into P
    memory and arguments into X, Y and L memory, and sends time-stamped pokes.
    This file keeps that contract, so MKOrchestra, MKUnitGenerator and the
    synthpatches run unchanged, but does not emulate the processor. A unit
    generator's program is a single opcode word (see dsp_native_ops.h) naming a
    C kernel, and the "orchestra loop" walks P memory calling those kernels.

    Arithmetic follows the 56001: 24 bit fractional words, 48 bit long words,
    accumulators with guard bits, rounding, and saturation on store. The
    kernels were written from the unit generator sources in
    Motorola56K/dsp/ugsrc, by Julius Smith, David Jaffe and others.

    Timing, when writing a soundfile: rendering is driven by the messages. They
    arrive in time order, so on receiving one stamped T, every tick that starts
    before T can be computed first and the message then applied. This makes
    rendering deterministic and as fast as the machine allows.

    Timing, when playing live: time is kept by the sound device. Messages wait in
    a queue, as they did in the DSP's "timed message queue", and a thread computes
    ticks just ahead of what the device needs, applying each message at the same
    tick as it would be in a soundfile. A message that arrives too late is
    applied at once.

    There is no sound input yet: sound-in reads as silence.
*/
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <pthread.h>
#include "MKDSPDefines.h"
#include "dsp_types.h"
#include "dsp_structs.h"
#include "dsp.h"
#include "dsp_native_ops.h"
#include "dsp_soundout.h"

#define NTICK     16
#define NCHANS    2
#define MEMSIZE   0x10000
#define MEMMASK   0xffff
#define MAXDSPS   16

/* Memory map. The on-chip limits are compiled in to MKOrchestra.m. Off chip, X,
   Y and P are separate, as on the 192K (non-overlaid) memory expansion board. */
#define EXT_LOW   0x2000
#define EXT_HIGH  0xfdff
#define SYS_X     0xfe00    /* Monitor variables in X memory */

/* The program words MKOrchestra itself puts in P memory. */
#define OP_NOOP       0x000000
#define OP_JUMP       0x0af080  /* followed by an address word */
#define OP_SHORTJUMP  0x0c0000  /* 12 bit address; always back to loop start */
#define OP_LOOPBEGIN  0x0bf080  /* first word of orchloopbegin */
#define LOOPBEGIN_LENGTH 8      /* up to, not including, the looper word */

typedef int32_t word;           /* a 24 bit word, sign extended */
typedef int64_t accum;          /* 48 bit fraction plus guard bits */

typedef enum {
    SEND_WORD, SEND_LONG, SEND_WORDS, SEND_SHORTS, FILL, COPY, START_WRITING,
    PAUSE, NOTHING
} MessageKind;

typedef struct Message {
    MessageKind kind;
    DSPMemorySpace space;
    int addr, skip, count;
    int value, low;             /* for COPY, value is the source address */
    const void *data;           /* for SEND_WORDS and SEND_SHORTS */
    int64_t stamp;
    struct Message *next;
} Message;

typedef struct { Message *first, *last; } Queue;

typedef struct {
    /* A vector that starts at the last address must not run off the end. */
    word x[MEMSIZE + NTICK], y[MEMSIZE + NTICK], p[MEMSIZE + NTICK];
    accum out[NCHANS][NTICK];
    int64_t time;               /* in samples */
    int running;                /* time is advancing */
    int loopStart;              /* address of the orchestra loop, 0 if none */
    int badOpcodeReported;
    double samplingRate;
    /* write data */
    int writeEnabled, writing;
    char *fileName;
    FILE *file;
    unsigned int bytesWritten;
    void (*userFunc)(short *data, unsigned int dataCount, int dspNum);
    int index;
    /* live sound. The lock guards everything above, too, while it is on. */
    pthread_mutex_t lock;
    pthread_cond_t progress;    /* time has advanced */
    int soundOutEnabled, smallBuffers;
    FILE *copy;                 /* of what is played, for tests */
    SoundOut *soundOut;         /* not NULL while sound is live */
    pthread_t thread;
    int quit;
    Queue queue;                /* messages for later */
    Queue atomic;               /* messages of an unfinished atomic section */
    int inAtomic;
    int64_t lateMessages, gaps;
} NativeDSP;

#define LATENCY        .15      /* seconds of sound to keep ready */
#define SMALL_LATENCY  .03      /* the same, if a fast response is wanted */
#define MAX_AHEAD      10.0     /* seconds that messages may be ahead of time */
#define STALLED        5        /* seconds without progress that mean trouble */

static NativeDSP *dsps[MAXDSPS];
static int current = 0;

static void initLock(NativeDSP *d)
{
    /* Recursive, because a write data function may call the MusicKit. */
    pthread_mutexattr_t attr;
    pthread_mutexattr_init(&attr);
    pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&d->lock, &attr);
    pthread_mutexattr_destroy(&attr);
    pthread_cond_init(&d->progress, NULL);
}

static NativeDSP *cur(void)
{
    if (!dsps[current]) {
        dsps[current] = calloc(1, sizeof(NativeDSP));
        if (!dsps[current]) {
            fprintf(stderr, "MKDSP: out of memory\n");
            abort();
        }
        dsps[current]->samplingRate = 22050.0;
        dsps[current]->index = current;
        initLock(dsps[current]);
    }
    return dsps[current];
}

/* ---------------------------------------------------------- arithmetic --- */

static inline word sx(int v)                  /* 24 bits, sign extended */
{
    return (int32_t) ((uint32_t) v << 8) >> 8;
}

static inline accum mul(word a, word b)       /* fractional multiply */
{
    return ((accum) a * b) * 2;
}

static inline accum fromWord(word a)
{
    return (accum) a * (1 << 24);
}

static inline word store(accum a)             /* move A,mem: limit, truncate */
{
    a >>= 24;
    return a > 0x7fffff ? 0x7fffff : a < -0x800000 ? -0x800000 : (word) a;
}

static inline word storeRounded(accum a)      /* rnd A, then move A,mem */
{
    return store(a + 0x800000);
}

static inline accum readLong(NativeDSP *d, int addr)
{
    return fromWord(d->x[addr]) + (d->y[addr] & 0xffffff);
}

static inline void writeLong(NativeDSP *d, int addr, accum a)
{
    const accum max = ((accum) 1 << 47) - 1, min = -((accum) 1 << 47);
    if (a > max) a = max;
    if (a < min) a = min;
    d->x[addr] = (word) (a >> 24);
    d->y[addr] = sx((int) (a & 0xffffff));
}

static inline accum maskPhase(accum phase, word mask)
{
    /* "and mask,B" clears bits of the integer part only */
    return ((phase >> 24) & (mask & 0xffffff)) * ((accum) 1 << 24)
        + (phase & 0xffffff);
}

/* ------------------------------------------------------------- kernels --- */

/* Arguments are consumed in the order of the new_xarg, new_yarg and new_larg
   lines of the macro. nativewrap.py lays them out in that same order. */
typedef struct { int x, y, l; } ArgPtrs;

#define KERNEL(_name) \
    static void k_##_name(NativeDSP *d, ArgPtrs *a, unsigned spaces)
#define XARG       (d->x[a->x++ & MEMMASK])
#define YARG       (d->y[a->y++ & MEMMASK])
#define LARG       (a->l++ & MEMMASK)
#define SPACE(_n)  ((spaces & (1u << (_n))) ? d->y : d->x)
/* Evaluates _addr once, since it is usually XARG or YARG. */
#define VEC(_n, _addr)  (SPACE(_n) + ((_addr) & MEMMASK))
#define FORTICK    for (i = 0; i < NTICK; i++)

KERNEL(add2)
{
    int i;
    word *i1 = VEC(1, XARG), *i2 = VEC(2, YARG), *out = VEC(0, YARG);
    FORTICK out[i] = store(fromWord(i1[i]) + fromWord(i2[i]));
}

KERNEL(mul2)
{
    int i;
    word *i1 = VEC(1, XARG), *i2 = VEC(2, YARG), *out = VEC(0, YARG);
    FORTICK out[i] = storeRounded(mul(i1[i], i2[i]));
}

KERNEL(scale)
{
    int i;
    word *in = VEC(1, XARG), *out = VEC(0, YARG), g = YARG;
    FORTICK out[i] = storeRounded(mul(in[i], g));
}

KERNEL(scl1add2)
{
    int i;
    word *i1 = VEC(1, XARG), g1 = XARG;
    word *i2 = VEC(2, YARG), *out = VEC(0, YARG);
    FORTICK out[i] = storeRounded(mul(i1[i], g1) + fromWord(i2[i]));
}

KERNEL(scl2add2)
{
    int i;
    word *i1 = VEC(1, XARG), g1 = XARG;
    word *i2 = VEC(2, YARG), g2 = YARG, *out = VEC(0, YARG);
    FORTICK out[i] = storeRounded(mul(i1[i], g1) + mul(i2[i], g2));
}

KERNEL(mul1add2)
{
    int i;
    word *i1 = VEC(1, XARG), *i2 = VEC(2, XARG);
    word *i3 = VEC(3, YARG), *out = VEC(0, YARG);
    FORTICK out[i] = storeRounded(fromWord(i1[i]) + mul(i2[i], i3[i]));
}

KERNEL(interp)
{
    int i;
    word *i1 = VEC(1, XARG), *i3 = VEC(3, XARG);
    word *i2 = VEC(2, YARG), *out = VEC(0, YARG);
    FORTICK {
        word diff = store(fromWord(i2[i]) - fromWord(i1[i]));
        out[i] = storeRounded(fromWord(i1[i]) + mul(diff, i3[i]));
    }
}

KERNEL(constant)
{
    int i;
    word *out = VEC(0, XARG), c = YARG;
    FORTICK out[i] = c;
}

static void segment(NativeDSP *d, word *out, word target, word rate, int larg)
{
    int i;
    accum A = readLong(d, larg);
    FORTICK {
        word amp = store(A);
        A += mul(target, rate) - mul(amp, rate);
        out[i] = store(A);
    }
    writeLong(d, larg, A);
}

KERNEL(asymp)
{
    word *out = VEC(0, XARG), trg = XARG, rate = YARG;
    segment(d, out, trg, rate, LARG);
}

KERNEL(asympenv)
{
    word *out = VEC(0, XARG), *ptrg = &XARG, *pantrg = &XARG, *prate = &XARG;
    word *pdur = &YARG, *pandur = &YARG, *panrate = &YARG;
    int val = LARG, decrement = 1;
    word trg;

    if (*pdur == 0) {                         /* advance to the next segment */
        *ptrg = d->x[(*pantrg)++ & MEMMASK];
        *pdur = d->y[(*pandur)++ & MEMMASK];
        *prate = d->y[(*panrate)++ & MEMMASK];
        if (*pdur == 0)
            decrement = 0;
    }
    /* The assembly code still aims the first tick of each segment at the
       previous target, having already loaded the old one. Not reproduced. */
    trg = *ptrg;
    if (*pdur < 0) {                          /* stick where we are */
        trg = d->x[val];
        decrement = 0;
    }
    *pdur -= decrement;
    segment(d, out, trg, *prate, val);
}

KERNEL(oscg)
{
    int i;
    int tab = XARG;
    word mask = XARG, *out = VEC(0, YARG), amp = YARG;
    accum inc = readLong(d, LARG), phase;
    int phs = LARG;
    phase = maskPhase(readLong(d, phs), mask);
    FORTICK {
        word s = SPACE(1)[(tab + (int) (phase >> 24)) & MEMMASK];
        out[i] = storeRounded(mul(s, amp));
        phase = maskPhase(phase + inc, mask);
    }
    writeLong(d, phs, phase);
}

KERNEL(oscgaf)
{
    int i;
    int tab = XARG;
    word inc = XARG, *ina = VEC(1, XARG);
    word *out = VEC(0, YARG), *inf = VEC(2, YARG), mask = YARG;
    int phs = LARG;
    accum phase = maskPhase(readLong(d, phs), mask);
    FORTICK {
        word s = SPACE(3)[(tab + (int) (phase >> 24)) & MEMMASK];
        phase = maskPhase(phase + mul(inc, inf[i]), mask);
        out[i] = storeRounded(mul(s, ina[i]));
    }
    writeLong(d, phs, phase);
}

KERNEL(oscgafi)
{
    int i;
    int tab = XARG;
    word inc = XARG, *ina = VEC(1, XARG);
    word *out = VEC(0, YARG), *inf = VEC(2, YARG), mask = YARG;
    int phs = LARG;
    accum phase = maskPhase(readLong(d, phs), mask);
    FORTICK {
        int index = (int) (phase >> 24);
        word fraction = (word) ((phase & 0xffffff) >> 1);
        word s1 = SPACE(3)[(tab + index) & MEMMASK];
        word s2 = SPACE(3)[(tab + ((index + 1) & mask)) & MEMMASK];
        word diff = store(fromWord(s2) - fromWord(s1));
        word s = storeRounded(fromWord(s1) + mul(fraction, diff));
        phase = maskPhase(phase + mul(inc, inf[i]), mask);
        out[i] = storeRounded(mul(s, ina[i]));
    }
    writeLong(d, phs, phase);
}

KERNEL(tablooki)
{
    int i;
    word *out = VEC(0, YARG), *in = VEC(1, XARG);
    int tab = XARG;
    word half = XARG;
    FORTICK {
        accum A = fromWord(half) + mul(in[i], half);
        int index = (int) (A >> 24);
        word fraction = (word) ((A & 0xffffff) >> 1);
        word s1 = SPACE(2)[(tab + index) & MEMMASK];
        word s2 = SPACE(2)[(tab + index + 1) & MEMMASK];
        word diff = store(fromWord(s2) - fromWord(s1));
        out[i] = storeRounded(fromWord(s1) + mul(fraction, diff));
    }
}

KERNEL(allpass1)
{
    int i;
    word *in = VEC(1, XARG), bb0 = XARG, *out = VEC(0, YARG), *ps = &YARG;
    word s = *ps;
    FORTICK {
        word t = storeRounded(fromWord(in[i]) - mul(bb0, s));
        out[i] = storeRounded(mul(bb0, t) + fromWord(s));
        s = t;
    }
    *ps = s;
}

KERNEL(onepole)
{
    int i;
    word *out = VEC(0, XARG), *in = VEC(1, XARG), *ps = &XARG;
    word bb0 = YARG, aa1 = YARG, s = *ps;
    FORTICK out[i] = s = storeRounded(mul(bb0, in[i]) - mul(aa1, s));
    *ps = s;
}

KERNEL(onezero)
{
    int i;
    word *out = VEC(0, XARG), *in = VEC(1, XARG), *ps = &XARG;
    word bb0 = YARG, bb1 = YARG, s = *ps;
    FORTICK {
        word x = in[i];
        out[i] = storeRounded(mul(bb0, x) + mul(bb1, s));
        s = x;
    }
    *ps = s;
}

KERNEL(biquad)
{
    int i;
    /* output is always in Y */
    word *out = d->y + (XARG & MEMMASK), *in = VEC(0, XARG);
    word *ps2 = &XARG, *ps1 = &XARG, s2 = *ps2, s1 = *ps1;
    word go2 = YARG, a2o2 = YARG, a1o2 = YARG, b2o2 = YARG, b1o2 = YARG;
    FORTICK {
        accum A = mul(in[i], go2) - mul(s2, a2o2) - mul(s1, a1o2);
        word s0 = store(A * 2);
        A += mul(s2, b2o2) + mul(s1, b1o2);
        out[i] = storeRounded(A * 2);
        s2 = s1;
        s1 = s0;
    }
    *ps2 = s2;
    *ps1 = s1;
}

KERNEL(delay)
{
    int i;
    word *out = VEC(0, XARG), *in = VEC(1, XARG), *pdel = &XARG;
    int edel = YARG & MEMMASK, adel = YARG & MEMMASK, ptr = *pdel & MEMMASK;
    word *line = SPACE(2);
    FORTICK {
        word x = in[i];
        if (ptr >= edel)
            ptr = adel;
        out[i] = line[ptr];
        line[ptr] = x;
        ptr = (ptr + 1) & MEMMASK;
    }
    *pdel = ptr;
}

KERNEL(delaym)
{
    int i;
    word *out = VEC(0, XARG), *pdel = &XARG;
    int mod = YARG & MEMMASK, ptr = *pdel & MEMMASK, size = 1, base;
    word *in = VEC(1, YARG), *line = SPACE(2);
    while (size < mod + 1)                    /* modulo buffers are aligned */
        size <<= 1;
    base = ptr & ~(size - 1);
    FORTICK {
        word x = in[i];
        out[i] = line[ptr];
        line[ptr] = x;
        ptr = (ptr == base + mod) ? base : (ptr + 1) & MEMMASK;
    }
    *pdel = ptr;
}

KERNEL(delayqp)                /* Ariel QuintProcessor DRAM: no such memory */
{
    int i;
    word *out = VEC(0, XARG);
    a->x += 2;
    a->y += 2;
    FORTICK out[i] = 0;
}

KERNEL(dswitch)
{
    int i;
    word *i1 = VEC(1, XARG), scale1 = XARG;
    word *i2 = VEC(1, YARG), *out = VEC(0, YARG), *pdelay = &YARG;
    word delay = *pdelay;
    FORTICK {
        delay--;
        out[i] = delay < 0 ? i2[i] : storeRounded(mul(i1[i], scale1));
    }
    *pdelay = delay < 0 ? 0 : delay;
}

KERNEL(dswitcht)
{
    int i;
    word scale1 = XARG, scale2 = XARG, *i1 = VEC(1, XARG);
    word *pdelay = &YARG, *out = VEC(0, YARG), *i2 = VEC(1, YARG);
    word delay = *pdelay - 1;
    word *in = delay < 0 ? i2 : i1, scale = delay < 0 ? scale2 : scale1;
    *pdelay = delay < 0 ? 0 : delay;
    FORTICK out[i] = storeRounded(mul(in[i], scale));
}

KERNEL(envFollow)
{
    int i;
    word *in = VEC(1, XARG), *ps = &XARG, *out = VEC(0, YARG), rel = YARG;
    word s = *ps;
    FORTICK {
        word level = store(fromWord(in[i]) < 0 ? -fromWord(in[i])
                                               : fromWord(in[i]));
        s = storeRounded(mul(s, rel));
        if (level > s)
            s = level;
        out[i] = s;
    }
    *ps = s;
}

static inline word noise(word seed)           /* 24 bit congruential */
{
    return sx((int) (((uint32_t) (seed & 0xffffff) * 5609937u + 1u) & 0xffffff));
}

KERNEL(unoise)
{
    int i;
    word *out = VEC(0, XARG), *seed = &YARG, s = *seed;
    FORTICK out[i] = s = noise(s);
    *seed = s;
}

KERNEL(snoise)
{
    int i;
    word *out = VEC(0, XARG), *seed = &YARG;
    *seed = noise(*seed);
    FORTICK out[i] = *seed;
}

static void silence(word *out)
{
    memset(out, 0, NTICK * sizeof(word));
}

KERNEL(in1a) { (void) XARG; silence(VEC(0, YARG)); }
KERNEL(in1b) { (void) XARG; silence(VEC(0, YARG)); }
KERNEL(in1qp) { a->x += 3; (void) YARG; silence(VEC(0, YARG)); }

static void mix(NativeDSP *d, int chan, const word *in, word scale)
{
    int i;
    if (chan < 0 || chan >= NCHANS)
        return;
    FORTICK d->out[chan][i] =
        storeRounded(fromWord((word) d->out[chan][i]) + mul(in[i], scale));
}

KERNEL(out1a) { word g = XARG; mix(d, 0, VEC(0, YARG), g); }
KERNEL(out1b) { word g = XARG; mix(d, 1, VEC(0, YARG), g); }
KERNEL(out1n) { word g = XARG, c = XARG; mix(d, c, VEC(0, YARG), g); }

KERNEL(out2sum)
{
    word left = XARG, right = YARG, *in = VEC(0, YARG);
    mix(d, 0, in, left);
    mix(d, 1, in, right);
}

typedef void (*Kernel)(NativeDSP *d, ArgPtrs *a, unsigned spaces);

static const Kernel kernels[256] = {
#define NATIVE_OP(_number, _name, _length) [_number] = k_##_name,
NATIVE_OPS
#undef NATIVE_OP
};

/* ------------------------------------------------------ orchestra loop --- */

static void putBigEndian(unsigned char *p, unsigned int v)
{
    p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v;
}

static void writeHeader(NativeDSP *d)         /* NeXT/Sun .snd */
{
    unsigned char h[28];
    memset(h, 0, sizeof(h));
    memcpy(h, ".snd", 4);
    putBigEndian(h + 4, sizeof(h));
    putBigEndian(h + 8, d->bytesWritten);
    putBigEndian(h + 12, 3);                  /* SND_FORMAT_LINEAR_16 */
    putBigEndian(h + 16, (unsigned int) (d->samplingRate + 0.5));
    putBigEndian(h + 20, NCHANS);
    fwrite(h, 1, sizeof(h), d->file);
}

static int writeOutput(NativeDSP *d)
{
    short samples[NTICK * NCHANS];
    unsigned char bytes[NTICK * NCHANS * 2];
    int i, c, n = 0;
    FORTICK for (c = 0; c < NCHANS; c++) {
        int v = ((int) d->out[c][i] + 0x80) >> 8;
        if (v > 32767)
            v = 32767;
        bytes[2 * n] = (unsigned char) (v >> 8);
        bytes[2 * n + 1] = (unsigned char) v;
        samples[n++] = (short) v;
    }
    if (d->soundOut)
        soundOutWrite(d->soundOut, samples, NTICK);
    if (d->copy)
        fwrite(samples, sizeof(short), n, d->copy);
    if (d->file && d->writing) {
        if (fwrite(bytes, 1, sizeof(bytes), d->file) != sizeof(bytes)) {
            perror("MKDSP: writing output soundfile");
            fclose(d->file);
            d->file = NULL;
            return DSP_EUNIX;
        }
        d->bytesWritten += sizeof(bytes);
    }
    if (d->userFunc && d->writing)
        d->userFunc(samples, n, d->index);
    return 0;
}

static void badWord(NativeDSP *d, int pc)
{
    if (!d->badOpcodeReported)
        fprintf(stderr, "MKDSP: no native kernel for word 0x%06x at p:0x%x\n",
                d->p[pc] & 0xffffff, pc);
    d->badOpcodeReported = 1;
}

static void computeTick(NativeDSP *d)
{
    int pc = d->loopStart, steps;
    ArgPtrs args = {0, 0, 0};

    memset(d->out, 0, sizeof(d->out));
    for (steps = 0; pc && steps < 2 * MEMSIZE; steps++) {
        int w = d->p[pc &= MEMMASK] & 0xffffff;
        if (w == OP_NOOP)
            pc++;
        else if (NATIVE_IS_OPCODE(w) && kernels[NATIVE_KERNEL(w)]) {
            kernels[NATIVE_KERNEL(w)](d, &args, NATIVE_SPACES(w));
            pc += NATIVE_LENGTH(w);
        }
        else if (w == OP_LOOPBEGIN) {         /* see _OrchloopbeginUG.m */
            args.x = d->p[pc + 3];
            args.y = d->p[pc + 5];
            args.l = (d->p[pc + 6] >> 8) & 0xff;
            pc += LOOPBEGIN_LENGTH;
        }
        else if (w == OP_JUMP)                /* loop continues off chip */
            pc = d->p[(pc + 1) & MEMMASK];
        else if ((w & 0xfff000) == OP_SHORTJUMP)
            break;                            /* back to the start: done */
        else {
            badWord(d, pc);
            break;
        }
    }
    if (d->writing || d->soundOut)
        writeOutput(d);
    d->time += NTICK;
}

static int64_t stampToTime(const DSPFix48 *stamp)
{
    return ((int64_t) (stamp->high24 & 0xffffff) << 24)
        | (stamp->low24 & 0xffffff);
}

/* ------------------------------------------------------------ messages --- */

static word *memoryFor(NativeDSP *d, DSPMemorySpace space)
{
    switch (space) {
    case DSP_MS_X: return d->x;
    case DSP_MS_Y: return d->y;
    case DSP_MS_P: return d->p;
    default:       return NULL;
    }
}

static void apply(NativeDSP *d, const Message *m)
{
    word *mem = memoryFor(d, m->space);
    int i, a = m->addr;
    switch (m->kind) {
    case SEND_WORD:
        if (m->space == DSP_MS_L)
            d->x[a & MEMMASK] = sx(m->value), d->y[a & MEMMASK] = 0;
        else
            mem[a & MEMMASK] = sx(m->value);
        break;
    case SEND_LONG:
        d->x[a & MEMMASK] = sx(m->value);
        d->y[a & MEMMASK] = sx(m->low);
        break;
    case SEND_WORDS:
        for (i = 0; i < m->count; i++, a += m->skip)
            mem[a & MEMMASK] = sx(((const DSPFix24 *) m->data)[i]);
        break;
    case SEND_SHORTS:                         /* right justified */
        for (i = 0; i < m->count; i++, a += m->skip)
            mem[a & MEMMASK] = ((const short *) m->data)[i];
        break;
    case FILL:
        for (i = 0; i < m->count; i++, a += m->skip) {
            if (m->space == DSP_MS_L)
                d->x[a & MEMMASK] = d->y[a & MEMMASK] = sx(m->value);
            else
                mem[a & MEMMASK] = sx(m->value);
        }
        break;
    case COPY:
        memmove(mem + a, mem + m->value, m->count * sizeof(word));
        break;
    case START_WRITING:
        d->writing = 1;
        break;
    case PAUSE:
        d->running = 0;
        break;
    case NOTHING:
        break;
    }
}

static void append(Queue *q, Message *m)
{
    m->next = NULL;
    if (q->last)
        q->last->next = m;
    else
        q->first = m;
    q->last = m;
}

static Message *removeFirst(Queue *q)
{
    Message *m = q->first;
    if (m && !(q->first = m->next))
        q->last = NULL;
    return m;
}

static void empty(Queue *q)
{
    Message *m;
    while ((m = removeFirst(q)))
        free(m);
}

/* Takes over m, which must have been allocated. Stamps of zero mean "now". */
static void enqueue(NativeDSP *d, Message *m)
{
    if (m->stamp && m->stamp < d->time)
        d->lateMessages++;
    /* Messages stay in order, even if their stamps are not. */
    if (m->stamp && (m->stamp > d->time || d->queue.first))
        append(&d->queue, m);
    else {
        apply(d, m);
        free(m);
    }
}

/* Waits, with the lock held, until time has progressed to t.
   Returns 0 if time is not advancing. heard means the time of what the device
   is playing, rather than of what is being computed. */
static int waitForTime(NativeDSP *d, int64_t t, int heard)
{
    int64_t before = -1;
    while (d->soundOut && d->running) {
        struct timespec until;
        int64_t now = d->time - (heard ? soundOutPending(d->soundOut) : 0);
        if (now >= t)
            return 1;
        clock_gettime(CLOCK_REALTIME, &until);
        until.tv_sec += STALLED;
        before = now;
        while (d->soundOut && d->running && now < t && now == before) {
            if (pthread_cond_timedwait(&d->progress, &d->lock, &until)) {
                fprintf(stderr, "MKDSP: sound output has stopped\n");
                return 0;
            }
            if (d->soundOut)
                now = d->time - (heard ? soundOutPending(d->soundOut) : 0);
        }
    }
    return 0;
}

/* Carries out a message at the right time. A missing stamp (untimed) means at
   once, even before earlier messages that are still waiting. */
static void submit(const DSPFix48 *stamp, Message m)
{
    NativeDSP *d = cur();
    pthread_mutex_lock(&d->lock);
    m.stamp = stamp ? stampToTime(stamp) : 0;
    if (!d->soundOut) {
        /* Compute everything that comes before the message. */
        while (stamp && d->running && d->time < m.stamp)
            computeTick(d);
        apply(d, &m);
    }
    else if (!stamp)
        apply(d, &m);
    else {
        size_t size = m.kind == SEND_WORDS ? m.count * sizeof(DSPFix24)
            : m.kind == SEND_SHORTS ? m.count * sizeof(short) : 0;
        Message *copy = malloc(sizeof(Message) + size);
        if (!copy) {
            fprintf(stderr, "MKDSP: out of memory\n");
            abort();
        }
        *copy = m;
        if (size) {
            memcpy(copy + 1, m.data, size);
            copy->data = copy + 1;
        }
        if (d->inAtomic)
            append(&d->atomic, copy);
        else {
            waitForTime(d, m.stamp - (int64_t) (MAX_AHEAD * d->samplingRate), 0);
            enqueue(d, copy);
        }
    }
    pthread_mutex_unlock(&d->lock);
}

/* The DSP must not compute with only some of the messages of an atomic section
   applied. When writing a file it can't, since nothing is computed until the
   next message. */
int DSPMKEnableAtomicTimed(DSPFix48 *aTimeStampP)
{
    (void) aTimeStampP;
    cur()->inAtomic = 1;
    return 0;
}

int DSPMKDisableAtomicTimed(DSPFix48 *aTimeStampP)
{
    NativeDSP *d = cur();
    Message *m;
    (void) aTimeStampP;
    pthread_mutex_lock(&d->lock);
    d->inAtomic = 0;
    if (d->atomic.last)
        waitForTime(d, d->atomic.last->stamp
                    - (int64_t) (MAX_AHEAD * d->samplingRate), 0);
    while ((m = removeFirst(&d->atomic)))
        enqueue(d, m);
    pthread_mutex_unlock(&d->lock);
    return 0;
}

/* ---------------------------------------------------------- conversion --- */

DSPFix24 DSPIntToFix24(int ival)
{
    return ival & 0xffffff;
}

double DSPFix24ToDouble(int ival)
{
    return sx(ival) / 8388608.0;
}

DSPFix24 DSPDoubleToFix24(double dval)
/* Rounds, and limits to the range -1.0 to 1.0 - 2^-23. */
{
    dval *= 8388608.0;
    if (dval > 8388607.0)
        return 0x7fffff;
    if (dval < -8388608.0)
        return 0x800000;
    return (int) lrint(dval) & 0xffffff;
}

DSPFix48 *DSPDoubleToFix48UseArg(double dval, DSPFix48 *aFix48P)
{
    const double one = 140737488355328.0;     /* 2^47 */
    int64_t v;
    dval *= one;
    v = dval > one - 1 ? ((int64_t) 1 << 47) - 1
        : dval < -one ? -((int64_t) 1 << 47) : (int64_t) llrint(dval);
    aFix48P->high24 = (int) ((v >> 24) & 0xffffff);
    aFix48P->low24 = (int) (v & 0xffffff);
    return aFix48P;
}

/* ----------------------------------------------------------- transfers --- */

int DSPMKSendValueTimed(DSPFix48 *aTimeStampP, int value, DSPMemorySpace space,
                        int addr)
{
    Message m = { SEND_WORD, space, addr };
    if (space != DSP_MS_L && !memoryFor(cur(), space))
        return DSP_EILLADDR;
    m.value = value;
    submit(aTimeStampP, m);
    return 0;
}

int DSPMKSendValue(int value, DSPMemorySpace space, int addr)
{
    return DSPMKSendValueTimed(NULL, value, space, addr);
}

int DSPWriteValue(int value, DSPMemorySpace space, int addr)
{
    return DSPMKSendValueTimed(NULL, value, space, addr);
}

int DSPReadValue(DSPMemorySpace space, DSPAddress address, DSPFix24 *value)
{
    NativeDSP *d = cur();
    word *m = memoryFor(d, space);
    if (!m)
        return DSP_EILLADDR;
    pthread_mutex_lock(&d->lock);
    *value = m[address & MEMMASK] & 0xffffff;
    pthread_mutex_unlock(&d->lock);
    return 0;
}

int DSPMKSendLongTimed(DSPFix48 *aTimeStampP, DSPFix48 *aFix48Val, int addr)
{
    Message m = { SEND_LONG, DSP_MS_L, addr };
    m.value = aFix48Val->high24;
    m.low = aFix48Val->low24;
    submit(aTimeStampP, m);
    return 0;
}

static int sendArray(DSPFix48 *stamp, MessageKind kind, const void *data,
                     DSPMemorySpace space, DSPAddress address, int skip, int count)
{
    Message m = { kind, space, address, skip, count };
    if (!memoryFor(cur(), space))
        return DSP_EILLADDR;
    if (count < 0)
        m.count = 0;
    m.data = data;
    submit(stamp, m);
    return 0;
}

int DSPMKSendArraySkipTimed(DSPFix48 *aTimeStampP, DSPFix24 *data,
                            DSPMemorySpace space, DSPAddress address,
                            int skipFactor, int count)
{
    return sendArray(aTimeStampP, SEND_WORDS, data, space, address, skipFactor,
                     count);
}

int DSPWriteIntArray(int *intArray, DSPMemorySpace memorySpace,
                     DSPAddress startAddress, int skipFactor, int wordCount)
{
    return DSPMKSendArraySkipTimed(NULL, intArray, memorySpace, startAddress,
                                   skipFactor, wordCount);
}

int DSPMKSendShortArraySkipTimed(DSPFix48 *aTimeStampP, short int *data,
                                 DSPMemorySpace space, DSPAddress address,
                                 int skipFactor, int count)
{
    return sendArray(aTimeStampP, SEND_SHORTS, data, space, address, skipFactor,
                     count);
}

int DSPMKMemoryFillSkipTimed(DSPFix48 *aTimeStampP, DSPFix24 fillConstant,
                             DSPMemorySpace space, DSPAddress address,
                             int skip, int count)
{
    Message m = { FILL, space, address, skip, count };
    if (space != DSP_MS_L && !memoryFor(cur(), space))
        return DSP_EILLADDR;
    m.value = fillConstant;
    submit(aTimeStampP, m);
    return 0;
}

int DSPMKBLTTimed(DSPFix48 *timeStamp, DSPMemorySpace memorySpace,
                  DSPAddress sourceAddr, DSPAddress destinationAddr,
                  DSPFix24 wordCount)
{
    Message m = { COPY, memorySpace, destinationAddr, 1, wordCount };
    if (!memoryFor(cur(), memorySpace)
        || sourceAddr < 0 || destinationAddr < 0 || wordCount < 0
        || sourceAddr + wordCount > MEMSIZE
        || destinationAddr + wordCount > MEMSIZE)
        return DSP_EILLADDR;
    m.value = sourceAddr;
    submit(timeStamp, m);
    return 0;
}

int _DSPMKSendUnitGeneratorWithLooperTimed(DSPFix48 *aTimeStampP,
                                           DSPMemorySpace space,
                                           DSPAddress address, DSPFix24 *data,
                                           int count, int looperWord)
/* The looper word is what keeps the loop from running past its end, so the
   two must arrive together. */
{
    DSPFix24 *both;
    int ec;
    if (count < 0 || !(both = malloc((count + 1) * sizeof(DSPFix24))))
        return DSP_EMISC;
    memcpy(both, data, count * sizeof(DSPFix24));
    both[count] = looperWord;
    ec = DSPMKSendArraySkipTimed(aTimeStampP, both, space, address, 1, count + 1);
    free(both);
    return ec;
}

/* Native programs contain no addresses, so there is nothing to relocate. */
int _DSPReloc(DSPDataRecord *data, DSPFixup *fixups, int fixupCount,
              int *loadAddresses)
{
    (void) data; (void) fixups; (void) loadAddresses;
    return fixupCount ? DSP_EMISC : 0;
}

/* -------------------------------------------------------- configuration --- */

int DSPGetDSPCount(void)
/* One native "DSP", unless the environment asks for more. */
{
    const char *s = getenv("MUSICKIT_DSP_COUNT");
    int n = s ? atoi(s) : 1;
    return n < 1 ? 1 : n > MAXDSPS ? MAXDSPS : n;
}

int DSPSetCurrentDSP(int newidsp)
{
    if (newidsp < 0 || newidsp >= MAXDSPS)
        return DSP_EMISC;
    current = newidsp;
    return 0;
}

static char nativeName[] = "Native";
static char *names[MAXDSPS];
static int numbers[MAXDSPS];

static char **driverNames(void)
{
    int i;
    for (i = 0; i < MAXDSPS; i++)
        names[i] = nativeName;
    return names;
}

static int *driverNumbers(void)
{
    int i;
    for (i = 0; i < MAXDSPS; i++)
        numbers[i] = i;
    return numbers;
}

int DSPGetDriverCount(void)            { return DSPGetDSPCount(); }
char **DSPGetDriverNames(void)         { return driverNames(); }
char **DSPGetInUseDriverNames(void)    { return driverNames(); }
int *DSPGetDriverUnits(void)           { return driverNumbers(); }
int *DSPGetInUseDriverUnits(void)      { return driverNumbers(); }
static int zeros[MAXDSPS];
int *DSPGetDriverSubUnits(void)        { return zeros; }
int *DSPGetInUseDriverSubUnits(void)   { return zeros; }

char *DSPGetDriverParameter(const char *parameterName)
{
    static char monitor[] = "native.dsp";
    if (!strcmp(parameterName, DSPDRIVER_PAR_MONITOR)
        || !strcmp(parameterName, DSPDRIVER_PAR_MONITOR_4_2))
        return monitor;
    return NULL;
}

DSPAddress DSPGetLowestExternalUserAddress(void)   { return EXT_LOW; }
DSPAddress DSPGetLowestExternalUserPAddress(void)  { return EXT_LOW; }
DSPAddress DSPGetLowestExternalUserXAddress(void)  { return EXT_LOW; }
DSPAddress DSPGetLowestExternalUserYAddress(void)  { return EXT_LOW; }
DSPAddress DSPGetHighestExternalUserAddress(void)  { return EXT_HIGH; }
DSPAddress DSPGetHighestExternalUserPAddress(void) { return EXT_HIGH; }
DSPAddress DSPGetHighestExternalUserXAddress(void) { return EXT_HIGH; }
DSPAddress DSPGetHighestExternalUserYAddress(void) { return EXT_HIGH; }

int DSPGetSystemSymbolValueInLC(char *name, DSPLocationCounter lc)
/* The memory map names that the MusicKit uses. The values of the monitor's
   variables and routines are not used here; they only need an address. */
{
    static const struct { const char *name; int value; } symbols[] = {
        {"I_NTICK", NTICK},
        {"PLI_USR", 0x9b}, {"PHI_USR", 0x1ff},
        {"XLI_USR", 5}, {"XHI_USR", 0xf5},
        {"YLI_USR", 5}, {"YHI_USR", 0xf5},
        {"PLE_USR", EXT_LOW}, {"PHE_USR", EXT_HIGH},
        {"XLE_USR", EXT_LOW}, {"XHE_USR", EXT_HIGH},
        {"YLE_USR", EXT_LOW}, {"YHE_USR", EXT_HIGH},
        {"X_O_TICK_SAMPS", SYS_X}, {"X_OUT_INITIAL_SKIP", SYS_X + 1},
        {"X_O_CHAN_OFFSET", SYS_X + 2}, {"X_O_SFRAME_W", SYS_X + 3},
        {"X_O_SFRAME_R", SYS_X + 4}, {"X_O_PADDING", SYS_X + 5},
        {"X_DMA_WFP", SYS_X + 6}, {"X_SSI_REP", SYS_X + 7},
        {"X_IN_INITIAL_SKIP", SYS_X + 8}, {"X_I_CHAN_OFFSET", SYS_X + 9},
        {"X_I_SFRAME_R", SYS_X + 10}, {"X_I_SFRAME_W", SYS_X + 11},
        {"X_SSI_SBUFS_GOAL", SYS_X + 12},
        {"HM_SYSTEM_TICK_UPDATES", 1}, {"HM_HALF_SRATE", 2},
        {"HM_IDLE", 3}, {"HM_HOST_WD_OFF", 4},
    };
    size_t i;
    (void) lc;
    for (i = 0; i < sizeof(symbols) / sizeof(symbols[0]); i++)
        if (!strcmp(name, symbols[i].name))
            return symbols[i].value;
    fprintf(stderr, "MKDSP: unknown DSP system symbol %s\n", name);
    return 0;
}

/* ------------------------------------------------------------- control --- */

static void loadROMs(NativeDSP *d)
{
    int i;
    for (i = 0; i < DSP_SINE_LENGTH; i++) {
        double v = sin(2.0 * M_PI * i / DSP_SINE_LENGTH) * 8388608.0;
        d->y[DSP_SINE_TABLE + i] = v > 8388607.0 ? 0x7fffff : (word) lrint(v);
    }
    for (i = 0; i < DSP_MULAW_LENGTH; i++) {  /* positive mu-law codes */
        int code = 127 - i;                   /* ROM starts at full scale */
        int v = ((((code & 0xf) << 3) + 0x84) << (code >> 4)) - 0x84;
        d->x[DSP_MULAW_TABLE + i] = v << 8;
    }
}

/* ---------------------------------------------------------- live sound --- */

static void *play(void *ref)
{
    NativeDSP *d = ref;
    int n = 0;
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
    pthread_mutex_lock(&d->lock);
    while (!d->quit) {
        while (d->queue.first && d->queue.first->stamp <= d->time) {
            Message *m = removeFirst(&d->queue);
            apply(d, m);
            free(m);
        }
        soundOutSetFlowing(d->soundOut, d->running);
        if (d->running && soundOutRoom(d->soundOut) >= NTICK) {
            computeTick(d);
            if (++n % 16)
                continue;
            pthread_cond_broadcast(&d->progress);
            pthread_mutex_unlock(&d->lock);   /* let others in */
        }
        else {
            pthread_cond_broadcast(&d->progress);
            pthread_mutex_unlock(&d->lock);
            soundOutWait(d->soundOut);
        }
        pthread_mutex_lock(&d->lock);
    }
    pthread_mutex_unlock(&d->lock);
    return NULL;
}

int DSPMKEnableSoundOut(void)
{
    cur()->soundOutEnabled = 1;
    return 0;
}

int DSPMKEnableSmallBuffers(void)
{
    cur()->smallBuffers = 1;
    return 0;
}

int DSPMKStartSoundOut(void)
{
    NativeDSP *d = cur();
    if (!d->soundOutEnabled)
        return DSP_EMISC;
    if (d->soundOut)
        return 0;
    d->soundOut = soundOutOpen(d->samplingRate,
                               d->smallBuffers ? SMALL_LATENCY : LATENCY);
    if (!d->soundOut)
        return DSP_EMISC;
    d->quit = 0;
    if (getenv("MUSICKIT_SOUND_OUT_COPY"))
        d->copy = fopen(getenv("MUSICKIT_SOUND_OUT_COPY"), "wb");
    d->lateMessages = d->gaps = 0;
    if (pthread_create(&d->thread, NULL, play, d) != 0) {
        soundOutClose(d->soundOut);
        d->soundOut = NULL;
        return DSP_EUNIX;
    }
    return 0;
}

static void stopSoundOut(NativeDSP *d)
{
    if (!d->soundOut)
        return;
    pthread_mutex_lock(&d->lock);
    d->quit = 1;
    soundOutWake(d->soundOut);
    pthread_mutex_unlock(&d->lock);
    pthread_join(d->thread, NULL);
    d->gaps = soundOutGaps(d->soundOut);
    soundOutClose(d->soundOut);
    d->soundOut = NULL;
    if (d->copy)
        fclose(d->copy);
    d->copy = NULL;
    empty(&d->queue);
    empty(&d->atomic);
    d->inAtomic = 0;
}

void DSPMKGetSoundOutFaults(int *gaps, int *lateMessages)
/* How often the sound that is playing, or that was last played, was interrupted
   because it could not be computed in time, and how many messages came after
   their time. */
{
    NativeDSP *d = cur();
    pthread_mutex_lock(&d->lock);
    *gaps = (int) (d->soundOut ? soundOutGaps(d->soundOut) : d->gaps);
    *lateMessages = (int) d->lateMessages;
    pthread_mutex_unlock(&d->lock);
}

static void closeFile(NativeDSP *d)
{
    if (!d->file)
        return;
    if (fseek(d->file, 0, SEEK_SET) == 0)
        writeHeader(d);                       /* now that the size is known */
    fclose(d->file);
    d->file = NULL;
}

int DSPBoot(DSPLoadSpec *system)
{
    NativeDSP *d = cur();
    (void) system;
    stopSoundOut(d);
    closeFile(d);
    memset(d->x, 0, sizeof(d->x));
    memset(d->y, 0, sizeof(d->y));
    memset(d->p, 0, sizeof(d->p));
    d->time = 0;
    d->running = d->writing = d->loopStart = d->badOpcodeReported = 0;
    d->bytesWritten = 0;
    loadROMs(d);
    return 0;
}

int DSPReboot(DSPLoadSpec *system) { return DSPBoot(system); }

int DSPClose(void)
{
    NativeDSP *d = cur();
    stopSoundOut(d);
    closeFile(d);
    d->running = d->writing = d->writeEnabled = 0;
    d->soundOutEnabled = d->smallBuffers = 0;
    d->userFunc = NULL;
    free(d->fileName);
    d->fileName = NULL;
    return 0;
}

/* There is no monitor program to load, but MKOrchestra wants something to hold
   on to as proof that it has one. */
int DSPReadFile(DSPLoadSpec **dsppp, const char *fn)
{
    (void) fn;
    *dsppp = calloc(1, sizeof(DSPLoadSpec));
    return *dsppp ? 0 : DSP_EMISC;
}

int DSPCopyLoadSpec(DSPLoadSpec **dspPTo, DSPLoadSpec *dspFrom)
{
    (void) dspFrom;
    return DSPReadFile(dspPTo, NULL);
}

int DSPLoadSpecFree(DSPLoadSpec *dsp)
{
    free(dsp);
    return 0;
}

int DSPCheckVersion(int *sysver, int *sysrev)
{
    *sysver = 'A';
    *sysrev = 0;
    return 0;
}

int DSPMKSetSamplingRate(double srate)
{
    cur()->samplingRate = srate;
    return 0;
}

int DSPStartAtAddress(DSPAddress startAddress)
{
    NativeDSP *d = cur();
    pthread_mutex_lock(&d->lock);
    d->loopStart = startAddress;
    pthread_mutex_unlock(&d->lock);
    return 0;
}

static int setRunning(int yesOrNo)
{
    NativeDSP *d = cur();
    pthread_mutex_lock(&d->lock);
    d->running = yesOrNo;
    if (d->soundOut) {
        soundOutSetFlowing(d->soundOut, yesOrNo);
        soundOutWake(d->soundOut);
    }
    pthread_mutex_unlock(&d->lock);
    return 0;
}

int DSPMKResumeOrchestra(void) { return setRunning(1); }
int DSPMKPauseOrchestra(void)  { return setRunning(0); }
int DSPMKThawOrchestra(void)   { return DSPMKResumeOrchestra(); }
int DSPMKFreezeOrchestra(void) { return DSPMKPauseOrchestra(); }

int DSPMKPauseOrchestraTimed(DSPFix48 *aTimeStampP)
{
    Message m = { PAUSE };
    submit(aTimeStampP, m);
    return 0;
}

/* The time of the sound now being heard, if it is live. */
int DSPMKReadTime(DSPFix48 *dspTime)
{
    NativeDSP *d = cur();
    int64_t t;
    pthread_mutex_lock(&d->lock);
    t = d->time - (d->soundOut ? soundOutPending(d->soundOut) : 0);
    pthread_mutex_unlock(&d->lock);
    dspTime->high24 = (int) ((t >> 24) & 0xffffff);
    dspTime->low24 = (int) (t & 0xffffff);
    return 0;
}

double DSPFix48ToDouble(register DSPFix48 *aFix48P)
{
    return aFix48P ? (double) stampToTime(aFix48P) : -1.0;
}

int DSPMKAwaitEndOfTime(DSPFix48 *aTimeStampP)
{
    NativeDSP *d = cur();
    Message m = { NOTHING };
    submit(aTimeStampP, m);
    if (d->soundOut && aTimeStampP) {
        pthread_mutex_lock(&d->lock);
        waitForTime(d, stampToTime(aTimeStampP), 1);
        pthread_mutex_unlock(&d->lock);
    }
    return 0;
}

int _DSPHostMessageTimed(DSPFix48 *aTimeStampP, int msg)
{
    Message m = { NOTHING };
    (void) msg;
    submit(aTimeStampP, m);
    return 0;
}

/* --------------------------------------------------------- write data --- */

int DSPMKSetWriteDataFile(const char *fn)
{
    NativeDSP *d = cur();
    free(d->fileName);
    d->fileName = fn ? strdup(fn) : NULL;
    return 0;
}

int DSPMKSetUserWriteDataFunc(DSPMKWriteDataUserFunc userFunc)
{
    cur()->userFunc = userFunc;
    return 0;
}

int DSPMKEnableWriteData(void)
{
    cur()->writeEnabled = 1;
    return 0;
}

int DSPMKStartWriteDataTimed(DSPTimeStamp *aTimeStampP)
{
    NativeDSP *d = cur();
    Message m = { START_WRITING };
    if (!d->writeEnabled)
        return DSP_EMISC;
    if (d->fileName && !d->file) {
        d->file = fopen(d->fileName, "wb");
        if (!d->file) {
            perror(d->fileName);
            return DSP_EUNIX;
        }
        writeHeader(d);
    }
    submit(aTimeStampP, m);
    return 0;
}
