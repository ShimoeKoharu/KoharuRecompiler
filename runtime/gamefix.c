/* Places in a game's own code that only work with the console's thread rules, put right here. A place is found by its
 * instructions, not by its address: that fits every version of the game and other games built with the same engine. */
#include <stdio.h>
#include <string.h>
#include "runtime.h"
#include "hostrt.h"

int hook_install(uint64_t addr, void (*repl)(Ctx *, void *), void *user, ImportFn *orig);      /* fighter_sdk\hook_host.c (in nnro.c) */
#define A0 (c->x[0])

/* The start of a background job (Nintendo EPD's "al" engine; Super Mario 3D World, 0x71008cd550 in 1.2.2): it sends the job
 * to the worker thread and only then sets "done" (+24) to 0. On the console both threads share a core and the worker's
 * priority is the lower one, so it cannot run before that. Here it runs at once on another core: a job finished before the
 * 0 was written never counted as done, and the game waited for its save file forever (every second start stayed black).
 * So the 0 is written first. */
static const uint32_t g_job_start_code[14] = {
    0xf81e0ff3, 0xa9017bfd, 0x910043fd, 0xaa0003f3, 0xf9400400, 0xf9400008, 0xf9400d08, 0x320003e1, 0x320003e2, 0xd63f0100,
    0x3900627f, 0xa9417bfd, 0xf84207f3, 0xd65f03c0};
static void job_start(Ctx *c, void *user) {
    (void)user;
    uint64_t job = A0, thread = rd64(job + 8);
    wr8(job + 24, 0);
    __sync_synchronize();
    c->x[0] = thread; c->x[1] = 1; c->x[2] = 1;            /* thread->sendMessage(1, blocking), method table +24 */
    call_indirect(c, rd64(rd64(thread) + 24));
}

void gamefix_install(void) {
    const uint32_t *code = (const uint32_t *)(uintptr_t)GUEST_BASE;
    size_t n = (size_t)(g_main.text_size / 4), want = sizeof g_job_start_code / 4;
    for (size_t i = 0; i + want <= n; i++) {
        if (code[i] != g_job_start_code[0] || memcmp(code + i, g_job_start_code, sizeof g_job_start_code)) continue;
        uint64_t at = GUEST_BASE + i * 4;
        static ImportFn orig;
        printf("gamefix: start of a background job at %llx: %s\n", (unsigned long long)at, hook_install(at, job_start, NULL, &orig) ? "put right" : "NOT put right");
    }
}
