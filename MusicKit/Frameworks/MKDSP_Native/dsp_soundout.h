/*
  dsp_soundout.h
  Defined In: The MusicKit

  Description:
    Live sound output for the native synthesis engine (see dsp_native.c): a
    buffer of 16 bit stereo samples that one thread fills and the sound device
    empties. Private to MKDSP.
*/
#ifndef __MK_dsp_soundout_H___
#define __MK_dsp_soundout_H___

#include <stdint.h>

typedef struct SoundOut SoundOut;

/* Starts the device, which plays silence until there is something to play.
   latency is the time in seconds to keep buffered. Falls back on a silent
   clock if there is no usable device. Returns NULL only if out of memory. */
SoundOut *soundOutOpen(double samplingRate, double latency);

/* Stops at once, dropping what is still buffered. */
void soundOutClose(SoundOut *so);

/* For the one thread that writes. Never write more than there is room for. */
int soundOutRoom(SoundOut *so);               /* in sample frames */
void soundOutWrite(SoundOut *so, const short *samples, int frames);

/* Say whether more sound is on its way. If not, running dry is no fault. */
void soundOutSetFlowing(SoundOut *so, int yesOrNo);

int soundOutPending(SoundOut *so);            /* frames written, not yet taken */
void soundOutWait(SoundOut *so);              /* until some are taken, or 20 ms */
void soundOutWake(SoundOut *so);              /* ends a soundOutWait() */
int64_t soundOutGaps(SoundOut *so);           /* times it ran dry */

#endif
