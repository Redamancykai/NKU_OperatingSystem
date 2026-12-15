#include "sched_test.h"

int main(void)
{
    int first = fork();
    assert(first >= 0);
    if (first == 0)
    {
        cprintf("[EVENT] first_exit\n");
        exit(0);
    }
    int second = fork();
    if (second < 0)
    {
        reap(first);
        panic("second fork failed");
    }
    if (second == 0)
    {
        cprintf("[EVENT] second_run\n");
        exit(0);
    }
    // 第一个子进程唤醒父进程时，第二个子进程已在队列中。
    cprintf("[EVENT] parent_wait\n");
    reap(first);
    cprintf("[EVENT] parent_resume\n");
    reap(second);
    cprintf("[DONE] case=fifo_wait\n");
    return 0;
}
