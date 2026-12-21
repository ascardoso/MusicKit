# Native synthesis

The MusicKit's instruments ran on a Motorola 56001 signal processor. When the
hardware went away, the code that talks to it (MKDSP) became stubs, and the
MusicKit lost its synthesizer. This engine puts one back. It runs on the host,
needs no signal processor, and leaves MKOrchestra, the SynthPatches and the
scorefile language as they were.

    make -f native.mk
    build/native/playscore Music/Scorefiles/Examp1.score
    build/native/playscore -w examp1 Music/Scorefiles/Examp1.score
    make -f native.mk check

The second command plays the score; the third writes it to `examp1.snd`. Only clang, make and python3 are needed.

## How it works

It is not a 56001 emulator. MKOrchestra still allocates the processor's memory,
loads unit generators into it, connects them, moves them to make room, and
sends time-stamped changes. The only thing that differs is what a loaded
program *is*.

* `Utilities/nativewrap/nativewrap.py` reads the DSPWRAP argument information
  in `Motorola56K/dsp/ugsrc/*.asm`, as dspwrap did, and generates the leaf
  classes (`OscgafUGxxyy` and so on) at build time. Each one's program is a
  single word that names a C function and its memory spaces, padded to a nominal
  length.
* `Frameworks/MKDSP_Native/dsp_native.c` holds X, Y, L and P memory. For every
  tick of 16 samples it walks the programs in P memory and calls their
  functions ("kernels"), which take their arguments from the same memory, in the
  same order, as the 56001 code did.
* The kernels use 24-bit words and a 48-bit fraction with the 56001's rounding
  and saturation (`dsp_native_ops.h`), so the sound keeps its character.
* Time-stamped messages arrive in order. When writing a file, the engine computes
  all ticks before a message's time stamp, then applies it.
* When playing live, messages wait in a queue, like the DSP's timed message
  queue. A thread computes ticks just ahead of the sound device and applies each
  message at the tick it would have in a file, so the samples are the same. A
  message that comes too late is applied at once.

To add a unit generator, put its `.asm` source with DSPWRAP information in
`ugsrc`, and a `KERNEL(name)` in `dsp_native.c`.

## Live sound

`Frameworks/MKDSP_Native/dsp_soundout.c` plays through the default output device
of Core Audio. The MusicKit controls it as it did the NeXT's:

* Sound goes to the device unless an output soundfile is set; `setHostSoundOut:`
  chooses. It can't do both at once.
* `setFastResponse: YES` keeps about 30 ms of sound ready instead of 150 ms.
* `MKSetDeltaT()` sets how far ahead of the sound messages are sent. If it is more
  than what is kept ready, notes sound exactly on time. If it is less, they sound
  as soon as possible, with some jitter.
* An unclocked performance is held back so that it never runs more than 10 seconds
  ahead of the sound.

`DSPMKGetSoundOutFaults()` tells how often the sound was interrupted and how many
messages came late. Two environment variables are for tests:
`MUSICKIT_SOUND_OUT` is `muted` to play silence on the device, or `none` to use
only a clock; `MUSICKIT_SOUND_OUT_COPY` names a file for the raw samples.

## MusicKit Patcher

[MusicKit Patcher](https://github.com/ascardoso/MusicKit-Patcher) is a visual
editor, in a web page, for wiring unit generators into patches. It does not use
this engine: its unit generators were written anew in Faust, so they sound similar
but not identical, and the MusicKit can't load its patches.

## What is the same, and what is not

The limits are the original ones: memory, and 64 L arguments, bound the number
of voices, so notes are preempted or left out as they were. `RockingCarol` and
`MarchKings` report a few notes that Pluck can't play.

* Sound input reads as silence. The Ariel QuintProcessor is not supported.
* The nominal program lengths and times are not the 56001's, so a piece that
  overloaded the original may play more voices here.
* The first tick of an `asympenv` envelope segment can differ from the 56001's.
* There are no recordings from the original hardware to compare with. `check`
  measures pitch, level, release and FM spectrum against theory, not against a
  NeXT.

## Examples

    make -f native.mk examples
    build/native/playpart
    build/native/mixscorefiles -o mix.score -i Music/Scorefiles/Examp1.score -i Music/Scorefiles/Examp2.score -s 5
    build/native/playscore mix.score

`playpart` plays 800 notes in random timbres for four minutes; ctrl-C stops it.
The mix needs more voices than fit, so `playscore` says how many it could
allocate, and the oldest notes of that part end early.

## Programs

    make -f native.mk programs
    open build/native/Applications/ScorePlayer.app

This builds the other examples, utilities and applications that work on today's
macOS: command-line programs in `build/native/bin`, applications in
`build/native/Applications`. Nothing is installed, and Xcode is not needed.

* Command line: convertscore, example1, exampleSynthPatch, extractchannel,
  maxamp, mixscorefiles, mixsounds, playpart, playscore, playscorefile,
  playscorefile2, playscorefilemidi, playsnd, playsndfaders, recsnd,
  scorefile2stella, sndinfo.
* Applications: ClariNot, EnvelopeEd, example3, example4, example5, HosePlayer,
  Looching, metronome, metronome2, MidiEcho, MidiEcho-1-Channel,
  MidiFilePlayback, MidiLoop, MidiPlay, MidiRecord, MultipleSoundPlayer,
  PatchCord, PianoRoll, PlayNote, Reich-o-Matic, ScorePlayer, SlideFlute,
  Spectro, TwoWaves.
* The MusicXML plug-in, in `build/native/Plugins`. The MusicKit finds it once it
  is in `~/Library/MusicKitPlugins`.

Sound files are read and written by macOS itself (`Frameworks/SndKit_Native`), in
place of libsndfile. Programs that play sound files also open the sound input, so
macOS asks to let them use the microphone.

The Midi programs need a MIDI device. They have been started, but not tried with
one; recsnd has not been tried either.

Not built:

* Ensemble, edsnd, WaveEdit, ResonSound, ResoLab, SineGen, PerformerExample,
  MusicKitPrefs: written for NeXTSTEP's own windows and Display PostScript. They
  would have to be rewritten. [MusicKit WaveEdit](https://github.com/ascardoso/MusicKit-WaveEdit)
  is a new program after WaveEdit, in a web page, and
  [MusicKit ResoLab](https://github.com/ascardoso/MusicKit-ResoLab) is one after ResoLab.
* QP, QuintClusters, playscorefile-qp, process_soundfiles_dsp,
  exampleUnitGenerator, dspwrap: they need the 56001, its boards or its tools.
* playmidifile, recordmidifile: they use the NeXT's MIDI driver directly.
  playscorefilemidi and MidiFilePlayback do the same work.
* ScoreInspector, the SndView palette, fixedpolicy: parts of the NeXT's Workspace,
  Interface Builder and scheduler.
* SignalProcessing: needs the VST 2 headers, an MP3 library and Xcode. PatchCord's
  AxonNGC77 and segment panels are `.xib` files, which also need Xcode.
* example2: only a fragment is here.

## Faults in the MusicKit itself

Playing scores again uncovered faults that the stubs had hidden. Those that
affect any use of the MusicKit, with or without this engine:

* `MKSynthPatch.m`: a patch that could not be completed because the DSP was full
  was sent `noteEnd` after its contents were gone, which crashed. Any score that
  asks for too many voices could do this.
* `MKUnitGenerator.m`: when setting an argument failed, the error message used the
  number as a string pointer, which crashed instead of reporting it.
* `playpart`: its instrument class was commented out, so it was silent, and its
  clock started from an uninitialized variable.
* `parseScore.m`: a scorefile's `random()` state was freed while the C library
  was still using it, so later calls of `random()` overwrote other memory.
* `MKConductor.m`: a request cancelled by its own receiver released its
  arguments twice; `_rescheduleMsgRequestWithObjectArgs:` passed the retain
  flags as arguments.
* `MKSynthPatch.m`: `isEqual:` compared note tags, so all untagged voices were
  equal, and the wrong one could be removed from a list.
* `_ParName.m`: the table of parameters was smaller than its recorded size.
* `MKOrchestra.m`: stray semicolons made `FOREACHORCH` loops run once, and a
  reused unit generator was not retained. Modulus memory and the memory
  configuration, removed in an unfinished change in 2004, are restored.
* `MKOrchestra.m`: `init` made a second orchestra for the same DSP each time, and
  the orchestras already there were left pointing to freed memory. Any program
  that started, stopped and started again could crash.
* `PerformSound.m`: the sound buffer size was read into a half-filled 64-bit
  variable, and a Mac without a sound input crashed or could not play.
