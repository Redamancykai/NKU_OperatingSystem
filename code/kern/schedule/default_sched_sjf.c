#include <assert.h>
#include <default_sched.h>
#include <proc.h>

// Challenge 1 SJF 2412677
static void SJF_init(struct run_queue *rq)
{
    list_init(&rq->run_list);
    rq->proc_num = 0;
    rq->lab6_run_pool = NULL;
}

static void SJF_enqueue(struct run_queue *rq, struct proc_struct *proc)
{
    if (proc == idleproc || proc->rq == rq)
    {
        return;
    }
    assert(proc->state == PROC_RUNNABLE);
    assert(proc->rq == NULL && list_empty(&proc->run_link));

    // 找到第一个更长或长度未知的任务。同长时跳过先到者，未知长度追加到队尾。
    list_entry_t *pos = &rq->run_list;
    if (proc->sjf_estimate != 0)
    {
        for (pos = list_next(pos); pos != &rq->run_list; pos = list_next(pos))
        {
            struct proc_struct *other = le2proc(pos, run_link);
            if (other->sjf_estimate == 0 || other->sjf_estimate > proc->sjf_estimate)
            {
                break;
            }
        }
    }
    list_add_before(pos, &proc->run_link);
    proc->rq = rq;
    rq->proc_num++;
}

static void SJF_dequeue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(proc->rq == rq && rq->proc_num > 0);
    assert(!list_empty(&proc->run_link));
    list_del_init(&proc->run_link);
    proc->rq = NULL;
    rq->proc_num--;
}

static struct proc_struct *SJF_pick_next(struct run_queue *rq)
{
    if (list_empty(&rq->run_list))
    {
        return NULL;
    }
    return le2proc(list_next(&rq->run_list), run_link);
}

static void SJF_proc_tick(struct run_queue *rq, struct proc_struct *proc)
{
    // 非抢占式 SJF 只在让出、阻塞或退出后重选，不覆盖已有调度请求。
}

struct sched_class sjf_sched_class = {
    .name = "SJF_scheduler",
    .init = SJF_init,
    .enqueue = SJF_enqueue,
    .dequeue = SJF_dequeue,
    .pick_next = SJF_pick_next,
    .proc_tick = SJF_proc_tick,
};
