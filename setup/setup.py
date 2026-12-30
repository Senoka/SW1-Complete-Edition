#!/usr/bin/env python3
"""From your two discs to the finished game, with nothing but what is in the download: no internet, nothing to install.

  tools\\python\\python.exe -I setup\\setup.py [--sw1=<image>] [--xl=<image>] [--data=<folder>]

"Samurai Warriors Complete Edition.exe" runs this, for its own window and for RecompLauncher (--prepare). The download has a small Python, a
compiler, and the engine compiled already (engine/ready, packaging/make_release.py). Your PC does the rest, because it is made from your discs
and may not be passed on: the games' programs are translated to C++ and compiled. What is done already is kept, so it can be stopped and
started at any time. The discs are only read.

Everything it writes goes into the data folder: recompdata beside the program, or the one RecompLauncher names (RECOMPLAUNCHER_DATA).
  game/    the finished game        cache/   what makes the next build quick        discs/   .iso files made from .chd ones        discs.txt

It prints what RecompLauncher reads: "progress 0.4 text" (0 to 1), and "wrong-input <disc1 or disc2> <why>" for a disc that is not the right one.
Other lines are for the log. The last line of all says what went wrong, in words for the player."""
import concurrent.futures
import ctypes
import glob
import hashlib
import os
import re
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
sys.dont_write_bytecode = True
import art  # noqa: E402
import copies  # noqa: E402
import discs  # noqa: E402
import vector_programs  # noqa: E402

ENGINE, READY = os.path.join(ROOT, 'engine'), os.path.join(ROOT, 'engine', 'ready')
LLVM = os.path.join(ROOT, 'tools', 'portable', 'llvm-mingw')
CLANG = os.path.join(LLVM, 'bin', 'clang++.exe')
QUIET = 0x08004000  # no console window, below normal priority: the PC stays usable
option = lambda name: next((w.split('=', 1)[1] for w in sys.argv[1:] if w.startswith('--%s=' % name)), '')
DATA = os.path.abspath(option('data') or os.environ.get('RECOMPLAUNCHER_DATA') or os.path.join(ROOT, 'recompdata'))
GAME, CACHE = os.path.join(DATA, 'game'), os.path.join(DATA, 'cache')
PROGRAM = 'SLUS_210.80'


def feature(number):
    return bool(ctypes.windll.kernel32.IsProcessorFeaturePresent(number))


# The engine is in the download three times (make_release.py, KINDS): for processors with AVX2 (Intel since 2013, AMD since 2015), with SSE4.2
# (since about 2009) and for every other 64-bit one. The newer the faster; the game is the same. Everything of a game has to be compiled for
# the same kind. PS2_PROCESSOR=avx2, sse4 or any picks one, for tests.
MACHINES = {'avx2': (40, ['-mavx2']), 'sse4': (38, ['-march=x86-64-v2']), 'any': (None, [])}  # the number asks Windows for it
KIND = os.environ.get('PS2_PROCESSOR') or next(k for k, (number, _) in MACHINES.items() if number is None or feature(number))
MACHINE = MACHINES[KIND][1]
# The same words the engine's own CMakeLists.txt compiles generated code with.
FLAGS = ['-DPS2_GPU', *MACHINE, '-ffp-contract=off', '-O3', '-DNDEBUG', '-std=gnu++20', '-Wno-unused-label', '-Wno-unused-variable']
LIBRARIES = ['winmm', 'dwmapi', 'ws2_32', 'userenv', 'ntdll', 'synchronization', 'pthread', 'm', 'kernel32', 'user32', 'gdi32', 'winspool', 'shell32', 'ole32', 'oleaut32', 'uuid', 'comdlg32', 'advapi32']


def say(text):
    print(text, flush=True)


def progress(far, text):
    say('progress %.3f %s' % (far, text))


def stop(text):
    say(text)
    sys.exit(1)


def short(path):
    """A path as the compiler gets it: from the program's folder on, so that this can be called anything; a data folder elsewhere by its full name."""
    try:
        near = os.path.relpath(path, ROOT)
    except ValueError:  # another drive
        near = path
    return (path if near.startswith('..') else near).replace('\\', '/')


def call(words):
    return subprocess.run(words, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL, creationflags=QUIET, text=True, encoding='utf-8', errors='replace')


def text_of(path):
    return open(path, encoding='utf-8').read() if os.path.exists(path) else ''


def put(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    if not (os.path.exists(path) and open(path, 'rb').read() == data):
        open(path, 'wb').write(data)


def check_pc():
    for path in (CLANG, os.path.join(READY, KIND, 'libps2runtime.a'), os.path.join(READY, 'eerecomp.exe')):
        if not os.path.exists(path):
            stop('A part of the download is missing: %s. Unpack the whole zip file again; a virus scanner may have taken it out.' % os.path.relpath(path, ROOT))
    os.makedirs(DATA, exist_ok=True)
    free = shutil.disk_usage(DATA).free
    if free < 1.5e9 and not os.path.exists(os.path.join(GAME, 'ps2run.exe')):
        stop('There are only %.1f GB free on this drive. The game needs 1.5 GB. Make some room, or move the whole folder to another drive.' % (free / 1e9))


def jobs():
    """Compilers at once: three quarters of the processor's threads (they run with low priority), but no more than the memory is good for."""
    if os.environ.get('PS2_JOBS', '').isdigit():
        return max(1, int(os.environ['PS2_JOBS']))

    class Memory(ctypes.Structure):
        _fields_ = [('size', ctypes.c_ulong), ('load', ctypes.c_ulong)] + [(n, ctypes.c_ulonglong) for n in ('all', 'free', 'a', 'b', 'c', 'd', 'e')]
    m = Memory(size=ctypes.sizeof(Memory))
    ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(m))
    return max(1, min((os.cpu_count() or 4) * 3 // 4, int(m.all // 1.2e9)))


def take_discs():
    """The images named on the command line go into discs.txt; without them the ones of the last time are taken."""
    found = discs.known(DATA)
    for number, (key, *_) in enumerate(discs.GAMES, 1):
        path = option(key.lower())
        if not path:
            continue
        is_, text = discs.look(path)
        if is_ != key:
            text = 'This is %s' % text if is_ or text.startswith(('not ', 'another ', 'the European', 'the Japanese', 'the Korean', 'the Asian', 'both ', 'packed ', 'Samurai')) else text[0].upper() + text[1:]
            say('wrong-input disc%d %s. Choose your disc of %s (USA).' % (number, text, discs.title_of(key)))
            sys.exit(1)
        found[key] = path
    for key, *_ in discs.GAMES:
        if key not in found:
            stop('Your disc of %s (USA) is needed.' % discs.title_of(key))
        if not os.path.exists(found[key]):
            stop('This disc image is not there any more: %s' % found[key])
    discs.write(DATA, found)


def current():
    """The game that is there was made with this download, for this processor."""
    return os.path.exists(os.path.join(GAME, 'ps2run.exe')) and text_of(os.path.join(GAME, 'made.txt')) == made()


def made():
    return text_of(os.path.join(READY, 'made.txt')).strip() + ', ' + KIND + '\n'


def patch():
    """The game's own files, out of the discs, and its program with this project's changes (patches/game.pnach) in game/."""
    found = discs.known(DATA)
    disc = os.path.join(CACHE, 'disc')
    for key, _, name, sha1, _ in discs.GAMES:
        program = discs.file_of(found[key], name)
        if hashlib.sha1(program).hexdigest() != sha1:
            stop('%s could not be read from %s' % (name, found[key]))
        put(os.path.join(disc, name), program)
    there = os.path.join(CACHE, 'overlays')
    shutil.rmtree(there, ignore_errors=True)
    for name, data in discs.overlays(discs.file_of(found['XL'], 'LDAT_NA.DNS')):
        put(os.path.join(there, name), data)
    vector_programs.read(disc, os.path.join(HERE, 'vector_programs.txt'), CACHE)
    os.makedirs(GAME, exist_ok=True)
    words = [sys.executable, '-I', '-X', 'utf8', os.path.join(ENGINE, 'scripts', 'pnach.py'), 'apply', os.path.join(disc, PROGRAM), os.path.join(GAME, PROGRAM), os.path.join(GAME, 'patches.txt')]
    for section in text_of(os.path.join(HERE, 'patches', 'sections.txt')).splitlines():
        words += ['--section', section]
    for name in ('toggles.txt', 'patches.txt'):
        if os.path.exists(os.path.join(GAME, name)):
            os.remove(os.path.join(GAME, name))
    changes = os.path.join(CACHE, 'game.pnach')
    open(changes, 'w', encoding='utf-8', newline='\n').write(copies.unfold(text_of(os.path.join(HERE, 'patches', 'game.pnach')), program))
    done = call(words + [changes])
    if done.returncode:
        say('\n'.join(done.stdout.strip().splitlines()[-12:]))
        stop('The changes of this edition could not be put into the program of the game. Please report it with the log.')
    shutil.copyfile(os.path.join(HERE, 'patches', 'screen.txt'), os.path.join(GAME, 'screen.txt'))
    shutil.copyfile(os.path.join(HERE, 'entries.txt'), os.path.join(GAME, 'entries.txt'))


def translate():
    """The game's machine code as C++ in cache/generated."""
    out = os.path.join(CACHE, 'generated')
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out)
    elf, toggles = os.path.join(GAME, PROGRAM), os.path.join(GAME, 'toggles.txt')
    for words in ([os.path.join(READY, 'eerecomp.exe'), elf, '--entries', os.path.join(HERE, 'entries.txt'), '--overlays', os.path.join(CACHE, 'overlays'),
                   *(['--toggles', toggles] if os.path.exists(toggles) else []), '--out', out],
                  [os.path.join(READY, 'vurecomp.exe'), os.path.join(CACHE, 'vu1'), out, '--vu0-dir', os.path.join(CACHE, 'vu0'), '--elf', elf]):
        done = call(words)
        say('\n'.join(done.stdout.strip().splitlines()[-1:]))
        if done.returncode:
            say('\n'.join(done.stdout.strip().splitlines()[-12:]))
            stop('The game\'s program could not be translated. This should not happen with an unchanged disc; please report it with the log.')


def stamp():
    """What the compiled parts depend on besides their own text: the compiler and the engine's headers."""
    folder = os.path.join(LLVM, 'bin')
    h = hashlib.sha256(' '.join('%s %d' % (n, os.path.getsize(os.path.join(folder, n))) for n in sorted(os.listdir(folder))).encode())
    for path in sorted(glob.glob(os.path.join(ENGINE, 'runtime', 'include', 'ps2', '*'))):
        h.update(open(path, 'rb').read())
    return h.hexdigest()


def compile_all(tell):
    """Compiles cache/generated/*.cpp; answers with the objects in the order they are linked in."""
    base, work, objects, wanted = stamp(), [], [], set()
    parts, generated = os.path.join(CACHE, 'parts'), os.path.join(CACHE, 'generated')
    os.makedirs(parts, exist_ok=True)
    flags = FLAGS + ['-isystem', 'engine/runtime/include', '-I' + short(generated)]
    for source in sorted(glob.glob(os.path.join(generated, '*.cpp'))):
        name = os.path.basename(source)
        wanted.update((name + '.obj', name + '.key'))
        out, kept = os.path.join(parts, name + '.obj'), os.path.join(parts, name + '.key')
        objects.append(short(out))
        key = hashlib.sha256((base + ' '.join(FLAGS)).encode() + open(source, 'rb').read()).hexdigest()
        if not (os.path.exists(out) and text_of(kept) == key):
            work.append((source, out, kept, key))
    for old in set(os.listdir(parts)) - wanted:
        os.remove(os.path.join(parts, old))

    def one(job, more=()):
        source, out, kept, key = job
        if os.path.exists(kept):
            os.remove(kept)
        done = call([CLANG, *flags, *more, '-c', short(source), '-o', short(out)])
        if done.returncode == 0:
            open(kept, 'w').write(key)
        return done

    all_, failed, start = len(objects), [], time.time()
    count = all_ - len(work)
    say('%d parts, %d to compile, %d at once, for this kind of processor: %s' % (all_, len(work), jobs(), KIND))
    tell(count, all_)
    work.sort(key=lambda j: -os.path.getsize(j[0]))  # the long ones first, so that none is left over at the end
    with concurrent.futures.ThreadPoolExecutor(jobs()) as pool:
        running = {pool.submit(one, job): job for job in work}
        for finished in concurrent.futures.as_completed(running):
            if finished.result().returncode:
                failed.append(running[finished])
                say('%s did not compile, once more later' % os.path.basename(running[finished][0]))
            else:
                count += 1
                tell(count, all_)
    # one at a time now, which helps when the memory was short; a part the compiler crashes on is tried with simpler settings
    for job in failed:
        for more in ((), ('-O1',), ('-O0',)):
            done = one(job, more)
            if done.returncode == 0:
                break
        else:
            say('\n'.join(done.stdout.strip().splitlines()[-15:]))
            stop('The compiler stopped at %s. Restart the PC, close other programs and try again. If it stays like this, please report it with the log.' % os.path.basename(job[0]))
        count += 1
        tell(count, all_)
    say('compiled in %d s' % (time.time() - start))
    return objects


def give_icon(program, path):
    """The game's window and file get a face from the game as their icon (art.py). Without it they have the plain one of Windows."""
    if not os.path.exists(path):
        return
    data, k = open(path, 'rb').read(), ctypes.windll.kernel32
    k.BeginUpdateResourceW.restype = ctypes.c_void_p
    k.UpdateResourceW.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_ushort, ctypes.c_char_p, ctypes.c_ulong]
    k.EndUpdateResourceW.argtypes = [ctypes.c_void_p, ctypes.c_int]
    to = k.BeginUpdateResourceW(program, 0)
    if not to:
        return say('the game has no icon')
    group, good = data[:6], True
    for i in range(int.from_bytes(data[4:6], 'little')):
        entry = data[6 + 16 * i:22 + 16 * i]
        size, at = int.from_bytes(entry[8:12], 'little'), int.from_bytes(entry[12:16], 'little')
        good = good and k.UpdateResourceW(to, 3, i + 1, 0, data[at:at + size], size)
        group += entry[:12] + (i + 1).to_bytes(2, 'little')
    good = good and k.UpdateResourceW(to, 14, 1, 0, group, len(group))
    if not k.EndUpdateResourceW(to, 0 if good else 1) or not good:
        say('the game has no icon')


def link(objects):
    host = sorted('engine/ready/%s/host/%s' % (KIND, n) for n in os.listdir(os.path.join(READY, KIND, 'host')) if n.endswith('.obj') and not n.endswith('_icon.obj'))  # versions up to 1.3 had one with a drawn icon: an update leaves it behind
    new = os.path.join(GAME, 'ps2run.new.exe')
    words = [*MACHINE, '-ffp-contract=off', '-O3', '-DNDEBUG', '-mwindows', '-static-libgcc', '-static-libstdc++', '-Wl,--stack,16777216', *host, *objects,
             'engine/ready/%s/libps2runtime.a' % KIND, 'engine/ready/libSDL2.dll.a', 'engine/ready/libwgpu_native.a', *('-l' + n for n in LIBRARIES), '-o', short(new)]
    listed = os.path.join(CACHE, 'link.txt')  # too long for a command line
    open(listed, 'w', encoding='utf-8', newline='\n').write('\n'.join('"%s"' % w for w in words) + '\n')
    done = call([CLANG, '@' + short(listed)])
    if done.returncode:
        say('\n'.join(done.stdout.strip().splitlines()[-15:]))
        stop('The parts of the game could not be put together. Please report it with the log.')
    give_icon(new, os.path.join(DATA, 'art', 'icon.ico'))
    try:
        for name in ('SDL2.dll', 'dxcompiler.dll'):
            shutil.copyfile(os.path.join(READY, name), os.path.join(GAME, name))
        for name in ('swce_upscaler.dll', 'nvngx_dlss.dll', 'amd_fidelityfx_loader_dx12.dll', 'amd_fidelityfx_upscaler_dx12.dll'):  # versions 1.1 to 1.2.4 had them: an update leaves them behind
            for folder in (READY, GAME):
                if os.path.exists(os.path.join(folder, name)):
                    os.remove(os.path.join(folder, name))
        os.replace(new, os.path.join(GAME, 'ps2run.exe'))
    except PermissionError:
        stop('The game is running, so it cannot be replaced. Close it and try again.')


def shaders():
    """The shaders come translated with the download (what is missing for this graphics card is translated now). The card's driver has a step of
    its own, which it remembers for each program: done here once for every RESOLUTION, so that no start of the game has to wait for it."""
    place = os.path.join(GAME, 'shaders')
    if os.path.isdir(os.path.join(READY, 'shaders')):
        shutil.copytree(os.path.join(READY, 'shaders'), place, dirs_exist_ok=True)
    until = time.time() + 180
    for scale in (4, 3, 2, 1):
        progress(0.985 + 0.003 * (4 - scale), 'Preparing the shaders for your graphics card, %d of 4' % (5 - scale))
        try:
            subprocess.run([os.path.join(GAME, 'ps2run.exe'), '--prepare-shaders'], cwd=GAME, env={**os.environ, 'PS2_SCALE': str(scale)}, stdin=subprocess.DEVNULL,
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=max(1, until - time.time()))
        except (OSError, subprocess.SubprocessError):
            return say('the shaders were not prepared: the game does it when it starts')


def main():
    sys.stdout.reconfigure(encoding='utf-8', errors='replace')
    start = time.time()
    check_pc()
    progress(0.0, 'Reading your discs')
    take_discs()
    problem = discs.plain(DATA, os.path.join(READY, 'chdunpack.exe'), lambda done, all_: progress(0.10 * done / all_, 'Unpacking your .chd files'))
    if problem:
        stop(problem)
    problem = art.main(DATA)
    if problem:
        say(problem)
    if current():  # RecompLauncher runs this after every update
        return progress(1, 'Already built')
    if os.path.exists(os.path.join(GAME, 'made.txt')):  # from here on the game is not finished; made.txt comes back at the very end
        os.remove(os.path.join(GAME, 'made.txt'))
    progress(0.11, 'Reading your discs')
    patch()
    progress(0.13, 'Translating the game to C++')
    translate()
    progress(0.16, 'Building the game')
    objects = compile_all(lambda done, all_: progress(0.16 + 0.82 * done / all_, 'Building the game, part %d of %d' % (done, all_)))
    progress(0.98, 'Putting the game together')
    link(objects)
    shaders()
    open(os.path.join(GAME, 'made.txt'), 'w', encoding='utf-8', newline='\n').write(made())  # the program sees an update by it
    say('done after %d s' % (time.time() - start))
    progress(1, 'The game is ready')


if __name__ == '__main__':
    main()
