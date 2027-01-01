"""The speed of the games: a game gets the present interval it asks for (Miitopia moves by a fixed step per frame: shown twice as often it ran
twice as fast, 2027-01-01). Only Tomodachi Life, which counts the refreshes, may be shown more often. Compiles display.c's own functions."""
import re, shutil, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
cc = shutil.which("cc") or shutil.which("clang") or shutil.which("gcc")
if not cc:
    print("SKIPPED: no C compiler"); sys.exit(0)
src = (ROOT / "runtime/display.c").read_text(encoding="utf-8")
body = "".join(re.search(r"^%s\(.*?^}\n" % re.escape(h), src, re.M | re.S).group(0) if multi else re.search(r"^%s\(.*\n" % re.escape(h), src, re.M).group(0)
               for h, multi in (("int display_rate_choice", False), ("void display_set_interval", True)))
main = r"""
#include <stdio.h>
#include <stdlib.h>
typedef int LONG;
struct { unsigned long long text_size; } g_main;
static LONG g_adapt, g_interval; static int g_rate_ctl, rate;
static int gfx_frame_rate(void) { return rate; }
#define InterlockedExchange(p, v) (*(p) = (v))
%s
int main(void) {
    static const struct { unsigned long long size; int rate, ctl, ask, want; } t[] = {
        {0x1234560, 60, 0, 2, 2}, {0x1234560, 60, 0, 1, 1}, {0x1234560, 30, 0, 2, 2}, {0x1234560, 0, 0, 3, 3},      /* any other game: as asked */
        {0x2323df8, 60, 0, 2, 2},                                                                                /* Super Mario RPG */
        {0x256d250, 60, 0, 2, 1}, {0x256d250, 30, 0, 2, 2}, {0x25ce6a0, 60, 0, 2, 1}, {0x256d250, 60, 1, 2, 2},  /* Tomodachi Life, without and with its own controller */
    };
    int bad = 0;
    for (unsigned i = 0; i < sizeof t / sizeof *t; i++) {
        g_main.text_size = t[i].size; rate = t[i].rate; g_rate_ctl = t[i].ctl; display_set_interval(t[i].ask);
        if (g_interval != t[i].want) { bad++; printf("case %%u: %%d, not %%d\n", i, g_interval, t[i].want); }
    }
    return bad;
}
""" % body
with tempfile.TemporaryDirectory() as d:
    (Path(d) / "t.c").write_text(main)
    subprocess.run([cc, "-o", d + "/t", d + "/t.c"], check=True)
    r = subprocess.run([d + "/t"], capture_output=True, text=True, env={})
    bad = [l for l in r.stdout.splitlines() if l.startswith("case")]
    print("\n".join(bad) or "ok"); sys.exit(1 if r.returncode else 0)
