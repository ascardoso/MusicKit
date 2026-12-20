/*
  dsp_soundout.c
  Defined In: The MusicKit

  Description:
    Live sound output through Core Audio's default output unit, which follows
    the user's choice of device and converts the sampling rate.

    The device's callback must never wait, so it shares only atomic counters
    with the thread that writes.

    The environment variable MUSICKIT_SOUND_OUT changes where sound goes:
        muted   use the sound device as usual, but play silence on it
        none    use no device, only a clock that runs at the same speed
*/
#include <stdio.h>
#include <stdlib.h>
#include <stdatomic.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <time.h>
#include <dispatch/dispatch.h>
#include <AudioToolbox/AudioToolbox.h>
#include "dsp_soundout.h"

#define NCHANS    2
#define CAPACITY  (1 << 15)                   /* frames; a power of 2 */

struct SoundOut {
    short ring[CAPACITY * NCHANS];
    _Atomic int64_t written, taken;           /* frames, since the start */
    atomic_int goal;                          /* frames to keep buffered */
    atomic_int flowing, primed, quit;
    _Atomic int64_t gaps;
    dispatch_semaphore_t wake;
    double samplingRate;
    int muted;
    AudioUnit unit;                           /* NULL if there is no device */
    pthread_t clock;
};

/* Called by the device, or by the clock that stands in for it. */
static void take(SoundOut *so, short *dest, int frames)
{
    int64_t from = atomic_load_explicit(&so->taken, memory_order_relaxed);
    int64_t have = atomic_load_explicit(&so->written, memory_order_acquire) - from;
    int n = 0, i;

    /* Some devices ask for a lot at a time. */
    if (frames * 2 > atomic_load(&so->goal))
        atomic_store(&so->goal, frames * 2 < CAPACITY ? frames * 2 : CAPACITY);
    if (!atomic_load(&so->flowing) || have >= atomic_load(&so->goal) / 2)
        atomic_store(&so->primed, 1);
    if (atomic_load(&so->primed)) {
        n = have < frames ? (int) have : frames;
        if (n < frames && atomic_load(&so->flowing)) {
            atomic_fetch_add(&so->gaps, 1);
            atomic_store(&so->primed, 0);     /* let it fill up again */
        }
    }
    for (i = 0; i < n; i++) {
        const short *s = so->ring + ((from + i) & (CAPACITY - 1)) * NCHANS;
        dest[2 * i] = s[0];
        dest[2 * i + 1] = s[1];
    }
    memset(dest + n * NCHANS, 0, (frames - n) * NCHANS * sizeof(short));
    atomic_store_explicit(&so->taken, from + n, memory_order_release);
    dispatch_semaphore_signal(so->wake);
}

static OSStatus callback(void *ref, AudioUnitRenderActionFlags *flags,
                         const AudioTimeStamp *when, UInt32 bus, UInt32 frames,
                         AudioBufferList *data)
{
    SoundOut *so = ref;
    (void) when; (void) bus;
    take(so, data->mBuffers[0].mData, (int) frames);
    if (so->muted) {
        memset(data->mBuffers[0].mData, 0, data->mBuffers[0].mDataByteSize);
        *flags |= kAudioUnitRenderAction_OutputIsSilence;
    }
    return noErr;
}

static int startDevice(SoundOut *so)
{
    AudioComponentDescription want = {
        kAudioUnitType_Output, kAudioUnitSubType_DefaultOutput,
        kAudioUnitManufacturer_Apple, 0, 0
    };
    AudioComponent component = AudioComponentFindNext(NULL, &want);
    AURenderCallbackStruct source = { callback, so };
    AudioStreamBasicDescription format = {0};
    OSStatus err;

    if (!component || AudioComponentInstanceNew(component, &so->unit) != noErr) {
        so->unit = NULL;
        return 0;
    }
    format.mSampleRate = so->samplingRate;
    format.mFormatID = kAudioFormatLinearPCM;
    format.mFormatFlags = kAudioFormatFlagIsSignedInteger
        | kAudioFormatFlagIsPacked | kAudioFormatFlagsNativeEndian;
    format.mChannelsPerFrame = NCHANS;
    format.mBitsPerChannel = 16;
    format.mBytesPerFrame = format.mBytesPerPacket = NCHANS * sizeof(short);
    format.mFramesPerPacket = 1;
    err = AudioUnitSetProperty(so->unit, kAudioUnitProperty_StreamFormat,
                               kAudioUnitScope_Input, 0, &format, sizeof(format));
    if (err == noErr)
        err = AudioUnitSetProperty(so->unit, kAudioUnitProperty_SetRenderCallback,
                                   kAudioUnitScope_Input, 0, &source, sizeof(source));
    if (err == noErr)
        err = AudioUnitInitialize(so->unit);
    if (err == noErr)
        err = AudioOutputUnitStart(so->unit);
    if (err != noErr) {
        fprintf(stderr, "MKDSP: can't start sound output (error %d)\n", (int) err);
        AudioComponentInstanceDispose(so->unit);
        so->unit = NULL;
        return 0;
    }
    return 1;
}

static void *runClock(void *ref)
{
    SoundOut *so = ref;
    short nowhere[256 * NCHANS];
    uint64_t start = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    int64_t done = 0;

    while (!atomic_load(&so->quit)) {
        double elapsed = (clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - start) * 1e-9;
        for (; done + 256 <= elapsed * so->samplingRate; done += 256)
            take(so, nowhere, 256);
        usleep(3000);
    }
    return NULL;
}

SoundOut *soundOutOpen(double samplingRate, double latency)
{
    const char *where = getenv("MUSICKIT_SOUND_OUT");
    SoundOut *so = calloc(1, sizeof(SoundOut));
    int none = where && !strcmp(where, "none");
    double goal = samplingRate * latency;

    if (!so)
        return NULL;
    so->samplingRate = samplingRate;
    so->muted = where && !strcmp(where, "muted");
    so->goal = goal > CAPACITY ? CAPACITY : goal < 64 ? 64 : (int) goal;
    so->wake = dispatch_semaphore_create(0);
    if (!none && !startDevice(so)) {
        fprintf(stderr, "MKDSP: no sound device; playing in silence\n");
        none = 1;
    }
    if (none && pthread_create(&so->clock, NULL, runClock, so) != 0) {
        dispatch_release(so->wake);
        free(so);
        return NULL;
    }
    return so;
}

void soundOutClose(SoundOut *so)
{
    if (!so)
        return;
    if (so->unit) {
        AudioOutputUnitStop(so->unit);        /* waits for the callback */
        AudioUnitUninitialize(so->unit);
        AudioComponentInstanceDispose(so->unit);
    }
    else {
        atomic_store(&so->quit, 1);
        pthread_join(so->clock, NULL);
    }
    dispatch_release(so->wake);
    free(so);
}

int soundOutPending(SoundOut *so)
{
    return (int) (atomic_load(&so->written) - atomic_load(&so->taken));
}

int soundOutRoom(SoundOut *so)
{
    return atomic_load(&so->goal) - soundOutPending(so);
}

void soundOutWrite(SoundOut *so, const short *samples, int frames)
{
    int64_t to = atomic_load_explicit(&so->written, memory_order_relaxed);
    int i;
    for (i = 0; i < frames; i++) {
        short *d = so->ring + ((to + i) & (CAPACITY - 1)) * NCHANS;
        d[0] = samples[2 * i];
        d[1] = samples[2 * i + 1];
    }
    atomic_store_explicit(&so->written, to + frames, memory_order_release);
}

void soundOutSetFlowing(SoundOut *so, int yesOrNo)
{
    if (yesOrNo && !atomic_load(&so->flowing))
        atomic_store(&so->primed, 0);
    atomic_store(&so->flowing, yesOrNo);
}

void soundOutWait(SoundOut *so)
{
    dispatch_semaphore_wait(so->wake,
                            dispatch_time(DISPATCH_TIME_NOW, 20 * NSEC_PER_MSEC));
}

void soundOutWake(SoundOut *so)
{
    dispatch_semaphore_signal(so->wake);
}

int64_t soundOutGaps(SoundOut *so)
{
    return atomic_load(&so->gaps);
}
