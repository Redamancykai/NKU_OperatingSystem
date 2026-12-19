#include <assert.h>
#include <default_sched.h>
#include <proc.h>
#include <stdio.h>
#include "test_lab6.h"

// 只在 SCHED_SELFTEST 构建中运行，使用独立队列，避免修改内核的就绪队列。
void sched_selftest(void)
{
    static struct proc_struct tasks[3];
    struct run_queue queue = {0};
    struct sched_class *policy = &default_sched_class;

    test_lab6_rr_scheduler();
    policy->init(&queue);
    assert(queue.max_time_slice == MAX_TIME_SLICE);
    assert(queue.proc_num == 0 && policy->pick_next(&queue) == NULL);
    int slices[] = {2, -1, MAX_TIME_SLICE + 1};
    for (int i = 0; i < 3; i++)
    {
        tasks[i].state = PROC_RUNNABLE;
        tasks[i].time_slice = slices[i];
        list_init(&tasks[i].run_link);
        policy->enqueue(&queue, &tasks[i]);
        policy->enqueue(&queue, &tasks[i]);
        assert(queue.proc_num == i + 1 && tasks[i].rq == &queue);
        assert(tasks[i].time_slice == (i == 0 ? 2 : MAX_TIME_SLICE));
    }
    policy->dequeue(&queue, &tasks[1]);
    policy->enqueue(&queue, &tasks[1]);
    int order[] = {0, 2, 1};
    for (int i = 0; i < 3; i++)
    {
        struct proc_struct *p = &tasks[order[i]];
        assert(policy->pick_next(&queue) == p);
        assert(policy->pick_next(&queue) == p && queue.proc_num == 3 - i);
        policy->dequeue(&queue, p);
        assert(p->rq == NULL && list_empty(&p->run_link));
    }
    struct proc_struct *p = &tasks[0];
    policy->proc_tick(&queue, p);
    assert(p->time_slice == 1 && !p->need_resched);
    policy->proc_tick(&queue, p);
    assert(p->time_slice == 0 && p->need_resched);
    policy->proc_tick(&queue, p);
    assert(p->time_slice == 0 && p->need_resched);
    queue.max_time_slice = 3;
    policy->init(&queue);
    policy->enqueue(&queue, p);
    assert(p->time_slice == 3);
    policy->dequeue(&queue, p);
    policy->proc_tick(&queue, p);
    assert(p->time_slice == 2 && p->need_resched);
    assert(queue.proc_num == 0 && policy->pick_next(&queue) == NULL);
    cprintf("[RR] queue and ticks PASS\n");

#ifdef USE_SJF
    policy = &sjf_sched_class;
    policy->init(&queue);
    assert(policy->pick_next(&queue) == NULL && queue.proc_num == 0);
    // 未声明长度的任务先到，两个等长任务就绪后仍按入队次序选择。
    uint32_t estimates[] = {0, 3, 3};
    for (int i = 0; i < 3; i++)
    {
        tasks[i].sjf_estimate = estimates[i];
        policy->enqueue(&queue, &tasks[i]);
        policy->enqueue(&queue, &tasks[i]);
        assert(queue.proc_num == i + 1);
    }
    assert(policy->pick_next(&queue) == &tasks[1]);
    policy->dequeue(&queue, &tasks[1]);
    policy->enqueue(&queue, &tasks[1]);
    int sjf_order[] = {2, 1, 0};
    for (int i = 0; i < 3; i++)
    {
        p = &tasks[sjf_order[i]];
        assert(policy->pick_next(&queue) == p && p->rq == &queue);
        policy->dequeue(&queue, p);
        assert(p->rq == NULL && list_empty(&p->run_link));
    }
    for (int request = 0; request <= 1; request++)
    {
        p->time_slice = 1;
        p->need_resched = request;
        policy->proc_tick(&queue, p);
        assert(p->time_slice == 1 && p->need_resched == request);
    }
    assert(queue.proc_num == 0 && policy->pick_next(&queue) == NULL);
    cprintf("[SJF] stable queue and ticks PASS\n");
#endif
}
