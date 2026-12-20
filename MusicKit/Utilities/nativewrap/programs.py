#!/usr/bin/env python3
"""programs.py - build the example programs, utilities and applications.

Run by  make -f native.mk programs  once the library has been compiled:
    programs.py <build dir> <file listing the library's objects> <CFLAGS...> -- <LIBS...>

Command-line programs go to <build dir>/bin, applications to
<build dir>/Applications and plug-ins to <build dir>/Plugins. Only what has
changed is built again. Everything that is missing here, and why, is listed in
Documentation/NativeSynthesis.md.
"""
import glob
import os
import plistlib
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

EX, AP, UT = 'Examples/', 'Applications/', 'Utilities/ScorefileUtils/'
PM = AP + 'PhysicalModels/'

# name: folder, or a list of source files
TOOLS = {
    **{n: EX + n for n in '''example1 extractchannel maxamp mixscorefiles
        mixsounds playpart playscorefile playscorefile2 playscorefilemidi
        playsnd playsndfaders recsnd sndinfo'''.split()},
    # plays a scorefile from standard input with the four SynthPatches here
    'exampleSynthPatch': [EX + 'exampleSynthPatch/%s.m' % n for n in
                          ('Envy', 'EnvySimplified', 'FM', 'Simplicity')]
                         + [EX + 'playscorefile2/playscorefile2.m'],
    'convertscore': UT + 'Translators/convertscore.tproj',
    'scorefile2stella': UT + 'Translators/scorefile2stella.tproj',
}

# name: (folder, main interface, principal class if not NSApplication)
APPS = {
    'MidiEcho': (EX + 'MidiEcho', 'MidiEcho-macosx'),
    'MidiEcho-1-Channel': (EX + 'MidiEcho-1-MIDI-Channel', 'MidiEcho'),
    'MidiFilePlayback': (EX + 'MidiFilePlayback', 'MIDIFilePlayback-macosx'),
    'MidiLoop': (EX + 'MidiLoop', 'MidiLoop-macosx'),
    'MidiPlay': (EX + 'MidiPlay', 'MidiPlay'),
    'MidiRecord': (EX + 'MidiRecord', 'MidiRecord-macos'),
    'MultipleSoundPlayer': (EX + 'MultipleSoundPlayer', 'MultipleSoundPlayer-macosx'),
    'PlayNote': (EX + 'PlayNote', 'PlayNote', 'ExampApp'),
    'example3': (EX + 'example3', 'example3'),
    'example4': (EX + 'example4', 'example4'),
    'example5': (EX + 'example5', 'example5'),
    'metronome': (EX + 'metronome', 'metronome', 'Metronome'),
    'metronome2': (EX + 'metronome2', 'metronome', 'MyApplication'),
    'EnvelopeEd': (AP + 'EnvelopeEd', 'EnvelopeEd'),
    'Looching': (AP + 'Looching', 'Looching', 'Stopit'),
    'PatchCord': (AP + 'PatchCord', 'PatchCord'),
    'PianoRoll': (AP + 'PianoRoll', 'PianoRoll-macosx'),
    'ScorePlayer': (AP + 'ScorePlayer', 'ScorePlayer'),
    'Spectro': (AP + 'Spectro', 'Spectro'),
    'TwoWaves': (AP + 'TwoWaves', 'TwoWaves'),
    'ClariNot': (PM + 'ClariNot', 'ClariNot', 'Controller'),
    'HosePlayer': (PM + 'HosePlayer', 'HosePlayer', 'Controller'),
    'Reich-o-Matic': (PM + 'Reich-o-Matic', 'Reich-o-Matic'),
    'SlideFlute': (PM + 'SlideFlute', 'SlideFlute', 'Controller'),
}
# The library has its own, newer copy of these.
SKIP = {PM + 'HosePlayer/' + n for n in
        ('BiquadUG.m', 'BiquadUGx.m', 'BiquadUGy.m', 'biquadUGInclude.m')}
RESOURCES = ('.tiff', '.icns', '.png', '.gif', '.snd', '.strings', '.services', '.rtf')
PLUGINS = {'MusicXML': 'Plugins/MusicXML'}


def newer(target, sources):
    try:
        t = os.path.getmtime(target)
    except OSError:
        return True
    return any(os.path.getmtime(s) > t for s in sources if os.path.exists(s))


def run(args):
    r = subprocess.run(args, capture_output=True, text=True, errors='replace')
    if r.returncode:
        sys.exit('failed: %s\n%s' % (args[-1], r.stderr[-3000:]))


def walk(folder):
    for path, dirs, files in os.walk(folder):
        dirs[:] = sorted(d for d in dirs if not d.endswith(('.xcodeproj', 'PBUserInfo')))
        yield path, dirs, sorted(files)


def main():
    out, listing = sys.argv[1:3]
    rest = sys.argv[3:]
    cflags, libs = rest[:rest.index('--')], rest[rest.index('--') + 1:]
    library = open(listing).read().split()
    me = os.path.abspath(__file__)

    def compile_all(name, where):
        if isinstance(where, str):
            src = [os.path.join(p, f) for p, _, fs in walk(where) for f in fs
                   if f.endswith(('.m', '.c')) and '.nib' not in p]
            sub = sorted({p for p, _, _ in walk(where) if '.nib' not in p and '.lproj' not in p})
        else:
            src, sub = where, sorted({os.path.dirname(f) for f in where})
        src = [s for s in src if s not in SKIP]
        folder = '%s/obj/programs/%s' % (out, name)
        os.makedirs(folder, exist_ok=True)

        def one(s):
            o = '%s/%s.o' % (folder, os.path.basename(s)[:-2])
            deps = [s, me, 'native.mk']
            if os.path.exists(o[:-1] + 'd'):
                d = open(o[:-1] + 'd').read().split(':', 1)[1].replace('\\\n', ' ')
                deps += [x.replace('\\ ', ' ') for x in re.split(r'(?<!\\)\s+', d.strip())]
            if newer(o, deps):
                run(['clang', *cflags, *['-I' + d for d in sub], '-MMD', '-c', '-o', o, s])
            return o
        with ThreadPoolExecutor() as pool:
            return list(pool.map(one, src))

    def link(target, objects, extra=()):
        if newer(target, objects + library + [me]):
            os.makedirs(os.path.dirname(target), exist_ok=True)
            run(['clang', *extra, *objects, *library, *libs, '-o', target])
            return True

    def beside(folder):
        """example1 and example3 play their notes with playscore."""
        shutil.copy2(out + '/playscore', folder)

    for name, where in TOOLS.items():
        if link('%s/bin/%s' % (out, name), compile_all(name, where)):
            print('built', name)
    beside('%s/bin' % out)

    for name, (folder, nib, *principal) in APPS.items():
        app = '%s/Applications/%s.app' % (out, name)
        res = app + '/Contents/Resources'
        built = link('%s/Contents/MacOS/%s' % (app, name), compile_all(name, folder))
        inputs = [os.path.join(p, f) for p, _, fs in walk(folder) for f in fs]
        if not built and not newer(app + '/Contents/Info.plist', inputs + [me]):
            continue
        shutil.rmtree(res, ignore_errors=True)
        os.makedirs(res)
        for p, dirs, files in walk(folder):
            for d in list(dirs):
                # only interfaces saved for macOS; Help is read as it stands
                if d.endswith('.nib') and '.lproj' in p:
                    dirs.remove(d)
                    if os.path.exists(os.path.join(p, d, 'keyedobjects.nib')):
                        shutil.copytree(os.path.join(p, d), '%s/English.lproj/%s' % (res, d))
                elif d.endswith(('.gorm', '.nib', '.gmodel')):
                    dirs.remove(d)
                elif d == 'Help':
                    dirs.remove(d)
                    shutil.copytree(os.path.join(p, d), res + '/Help')
            for f in files:
                if f.lower().endswith(RESOURCES):
                    d = res + ('/English.lproj' if p.endswith('.lproj') else '')
                    os.makedirs(d, exist_ok=True)
                    shutil.copy(os.path.join(p, f), d)
        if not os.path.isdir('%s/English.lproj/%s.nib' % (res, nib)):
            sys.exit('%s has no interface %s' % (name, nib))

        info = {'CFBundleInfoDictionaryVersion': '6.0', 'CFBundlePackageType': 'APPL'}
        for f in glob.glob(folder + '/*-Info.plist'):
            info = plistlib.load(open(f, 'rb'))
        info = {k: v for k, v in info.items() if v not in ('', None)}
        info.update(CFBundleDevelopmentRegion='English', CFBundleExecutable=name, CFBundleName=name,
                    CFBundleIdentifier='org.musickit.native.' + name.replace('_', '-'),
                    NSMainNibFile=nib,
                    # dark mode makes white text on their light grey panels
                    NSRequiresAquaSystemAppearance=True, LSMinimumSystemVersion='11.0',
                    NSPrincipalClass=principal[0] if principal else 'NSApplication',
                    NSMicrophoneUsageDescription='%s records sound.' % name)
        if '$' in str(info.get('CFBundleVersion', '')):
            del info['CFBundleVersion']
        if name == 'example3':
            beside(app + '/Contents/MacOS')
            run(['codesign', '--force', '--sign', '-', app + '/Contents/MacOS/playscore'])
        icon = info.get('CFBundleIconFile')
        if not icon or not glob.glob('%s/%s*' % (res, icon)):
            info.pop('CFBundleIconFile', None)
        plistlib.dump(info, open(app + '/Contents/Info.plist', 'wb'))
        run(['codesign', '--force', '--sign', '-', app])
        print('built', name + '.app')

    for name, folder in PLUGINS.items():
        plug = '%s/Plugins/%s.mkplugin' % (out, name)
        objects = compile_all(name, folder)
        binary = '%s/Contents/MacOS/%s' % (plug, name)
        if newer(binary, objects + [me]):
            os.makedirs(os.path.dirname(binary), exist_ok=True)
            # it uses the MusicKit inside the program that loads it
            run(['clang', '-bundle', '-undefined', 'dynamic_lookup', *objects, *libs, '-o', binary])
            plistlib.dump({'CFBundleExecutable': name, 'CFBundleName': name, 'CFBundlePackageType': 'BNDL',
                           'CFBundleIdentifier': 'org.musickit.native.' + name, 'NSPrincipalClass': name},
                          open(plug + '/Contents/Info.plist', 'wb'))
            run(['codesign', '--force', '--sign', '-', plug])
            print('built', name + '.mkplugin')


if __name__ == '__main__':
    main()
