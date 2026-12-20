# MusicKit
The MusicKit &amp; SndKit is an object-oriented software system for building music, sound, signal processing &amp; MIDI applications.

See the README under MusicKit for full details.

## Playing scores with the original instruments

A native engine plays the MusicKit's synthesis instruments without a DSP chip. It
needs only the command-line tools and python3:

```sh
cd MusicKit
make -f native.mk
build/native/playscore Music/Scorefiles/Examp1.score
```

To design patches from unit generators, open MusicKit Patcher in a web browser:

```sh
open Applications/MusicKitPatcher/index.html
```

[Native synthesis](MusicKit/Documentation/NativeSynthesis.md) describes both.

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
