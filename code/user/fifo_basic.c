#include "sched_test.h"

static void work(int task, int weight)
{
    cprintf("[EVENT] start %d pid=%d\n", task, getpid());
    compute(1000000u);
    cprintf("[EVENT] end %d pid=%d\n", task, getpid());
}

int main(void)
{
    run_tasks("fifo_basic", 5, NULL, work);
    return 0;
}
