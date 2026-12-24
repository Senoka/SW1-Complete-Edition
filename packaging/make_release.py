#!/usr/bin/env python3
"""Packs the one zip a player needs: the program, the setup, our engine compiled, a small compiler and a small Python. Nothing is fetched later.

  python -I packaging/make_release.py <version> <folder of llvm-mingw> <python-3.x-embed-amd64.zip> [<zip file to write>] [--check=<folder>]

Runs in this repository on Windows, with CMake and Ninja on the PATH, and engine/third_party filled (engine/scripts/setup.sh --native-only and
fetch_dxc.sh do that; upscaler/README.md says how wgpu-native and engine/third_party/upscaler are made). --check names a folder with games.txt (folders with the games' own files) and private.txt (words that must not be in
the zip); then everything compiled here is compared with them (packaging/checks.py), and nothing is written when something is found.

What goes in: the files of this repository the setup reads, engine/ready (the engine's compiled parts, made without a path of this PC in them),
tools/portable/llvm-mingw (of the compiler only what a game needs: LLVM_FILES, the headers the generated code includes, LIBRARIES),
tools/portable/python (python.org's embeddable package, untouched), the licences, and "Samurai Warriors Complete Edition.exe"."""
import glob
import hashlib
import os
import re
import subprocess
import sys
import tempfile
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT, ENGINE = os.path.dirname(HERE), os.path.join(os.path.dirname(HERE), 'engine')
sys.path.insert(0, HERE)
sys.dont_write_bytecode = True
import checks  # noqa: E402

NAME = 'Samurai Warriors Complete Edition'
# the engine for each kind of processor: words for the compiler, the same as MACHINES in setup/setup.py
KINDS = {'avx2': '-mavx2', 'sse4': '-march=x86-64-v2', 'any': ''}
LLVM_FILES = ['bin/' + n for n in ('clang++.exe', 'ld.lld.exe', 'libc++.dll', 'libunwind.dll', 'libwinpthread-1.dll', 'x86_64-w64-windows-gnu.cfg', 'mingw32-common.cfg')]
LLVM_WILD = ['bin/clang-[0-9]*.exe', 'bin/libLLVM-*.dll', 'bin/libclang-cpp.dll', 'lib/clang/*/lib/windows/libclang_rt.builtins-x86_64.a', 'LICENSE.TXT']
# what linking the game reads (clang++ -Wl,--verbose), and dllcrt2.o for the libraries the game builds while it runs (runtime/src/live_build.cpp)
LIBRARIES = ['lib%s.a' % n for n in ('advapi32', 'c++', 'comdlg32', 'dwmapi', 'gdi32', 'kernel32', 'm', 'mingw32', 'mingwex', 'moldname', 'msvcrt', 'ntdll', 'ole32', 'oleaut32',
                                     'pthread', 'pthread.dll', 'shell32', 'synchronization', 'unwind', 'user32', 'userenv', 'uuid', 'winmm', 'winspool', 'ws2_32', 'ucrt', 'ucrtbase')]
LIBRARIES += ['crt2.o', 'dllcrt2.o', 'crtbegin.o', 'crtend.o']
slashes = lambda path: path.replace('\\', '/')


def run(words, folder=ENGINE):
    done = subprocess.run(words, cwd=folder, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, encoding='utf-8', errors='replace', creationflags=0x4000)
    if done.returncode:
        sys.exit('%s\n%s' % (' '.join(words)[:300], done.stdout[-3000:]))
    return done.stdout


def compile_engine(llvm, kind, jobs):
    """The engine as the game uses it, in engine/build/ready-<kind>; answers {name in ready/: file}."""
    build = os.path.join(ENGINE, 'build', 'ready-' + kind)
    game = os.path.join(build, 'no-game')  # CMake wants a game to describe the last step; it is not run here
    os.makedirs(game, exist_ok=True)
    for name in ('table.cpp', 'vu1_table.cpp'):
        open(os.path.join(game, name), 'a').close()
    if not os.path.exists(os.path.join(build, 'build.ninja')):
        flags = '%s -ffp-contract=off "-ffile-prefix-map=%s=engine" "-ffile-prefix-map=%s=llvm"' % (KINDS[kind], slashes(ENGINE), llvm)
        run(['cmake', '-S', '.', '-B', build, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_CXX_COMPILER=%s/bin/clang++.exe' % llvm, '-DCMAKE_CXX_FLAGS=' + flags,
             '-DPS2_FOR_OTHER_PCS=ON', '-DPS2_REQUIRE_SDL2=ON', '-DPS2_GENERATED=' + slashes(game)])
    run(['ninja', 'build.ninja'], build)
    objects = re.findall(r'^(CMakeFiles/ps2run\.dir/host[^:]*\.obj):', run(['ninja', '-t', 'targets', 'all'], build), re.M)
    run(['ninja', '-j%d' % jobs, 'libps2runtime.a', *(['eerecomp.exe', 'vurecomp.exe', 'chdunpack.exe'] if kind == 'any' else []), *objects], build)
    files = {kind + '/libps2runtime.a': 'libps2runtime.a'}
    if kind == 'any':  # the translators and the unpacker run everywhere then
        files.update({name: name for name in ('eerecomp.exe', 'vurecomp.exe', 'chdunpack.exe')})
    for name in objects:
        files['%s/host/%s.obj' % (kind, os.path.basename(name).replace('.cpp.obj', '').replace('.rc.obj', '_icon'))] = name
    return {name: os.path.join(build, path) for name, path in files.items()}


def headers(llvm):
    """The compiler's headers the generated code includes: asked of the compiler, with every header of the engine a unit may name."""
    with tempfile.TemporaryDirectory() as there:
        probe = os.path.join(there, 'probe.cpp')
        open(probe, 'w').write(''.join('#include "ps2/%s"\n' % n for n in ('cpu.hpp', 'fpu.hpp', 'generated.hpp', 'memory.hpp', 'mmi.hpp', 'vu.hpp', 'vu_ops.hpp', 'ee_live_abi.hpp')) +
                               '#include <algorithm>\n#include <array>\n#include <atomic>\n#include <bit>\n#include <cmath>\n#include <cstdint>\n#include <cstdio>\n#include <cstdlib>\n#include <cstring>\n'
                               '#include <immintrin.h>\n#include <utility>\n#include <vector>\n')
        found = set()
        for machine in KINDS.values():
            said = run([llvm + '/bin/clang++.exe', '-DPS2_GPU', '-isystem', 'runtime/include', *([machine] if machine else []), '-std=gnu++20', '-O3', '-M', probe])
            for name in re.split(r'(?<!\\)\s+', said.replace('\\\n', ' ')):
                path = os.path.realpath(name.replace('\\ ', ' ')) if name and not name.endswith(':') else ''
                if path.lower().startswith(os.path.realpath(llvm).lower()):
                    found.add(slashes(os.path.relpath(path, os.path.realpath(llvm))))
    if len(found) < 300:
        sys.exit('only %d headers found: something is wrong' % len(found))
    return sorted(found)


def compile_program(version, folder):
    """The window and starter, with the C# compiler of Windows itself."""
    net = os.path.join(os.environ['WINDIR'], 'Microsoft.NET', 'Framework64', 'v4.0.30319')
    there, out = os.path.join(ROOT, 'program'), os.path.join(folder, NAME + '.exe')
    number = os.path.join(folder, 'version.cs')
    full = '.'.join((version.split('.') + ['0'] * 4)[:4])
    open(number, 'w').write('[assembly: System.Reflection.AssemblyVersion("%s")]\n[assembly: System.Reflection.AssemblyFileVersion("%s")]\n' % (full, full))
    words = [os.path.join(net, 'csc.exe'), '/nologo', '/target:winexe', '/platform:anycpu', '/optimize+', '/codepage:65001', '/out:' + out, '/win32icon:art\\icon.ico', '/win32manifest:app.manifest', '/lib:' + os.path.join(net, 'WPF')]
    words += ['/r:%s.dll' % n for n in ('PresentationFramework', 'PresentationCore', 'WindowsBase', 'System.Xaml', 'System.Windows.Forms', 'System.Core')]
    words += ['/resource:%s,%s' % (n, os.path.basename(n)) for n in ('window.xaml', 'art\\scene.jpg', 'art\\seal.png', 'art\\petal.png')]
    print(run(words + ['Program.cs', 'Window.cs', number], there).strip())
    return out


def main():
    words = [w for w in sys.argv[1:] if not w.startswith('--')]
    if len(words) < 3:
        sys.exit(__doc__)
    version, llvm, python = words[0], slashes(os.path.realpath(words[1])), words[2]
    target = os.path.abspath(words[3] if len(words) > 3 else os.path.join(ROOT, 'SW1-Complete-Edition-%s-Windows-x64.zip' % version))
    known = next((w[8:] for w in sys.argv[1:] if w.startswith('--check=')), None)
    known = checks.Known(known) if known else None
    ready, quick = {}, os.environ.get('SWCE_QUICK')  # SWCE_QUICK=avx2: a trial zip with that engine only, not for others
    for kind in KINDS:
        if quick and kind not in (quick, 'any'):
            continue
        print('the engine for "%s"' % kind, flush=True)
        ready.update(compile_engine(llvm, kind, int(os.environ.get('PS2_JOBS', '4'))))
    third = os.path.join(ENGINE, 'third_party')
    foreign = {'libSDL2.dll.a': 'sdl2/lib/libSDL2.dll.a', 'SDL2.dll': 'sdl2/bin/SDL2.dll', 'libwgpu_native.a': 'wgpu-native/lib/libwgpu_native.a', 'dxcompiler.dll': 'dxc/dxcompiler.dll'}
    foreign.update({name: 'upscaler/' + name for name in ('swce_upscaler.dll', 'nvngx_dlss.dll', 'amd_fidelityfx_loader_dx12.dll', 'amd_fidelityfx_upscaler_dx12.dll')})  # DLSS and FSR

    for path in glob.glob(os.path.join(third, 'shaders', '*.dxil')):  # translated beforehand (runtime/src/gs/gpu/gpu.cpp, keep_shaders)
        foreign['shaders/' + os.path.basename(path)] = 'shaders/' + os.path.basename(path)

    zipped, folder = [], tempfile.mkdtemp()  # every file of the zip: its name there, where it is, and whose it is
    add = lambda name, path, whose: zipped.append((name, path, whose))
    add(NAME + '.exe', compile_program(version, folder), 'compiled')
    for name in ('Read me first.txt', 'LICENSE', 'CREDITS.md', 'recomplauncher.json'):  # the last one is for RecompLauncher: it has to be at the top
        add(name, os.path.join(HERE if name.endswith('.txt') else ROOT, name), 'text')
    for place in ('setup', 'licenses'):
        for at, _, names in os.walk(os.path.join(ROOT, place)):
            for name in names:
                if not name.endswith('.pyc'):
                    add(slashes(os.path.relpath(os.path.join(at, name), ROOT)), os.path.join(at, name), 'text')
    for path in [os.path.join(ENGINE, *n.split('/')) for n in ('LICENSE', 'runtime/src/ipu/NOTICE', 'scripts/disc.py', 'scripts/chd.py', 'scripts/pnach.py')] + sorted(glob.glob(os.path.join(ENGINE, 'runtime', 'include', 'ps2', '*'))):
        add('engine/' + slashes(os.path.relpath(path, ENGINE)), path, 'text')
    for name, path in sorted(ready.items()):
        add('engine/ready/' + name, path, 'compiled')
    for name, path in sorted(foreign.items()):
        add('engine/ready/' + name, os.path.join(third, path), 'foreign')
    tools = 'tools/portable/llvm-mingw/'
    for name in LLVM_FILES + sorted(slashes(os.path.relpath(p, llvm)) for w in LLVM_WILD for p in glob.glob(os.path.join(llvm, w))) + headers(llvm):
        add(tools + name, os.path.join(llvm, name), 'foreign')
    for name in LIBRARIES:
        path = os.path.join(llvm, 'x86_64-w64-mingw32', 'lib', name)
        if os.path.exists(path):
            add(tools + 'x86_64-w64-mingw32/lib/' + name, path, 'foreign')

    bad, digest = 0, hashlib.sha256()
    for name, path, whose in zipped:
        data = open(path, 'rb').read()
        for problem in (known.problems(name, data, compiled=whose == 'compiled') if known and whose != 'foreign' else ()):
            print('%s: %s' % (name, problem))
            bad += 1
        if name.startswith(('engine/', 'setup/', 'tools/')):
            digest.update(name.encode() + hashlib.sha256(data).digest())
    if bad:
        sys.exit('%d problems: nothing was written' % bad)
    os.makedirs(os.path.dirname(target), exist_ok=True)
    with zipfile.ZipFile(target + '.part', 'w', zipfile.ZIP_DEFLATED, compresslevel=1 if quick else 9) as out:
        for name, path, _ in zipped:
            out.writestr(zipfile.ZipInfo(name, (2026, 1, 1, 0, 0, 0)), open(path, 'rb').read(), zipfile.ZIP_DEFLATED, 1 if quick else 9)
        out.writestr('engine/ready/made.txt', '%s %s, engine %s\n' % (NAME, version, digest.hexdigest()[:16]))
        with zipfile.ZipFile(python) as package:
            for entry in package.infolist():
                out.writestr(zipfile.ZipInfo('tools/portable/python/' + entry.filename, entry.date_time), package.read(entry), zipfile.ZIP_DEFLATED, 1 if quick else 9)
        count, whole, longest = len(out.infolist()), sum(e.file_size for e in out.infolist()), max((e.filename for e in out.infolist()), key=len)
    os.replace(target + '.part', target)
    print('%d files, %.0f MB unpacked, longest name %d letters' % (count, whole / 1e6, len(longest)))
    print('%s: %.1f MB, SHA-256 %s%s' % (os.path.basename(target), os.path.getsize(target) / 1e6, hashlib.sha256(open(target, 'rb').read()).hexdigest(), ('' if known else ' (NOT CHECKED)') + (' (QUICK: only for a trial)' if quick else '')))


if __name__ == '__main__':
    sys.stdout.reconfigure(encoding='utf-8', errors='replace')
    main()
