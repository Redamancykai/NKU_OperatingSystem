#include "sched_test.h"

int main(void)
{
    // 父进程阻塞后，长任务在运行中创建短任务。时钟不应中途切走它。
    int first = fork_with_estimate(8);
    assert(first >= 0);
    if (first == 0)
    {
        int late = fork_with_estimate(1);
        assert(late >= 0);
        if (late == 0)
        {
            cprintf("[EVENT] late_short\n");
            exit(0);
        }
        unsigned int start = gettime_msec();
        compute(100000000u);
        assert(gettime_msec() - start > 50);
        cprintf("[EVENT] long_yield\n");
        yield();
        cprintf("[EVENT] long_resume\n");
        reap(late);
        exit(0);
    }
    reap(first);
    cprintf("[EVENT] parent_resume\n");
    cprintf("[DONE] case=sjf_order\n");
    return 0;
}
