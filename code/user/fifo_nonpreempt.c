#include "sched_test.h"

static void work(int task, int weight)
{
    unsigned int start = gettime_msec();
    for (int phase = 1; phase <= 3; phase++)
    {
        cprintf("[EVENT] phase %d %d\n", task, phase);
        compute(50000000u);
    }
    unsigned int elapsed = gettime_msec() - start;
    cprintf("[EVENT] finish %d elapsed=%u\n", task, elapsed);
    assert(elapsed > 100);
}

int main(void)
{
    run_tasks("fifo_nonpreempt", 3, NULL, work);
    return 0;
}
