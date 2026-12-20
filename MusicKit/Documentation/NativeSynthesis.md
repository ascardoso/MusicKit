# Native synthesis

The MusicKit's instruments ran on a Motorola 56001 signal processor. When the
hardware went away, the code that talks to it (MKDSP) became stubs, and the
MusicKit lost its synthesizer. This engine puts one back. It runs on the host,
needs no signal processor, and leaves MKOrchestra, the SynthPatches and the
scorefile language as they were.

    make -f native.mk
    build/native/playscore -w examp1 Music/Scorefiles/Examp1.score
    make -f native.mk check

The second command writes `examp1.snd`. Only clang, make and python3 are needed.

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
* Time-stamped messages arrive in order. The engine computes all ticks before a
  message's time stamp, then applies it.

To add a unit generator, put its `.asm` source with DSPWRAP information in
`ugsrc`, and a `KERNEL(name)` in `dsp_native.c`.

## What is the same, and what is not

The limits are the original ones: memory, and 64 L arguments, bound the number
of voices, so notes are preempted or left out as they were. `RockingCarol` and
`MarchKings` report a few notes that Pluck can't play.

* Sound goes to a file, as fast as it can be computed. There is no real-time
  output yet.
* Sound input reads as silence. The Ariel QuintProcessor is not supported.
* The nominal program lengths and times are not the 56001's, so a piece that
  overloaded the original may play more voices here.
* The first tick of an `asympenv` envelope segment can differ from the 56001's.
* There are no recordings from the original hardware to compare with. `check`
  measures pitch, level, release and FM spectrum against theory, not against a
  NeXT.

## Faults in the MusicKit itself

Playing scores again uncovered faults that the stubs had hidden. Those that
affect any use of the MusicKit, with or without this engine:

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
