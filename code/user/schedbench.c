#include <stdio.h>
#include <ulib.h>

// lab6 challenge1 2413603
#define JOBS 3

static void
run_batch(const unsigned int burst[JOBS])
{
    int pids[JOBS];
    unsigned int epoch = gettime_msec();

    // The parent runs until waitpid blocks, so all jobs are ready at dispatch.
    for (int i = 0; i < JOBS; i++) {
        lab6_setpriority(burst[i]);
        pids[i] = fork();
        assert(pids[i] >= 0);
        if (pids[i] == 0) {
            unsigned int start = gettime_msec();
            while (gettime_msec() - start < burst[i]) {
            }
            unsigned int finish = gettime_msec() - epoch;
            exit((int)((finish << 16) | (start - epoch)));
        }
    }

    unsigned int total_wait = 0, total_turnaround = 0;
    for (int i = 0; i < JOBS; i++) {
        int result;
        assert(waitpid(pids[i], &result) == 0);
        unsigned int start = (unsigned int)result & 0xffff;
        unsigned int finish = (unsigned int)result >> 16;
        cprintf("job %d: burst %u, start %u, finish %u (ms)\n",
                i + 1, burst[i], start, finish);
        total_wait += start;
        total_turnaround += finish;
    }
    cprintf("total wait %u, total turnaround %u (ms)\n",
            total_wait, total_turnaround);
}

int
main(void)
{
    const unsigned int mixed[JOBS] = {120, 30, 60};
    const unsigned int sorted[JOBS] = {30, 60, 120};
    cprintf("schedbench: mixed batch\n");
    run_batch(mixed);
    cprintf("schedbench: shortest-first batch\n");
    run_batch(sorted);
    cprintf("schedbench pass.\n");
    return 0;
}
