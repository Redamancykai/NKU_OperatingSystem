#include "sched_test.h"

static void work(int task, int weight)
{
    for (int round = 1; round <= 3; round++)
    {
        cprintf("[EVENT] round %d %d\n", task, round);
        if (round < 3)
        {
            yield();
        }
    }
}

int main(void)
{
    run_tasks("fifo_yield", 3, NULL, work);
    return 0;
}
