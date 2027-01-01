#!/usr/bin/env python3
"""A smoke test of the Linux build: starts the game with a save folder of its own (never the player's), lets it run without
input, and checks its log and pictures.

    deps/venv/bin/python scripts/linux/smoke.py [--seconds 60] [--out build-linux/smoke]

Exit 0: it ran to the time limit on a real GPU without Vulkan failures and drew something. Exit 1: one line per problem. The log
and the pictures stay in --out. A pass does not say that the pictures are right: look at them.
"""
import argparse
import os
import re
import signal
import struct
import subprocess
import sys
import tempfile
import time

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def check_log(text):
    """-> the problems found in a run's log, one sentence each"""
    problems = []
    if re.search(r'using device.*llvmpipe', text):
        problems.append('the processor drew the game (llvmpipe): no Vulkan 1.3 driver for the graphics card')
    report = re.search(r'nvn_vk: (\d+) frames presented, (\d+) not presented .*?(\d+) Vulkan call failures', text)
    if not report:
        problems.append('no Vulkan report in the log: the game stopped early or never started drawing')
    else:
        if int(report[1]) == 0:
            problems.append('no frames were presented')
        if int(report[2]) * 100 > int(report[1]):       # (a few while the window opens or changes size are normal)
            problems.append('%s frames were not presented, %s were' % (report[2], report[1]))
        if int(report[3]):
            problems.append('%s Vulkan calls failed' % report[3])
    if 'still running after' not in text:
        problems.append('the game ended before the time limit')
    return problems


def check_exit(code):
    """-> the problems of an exit code: 0 at the time limit, anything else is a crash or a failed start"""
    return [] if code == 0 else ['the game ended with exit code %d' % code]


def check_picture(bmp):
    """True when an uncompressed 24 or 32 bit BMP has more than one colour"""
    if len(bmp) < 54 or bmp[:2] != b'BM':
        return False
    start, = struct.unpack_from('<I', bmp, 10)
    width, height = struct.unpack_from('<ii', bmp, 18)
    size = struct.unpack_from('<H', bmp, 28)[0] // 8
    row = (width * size + 3) & ~3
    if size not in (3, 4) or width <= 0 or not height or len(bmp) < start + row * abs(height):
        return False
    first = bmp[start:start + 3]
    for y in range(abs(height)):
        line = bmp[start + y * row:start + y * row + width * size]
        if any(line[c::size] != first[c:c + 1] * width for c in range(3)):
            return True
    return False


def run_game(seconds, out, log_path):
    """Runs the game in a process group of its own; ends that group when it goes on 60 s past its limit. -> its exit code, None if it had to"""
    with tempfile.TemporaryDirectory(prefix='tomodachi-smoke-') as userdata, open(log_path, 'wb') as log:
        cmd = [sys.executable, os.path.join(REPO, 'scripts', 'run.py'), '--userdata', userdata, '--seconds', str(seconds)]
        for kv in ('SSBU_SHOT_EVERY=300', 'SSBU_SHOT_DIR=' + out, 'SSBU_VOLUME=0', 'SSBU_ERROR_DIALOG=0'):
            cmd += ['--env', kv]
        p = subprocess.Popen(cmd, stdout=log, stderr=subprocess.STDOUT, start_new_session=True)
        try:
            return p.wait(seconds + 60)
        except subprocess.TimeoutExpired:
            return None
        finally:
            if p.poll() is None:
                os.killpg(p.pid, signal.SIGKILL)
                p.wait()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--seconds', type=int, default=60)
    ap.add_argument('--out', default=os.path.join(REPO, 'build-linux', 'smoke'))
    a = ap.parse_args()
    out = os.path.join(os.path.abspath(a.out), time.strftime('%Y%m%d_%H%M%S'))      # a new folder a run: old pictures cannot pass for new ones
    os.makedirs(out)
    log_path = os.path.join(out, 'run.log')
    code = run_game(a.seconds, out, log_path)
    with open(log_path, errors='replace') as f:
        text = f.read()
    problems = check_log(text)
    if code is None:
        problems.append('the game did not stop at its time limit and was ended')
    else:
        problems += check_exit(code)
    if problems:
        problems.append('last words of the log: ' + ' | '.join([l.strip() for l in text.splitlines() if l.strip()][-3:]))
    good = 0
    for name in sorted(os.listdir(out)):
        if name.endswith('.bmp'):
            with open(os.path.join(out, name), 'rb') as f:
                good += check_picture(f.read())
    if not good:
        problems.append('no picture with anything in it')
    for p in problems:
        print('FAIL: ' + p)
    print('%s: %d good pictures, log and pictures in %s' % ('FAIL' if problems else 'PASS', good, out))
    return 1 if problems else 0


if __name__ == '__main__':
    sys.exit(main())
