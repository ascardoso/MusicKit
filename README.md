# MusicKit
The MusicKit &amp; SndKit is an object-oriented software system for building music, sound, signal processing &amp; MIDI applications.

See the README under MusicKit for full details.

## History

The older history is from the credits in [MusicKit/README.md](MusicKit/README.md), which name many more contributors.

- **1988, NeXT.** The MusicKit was shown at the introduction of the NeXT computer, and came with NeXT software releases 1.0 and 2.0. David A. Jaffe designed and wrote it, and Julius O. Smith III wrote its signal processing software. Its instruments ran on the computer's Motorola 56001 signal processor.
- **From NeXT's release 3.0, Stanford.** Stanford University's CCRMA distributed and supported it as version 4. NeXT released the source to Stanford in 1994.
- **From 1998, other systems.** Stephen Brandon ported it to OpenStep and wrote the SndKit, an open source replacement for NeXT's SoundKit. Leigh M. Smith brought it to Mac OS X and Windows, and has kept [the project](https://github.com/leighsmith/MusicKit) since. Computers no longer had the signal processor, so the code that talked to it became placeholders, and the synthesis instruments fell silent.
- **2026, today's macOS.** Gregory Casamento updated the build for current GNUstep and then, in [gcasa/MusicKit](https://github.com/gcasa/MusicKit), for current macOS. There ScorePlayer plays scores through the synthesizer built into macOS, in place of the original instruments.
- **December 2026, this version.** It starts from Gregory Casamento's and brings the original instruments back, with software that does the signal processor's work.

## What this version adds

- **The original instruments**, played live or written to a file, without a signal processor. [Native synthesis](MusicKit/Documentation/NativeSynthesis.md) explains how.
- **Fixes for crashes** that real scores brought out, such as scores with more voices than fit.
- **More programs that build** on today's macOS: 24 applications and 17 command-line programs, with only the command-line tools.

| Version | Mac build | Synthesis instruments |
|---|---|---|
| [leighsmith/MusicKit](https://github.com/leighsmith/MusicKit) | Its build script expects GNUstep | Placeholders |
| [gcasa/MusicKit](https://github.com/gcasa/MusicKit) | Current macOS | ScorePlayer uses the macOS synthesizer |
| This one | Current macOS | The original instruments |

To see, hear and edit scores in a web browser without building anything, use
[MusicKit Score Viewer](https://github.com/ascardoso/MusicKit-Score-Viewer), which includes this engine. To draw
new waveforms for scores, use [MusicKit WaveEdit](https://github.com/ascardoso/MusicKit-WaveEdit), a new
program after the original WaveEdit. To explore filters and vowel sounds, use
[MusicKit ResoLab](https://github.com/ascardoso/MusicKit-ResoLab), a new program after
the original ResoLab.

## Playing scores with the original instruments

A native engine plays the MusicKit's synthesis instruments without a DSP chip. It
needs only the command-line tools and python3:

```sh
cd MusicKit
make -f native.mk
build/native/playscore Music/Scorefiles/Examp1.score
```

[Native synthesis](MusicKit/Documentation/NativeSynthesis.md) describes it.

To design patches from unit generators in a web browser, see
[MusicKit Patcher](https://github.com/ascardoso/MusicKit-Patcher).

## Building on macOS

Install the current Xcode command-line tools, then run:

```sh
./MusicKit/build.sh
```

The script configures optional features and builds the native frameworks,
command-line utilities, examples, and applications without requiring a
system-wide framework installation or code-signing identity. Products are
written to `.build/DerivedData/Build/Products/Development`.

For example:

```sh
.build/DerivedData/Build/Products/Development/sndinfo sound.snd
open .build/DerivedData/Build/Products/Development/ScorePlayer.app
```

ScorePlayer uses the built-in macOS DLS software synthesizer for legacy DSP
score parts. Its audio path and score playback can be checked without the UI:

```sh
.build/DerivedData/Build/Products/Development/ScorePlayer.app/Contents/MacOS/ScorePlayer --audio-self-test
.build/DerivedData/Build/Products/Development/ScorePlayer.app/Contents/MacOS/ScorePlayer --play-score MusicKit/Music/Scorefiles/Examp1.score
```

Set `CONFIGURATION` or `MACOSX_DEPLOYMENT_TARGET` in the environment to
override the defaults. Optional MP3, Ogg/Vorbis, libsndfile, and streaming
support is disabled when those third-party libraries are unavailable; native
macOS audio and MIDI support remains enabled.

## Installing the applications

Install all built legacy applications and their required frameworks with:

```sh
./install.sh
```

The default destination is `~/Applications/MusicKit`. Pass a different
destination as the first argument, or use `--skip-build` to install existing
build products.
