#!/usr/bin/env python3
"""Tests the native synthesis engine.

check.py <playscore> <livetest> <score dir> <output dir>

1. Plays a known note on every synthesis instrument in the library, and measures
   the pitch, the level and the silence after the release.
2. Compares the sidebands of an FM note with the Bessel functions that define them.
3. Renders every scorefile twice: each must succeed, make sound, and give the
   same bytes both times.
4. Plays some scores live, on a silent clock instead of a sound device: the sound
   must be that of the file, without interruption.
5. Plays notes live at uneven moments: each must sound when it should.
6. Mixes two scores that together need more voices than fit: the mix must play.
7. Runs the playpart example: it must make sound.

Uses only the Python standard library. Leaves the sound files in the output dir.
"""
import array, math, os, struct, subprocess, sys

PATCHES = """DBFm1vi DBWave1v DBWave1vi DBWave2vi Fm1 Fm1i Fm1v Fm1vi Fm2cnvi Fm2cvi
Fm2pnvi Fm2pvi Pluck Shape Shapev Simp Wave1 Wave1i Wave1v Wave1vi""".split()

FREQ, AMP = 440.0, 0.2

ONE_NOTE = """info samplingRate:22050;
part voice;
voice synthPatch:"%s" synthPatchCount:1;
envelope ampFun = [(0,0)(.05,1)|(.2,0)];
BEGIN;
voice (noteUpdate) %s;
t .1;
voice (1.0) freq:%g bearing:0;
t 1.8;
END;
"""
# Simple tones: no vibrato and no noise, so that the pitch can be measured.
TONE = "amp:%g ampEnv:ampFun svibAmp:0 rvibAmp:0 noiseAmp:0 m1Ind1:%d m2Ind1:0"
PLUCK = "amp:%g sustain:1 pickNoise:0.005" % AMP

def parameters(patch):
    """An FM instrument is a plain oscillator at index 0, a waveshaper at 1."""
    return PLUCK if patch == "Pluck" else TONE % (AMP, patch.startswith("Shape"))

def expected_level(patch):
    """In each channel of a centred sound. A string starts as filtered noise, so
    the level of its partials is random."""
    return (.002, .05) if patch == "Pluck" else (AMP * .70, AMP * .715)

failures = 0

def report(ok, what, detail):
    global failures
    failures += not ok
    print("%-4s  %-22s %s" % ("ok" if ok else "FAIL", what, detail))

def render(playscore, score, out):
    """Returns an error message, or None."""
    r = subprocess.run([playscore, "-q", "-w", out, score], capture_output=True,
                       text=True, errors="replace")
    if r.returncode:
        return "playscore returned %d: %s" % (r.returncode, r.stderr.strip()[-200:])
    if not os.path.exists(out + ".snd"):
        return "no sound file was written"

def load(path):
    """Returns the sampling rate and a list of channels, scaled to +/- 1."""
    data = open(path, "rb").read()
    magic, offset, size, fmt, rate, channels = struct.unpack(">4s5I", data[:24])
    assert magic == b".snd" and fmt == 3, path
    body = data[offset:]
    a = array.array("h", body[:len(body) // 2 * 2])
    if sys.byteorder == "little":
        a.byteswap()
    return rate, [[s / 32768.0 for s in a[c::channels]] for c in range(channels)]

def rms(x):
    return math.sqrt(sum(s * s for s in x) / len(x)) if x else 0.0

def level(x, rate, freq):
    """Amplitude of the sinusoid at freq, seen through a Hann window."""
    n, w = len(x), 2 * math.pi * freq / rate
    re = im = 0.0
    for i, s in enumerate(x):
        s *= 1 - math.cos(2 * math.pi * i / n)
        re += s * math.cos(w * i)
        im += s * math.sin(w * i)
    return 2 * math.hypot(re, im) / n

def pitch(x, rate, near):
    """The strongest frequency within 3% of near."""
    lo, hi = near * .97, near * 1.03
    for _ in range(4):
        step = (hi - lo) / 10
        best = max((lo + step * i for i in range(11)), key=lambda f: level(x, rate, f))
        lo, hi = best - step, best + step
    return best

def bessel(n, x):
    return sum((-1) ** k / (math.factorial(k) * math.factorial(k + n)) * (x / 2) ** (2 * k + n)
               for k in range(20))

def write(path, text):
    with open(path, "w") as f:
        f.write(text)

def check_patches(playscore, out):
    for name in PATCHES:
        score = os.path.join(out, "note_%s.score" % name)
        snd = os.path.join(out, "note_%s" % name)
        write(score, ONE_NOTE % (name, parameters(name), FREQ))
        error = render(playscore, score, snd)
        if error:
            report(False, name, error)
            continue
        rate, (left, right) = load(snd + ".snd")
        x = left[int(.4 * rate):int(.7 * rate)]
        tail = left[int(1.6 * rate):] + right[int(1.6 * rate):]
        f, a = pitch(x, rate, FREQ), level(x, rate, FREQ)
        cents = 1200 * math.log2(f / FREQ)
        low, high = expected_level(name)
        quiet = max(map(abs, tail), default=0)
        ok = abs(cents) < 2 and low < a < high and quiet < .001
        report(ok, name, "%.2f Hz (%+.1f cents)  level %.3f  after release %.5f"
               % (f, cents, a, quiet))

def check_fm(playscore, out):
    score, snd = os.path.join(out, "fm.score"), os.path.join(out, "fm")
    ratio, index, carrier = 358 / 256, 2.0, 1000.0   # ratios are kept in 1/256ths
    write(score, ONE_NOTE % ("Fm1i", "amp:%g ampEnv:ampFun cRatio:1 m1Ratio:%r m1Ind1:%g"
                             % (AMP, ratio, index), carrier))
    error = render(playscore, score, snd)
    if error:
        return report(False, "FM spectrum", error)
    rate, (left, right) = load(snd + ".snd")
    x = left[int(.3 * rate):int(.9 * rate)]
    scale = level(x, rate, carrier) / abs(bessel(0, index))
    worst = 0
    for n in range(-3, 5):
        f = abs(carrier + n * ratio * carrier)
        worst = max(worst, abs(level(x, rate, f) / scale - abs(bessel(abs(n), index))))
    report(worst < .03, "FM spectrum", "largest sideband error %.3f of full level" % worst)

LIVE_SCORES = ["Examp1.score", "Examp2.score", "Examp5.score", "Examp9.score"]

def live(command, copy):
    """Runs a program without a sound device, copying what it plays."""
    env = dict(os.environ, MUSICKIT_SOUND_OUT="none", MUSICKIT_SOUND_OUT_COPY=copy)
    return subprocess.Popen(command, env=env, stdout=subprocess.PIPE,
                            stderr=subprocess.PIPE, text=True, errors="replace")

def check_live_scores(playscore, scores, out):
    """Needs the files that check_scores() has left."""
    runs = []
    for file in LIVE_SCORES:                  # all at once, since it takes a while
        copy = os.path.join(out, file + ".raw")
        runs.append((file, copy, live([playscore, os.path.join(scores, file)], copy)))
    for file, copy, run in runs:
        errors = run.communicate()[1]
        data = open(os.path.join(out, file + ".snd"), "rb").read()
        a = array.array("h", data[struct.unpack(">I", data[4:8])[0]:])
        if sys.byteorder == "little":
            a.byteswap()
        same = run.returncode == 0 and a.tobytes() in open(copy, "rb").read()
        smooth = "interrupted" not in errors
        report(same and smooth, "live " + file, ("same as the file" if same else "DIFFERS")
               + ("" if smooth else ", INTERRUPTED"))

def check_live_notes(livetest, out):
    copy, rate = os.path.join(out, "livetest.raw"), 22050
    run = live([livetest, "0.1"], copy)
    sent = [float(t) for t in run.communicate()[0].split()]
    a = array.array("h", open(copy, "rb").read())
    heard, last = [], -rate
    for i in range(0, len(a), 2):
        if abs(a[i]) + abs(a[i + 1]) > 8:
            if i // 2 - last > 600:
                heard.append(i / 2 / rate)
            last = i // 2
    # The delta time says that each change takes effect .1 seconds later.
    error = max((abs(h - s - .1) for s, h in zip(sent, heard)), default=1)
    report(len(sent) == len(heard) == 12 and error < .01, "live notes",
           "%d of %d heard, at most %.1f ms off" % (len(heard), len(sent), error * 1000))

def check_mix(playscore, scores, out):
    mix, snd = os.path.join(out, "mix.score"), os.path.join(out, "mix")
    r = subprocess.run([os.path.join(os.path.dirname(playscore), "mixscorefiles"), "-o", mix,
                        "-i", os.path.join(scores, "Examp1.score"),
                        "-i", os.path.join(scores, "Examp2.score"), "-s", "5"], capture_output=True)
    error = "mixscorefiles returned %d" % r.returncode if r.returncode else render(playscore, mix, snd)
    if error:
        return report(False, "mixed scores", error)
    rate, (left, right) = load(snd + ".snd")
    first, second = rms(left[:4 * rate]), rms(left[6 * rate:14 * rate])
    report(min(first, second) > .005, "mixed scores", "levels %.3f and %.3f" % (first, second))

def check_playpart(playscore, out):
    """Listens to its first seconds; it plays for four minutes."""
    copy = os.path.join(out, "playpart.raw")
    run = live([os.path.join(os.path.dirname(playscore), "playpart")], copy)
    try:
        run.wait(8)
    except subprocess.TimeoutExpired:
        run.kill()
    run.communicate()
    data = open(copy, "rb").read()
    a = array.array("h", data[:len(data) // 4 * 4])
    level = rms([s / 32768.0 for s in a])
    report(len(a) > 100000 and level > .005, "playpart", "%d samples, level %.3f" % (len(a) // 2, level))

BAD_FILES = {
    "makefile": "# Not a score\n\ntar:\n\ttar cf - Makefile | (cd $(DIR); tar xf -)\n",
    "text.score": "hello world\n",
    "errors.score": "garbage $$ !!\n;\n" * 50,
    "empty.score": "",
    "nonotes.score": "BEGIN;\nEND;\n",
    "junk.midi": "x",
}

def check_bad_files(playscore, out):
    """There must be an error message, not a crash or a sound file."""
    wrong = []
    for name, text in list(BAD_FILES.items()) + [("missing.score", None)]:
        path, snd = os.path.join(out, "bad_" + name), os.path.join(out, "bad")
        if text is not None:
            write(path, text)
        for options in ([], ["-q"], ["-f"]):
            if "-f" in options and name == "nonotes.score":
                continue                      # an empty performance, which is fine
            r = subprocess.run([playscore] + options + ["-w", snd, path],
                               capture_output=True, text=True, errors="replace", timeout=60)
            if r.returncode != 1 or not r.stderr.strip():
                wrong.append("%s returned %d" % (" ".join(options + [name]), r.returncode))
    report(not wrong, "bad files", ", ".join(wrong) or "all refused")

def check_scores(playscore, scores, out):
    for file in sorted(os.listdir(scores)):
        if not file.endswith("score"):
            continue
        snd = os.path.join(out, file)
        error = render(playscore, os.path.join(scores, file), snd)
        if error:
            report(False, file, error)
            continue
        first = open(snd + ".snd", "rb").read()
        error = render(playscore, os.path.join(scores, file), snd)
        same = not error and first == open(snd + ".snd", "rb").read()
        rate, channels = load(snd + ".snd")
        peak = max(max(map(abs, c), default=0) for c in channels)
        report(same and peak > .02, file, "%6.1f s  peak %.3f  %s"
               % (len(channels[0]) / rate, peak, "" if same else "NOT REPEATABLE"))

if __name__ == "__main__":
    if len(sys.argv) != 5:
        sys.exit(__doc__)
    playscore, livetest, scores, out = sys.argv[1:]
    os.makedirs(out, exist_ok=True)
    check_patches(playscore, out)
    check_fm(playscore, out)
    check_bad_files(playscore, out)
    check_scores(playscore, scores, out)
    check_live_scores(playscore, scores, out)
    check_live_notes(livetest, out)
    check_mix(playscore, scores, out)
    check_playpart(playscore, out)
    print("%d failed" % failures if failures else "all passed")
    sys.exit(failures != 0)
