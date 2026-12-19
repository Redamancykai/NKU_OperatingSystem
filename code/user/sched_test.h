#ifndef USER_SCHED_TEST_H
#define USER_SCHED_TEST_H

#include <stdio.h>
#include <ulib.h>

// 固定迭代次数，volatile 防止编译器消除计算。
static void compute(unsigned int iterations)
{
    volatile unsigned int value = 1;
    for (unsigned int i = 0; i < iterations; i++)
    {
        value = value * 1664525u + 1013904223u;
    }
}

static void reap(int pid)
{
    int status;
    assert(waitpid(pid, &status) == 0);
    assert(status == 0);
}

static void run_tasks(const char *name, int count, const int *weights,
                      void (*work)(int, int))
{
    int pids[5];
    unsigned int arrivals[5];
    assert(count > 0 && count <= 5);
    cprintf("[TEST] case=%s\n", name);
    for (int i = 0; i < count; i++)
    {
        // fork 前采样近似到达时刻，统一使用系统启动后的毫秒数。
        arrivals[i] = gettime_msec();
        int pid = weights ? fork_with_estimate(weights[i]) : fork();
        if (pid == 0)
        {
            work(i + 1, weights ? weights[i] : 1);
            exit(0);
        }
        if (pid < 0)
        {
            // 所有任务均有界，等待已创建的子进程正常结束。
            for (int j = 0; j < i; j++)
            {
                reap(pids[j]);
            }
            panic("fork failed: %d", pid);
        }
        pids[i] = pid;
    }
    for (int i = 0; i < count; i++)
    {
        reap(pids[i]);
    }
    // 全部回收后集中输出，避免干扰尚未完成的计算任务。
    for (int i = 0; i < count; i++)
    {
        cprintf("[TASK] task=%d pid=%d weight=%d arrival=%u status=0\n",
                i + 1, pids[i], weights ? weights[i] : 1, arrivals[i]);
    }
    cprintf("[DONE] case=%s\n", name);
}

static void benchmark(int task, int weight)
{
#ifndef SCHED_STATS
    unsigned int start = gettime_msec();
#endif
    compute(30000000u * weight);
#ifndef SCHED_STATS
    unsigned int finish = gettime_msec();
    cprintf("[TIME] task=%d pid=%d start=%u finish=%u\n",
            task, getpid(), start, finish);
#endif
}

#endif
