#include <assert.h>
#include <default_sched.h>
#include <proc.h>
#ifdef FIFO_SELFTEST
#include <stdio.h>
#endif

static void FIFO_init(struct run_queue *rq)
{
    list_init(&rq->run_list);
    rq->proc_num = 0;
    rq->lab6_run_pool = NULL;
}

static void FIFO_enqueue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(proc != idleproc && proc->state == PROC_RUNNABLE);
    assert(proc->rq == NULL && list_empty(&proc->run_link));

    // 在哨兵之前插入，即追加到队尾。
    list_add_before(&rq->run_list, &proc->run_link);
    proc->rq = rq;
    rq->proc_num++;
}

static void FIFO_dequeue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(proc->rq == rq && rq->proc_num > 0);
    assert(!list_empty(&proc->run_link));

    list_del_init(&proc->run_link);
    proc->rq = NULL;
    rq->proc_num--;
}

static struct proc_struct *FIFO_pick_next(struct run_queue *rq)
{
    // 只查看队首，随后由 schedule() 统一出队。
    if (list_empty(&rq->run_list))
    {
        return NULL;
    }
    return le2proc(list_next(&rq->run_list), run_link);
}

static void FIFO_proc_tick(struct run_queue *rq, struct proc_struct *proc)
{
    // FIFO 不按时间片抢占，也不清除主动让出等已有调度请求。
}

struct sched_class fifo_sched_class = {
    .name = "FIFO_scheduler",
    .init = FIFO_init,
    .enqueue = FIFO_enqueue,
    .dequeue = FIFO_dequeue,
    .pick_next = FIFO_pick_next,
    .proc_tick = FIFO_proc_tick,
};

#ifdef FIFO_SELFTEST
void fifo_selftest(void)
{
    // 使用独立队列和静态模拟进程，避免占用过多内核栈。
    struct run_queue queue = {.max_time_slice = MAX_TIME_SLICE};
    static struct proc_struct tasks[3];
    FIFO_init(&queue);
    assert(queue.proc_num == 0 && FIFO_pick_next(&queue) == NULL);
    assert(queue.max_time_slice == MAX_TIME_SLICE && queue.lab6_run_pool == NULL);
    for (int i = 0; i < 3; i++)
    {
        tasks[i].state = PROC_RUNNABLE;
        list_init(&tasks[i].run_link);
        FIFO_enqueue(&queue, &tasks[i]);
        assert(queue.proc_num == i + 1 && tasks[i].rq == &queue);
        assert(FIFO_pick_next(&queue) == &tasks[0]);
    }
    FIFO_dequeue(&queue, &tasks[1]);
    assert(queue.proc_num == 2 && tasks[1].rq == NULL);
    assert(list_empty(&tasks[1].run_link));
    FIFO_enqueue(&queue, &tasks[1]);
    int order[] = {0, 2, 1};
    for (int i = 0; i < 3; i++)
    {
        struct proc_struct *next = &tasks[order[i]];
        assert(FIFO_pick_next(&queue) == next);
        assert(FIFO_pick_next(&queue) == next && queue.proc_num == 3 - i);
        FIFO_dequeue(&queue, next);
        assert(next->rq == NULL && list_empty(&next->run_link));
    }
    assert(queue.proc_num == 0 && FIFO_pick_next(&queue) == NULL);
    tasks[0].time_slice = 1;
    for (int request = 0; request <= 1; request++)
    {
        tasks[0].need_resched = request;
        FIFO_proc_tick(&queue, &tasks[0]);
        assert(tasks[0].need_resched == request && tasks[0].time_slice == 1);
    }
    cprintf("[FIFO] queue selftest PASS\n");
}
#endif
