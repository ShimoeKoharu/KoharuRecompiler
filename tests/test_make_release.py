"""make_release.py's reading of lld's map (the check that only the runtime's own objects are in the Windows exe).
python tests/test_make_release.py"""
import os
import stat
import sys
import tempfile

sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'scripts'))
import make_release  # noqa: E402

HEAD = 'Address  Size     Align Out     In      Symbol\n00001000 00299570  4096 .text\n'


def section(owner):
    return '00001000 0000032f    16         %s:(.text$x)\n' % owner


def main():
    if os.name == 'nt':
        print('OK (Linux only)')
        return
    with tempfile.TemporaryDirectory() as d:
        llvm = os.path.join(d, 'llvm')
        lib = os.path.join(llvm, 'x86_64-w64-mingw32', 'lib')
        os.makedirs(lib), os.makedirs(os.path.join(llvm, 'bin'))
        open(os.path.join(lib, 'libc++.a'), 'w').close()
        ar = os.path.join(llvm, 'bin', 'llvm-ar')
        with open(ar, 'w') as f:
            f.write('#!/bin/sh\necho chrono.cpp.obj\n')
        os.chmod(ar, os.stat(ar).st_mode | stat.S_IXUSR)
        mp = os.path.join(d, 'x.map')
        with open(mp, 'w') as f:
            f.write(HEAD + section(os.path.join(lib, 'crt2.o')) + section('/w/obj/boot.obj') + section('/w/obj/c_0001.obj') + section('chrono.cpp.obj') +
                    section('c_0002.obj') + '00001000 00000000     0                 std::__1::chrono::now()\n')
        objs, libs = make_release.map_owners_lld(mp, llvm)
        # the game's objects stay visible, with a path or without one; the library's and the C start-up's do not
        assert objs == {'boot.obj', 'c_0001.obj', 'c_0002.obj'}, objs
        assert libs == ['crt2.o', 'libc++.a'], libs
    print('OK')


if __name__ == '__main__':
    main()
