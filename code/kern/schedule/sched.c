#include <list.h>
#include <sync.h>
#include <proc.h>
#include <sched.h>
#include <stdio.h>
#include <assert.h>
#include <default_sched.h>
#ifdef SCHED_STATS
#include <clock.h>
#endif

// the list of timer
static list_entry_t timer_list;

static struct sched_class *sched_class;

static struct run_queue *rq;

static inline void
sched_class_enqueue(struct proc_struct *proc)
{
    if (proc != idleproc)
    {
        sched_class->enqueue(rq, proc);
#ifdef SCHED_STATS
        proc->ready_since = ticks;
        if (proc->runs == 0)
        {
            proc->arrival_tick = proc->ready_since;
        }
#endif
    }
}

static inline void
sched_class_dequeue(struct proc_struct *proc)
{
    sched_class->dequeue(rq, proc);
#ifdef SCHED_STATS
    // 只累计就绪队列中的停留时间，阻塞和执行期间均不计入。
    uint32_t now = ticks;
    proc->wait_ticks += now - proc->ready_since;
    if (proc->runs == 0)
    {
        proc->first_tick = now;
    }
#endif
}

static inline struct proc_struct *
sched_class_pick_next(void)
{
    return sched_class->pick_next(rq);
}

void sched_class_proc_tick(struct proc_struct *proc)
{
    if (proc != idleproc)
    {
        sched_class->proc_tick(rq, proc);
    }
    else
    {
        proc->need_resched = 1;
    }
}

static struct run_queue __rq;

void sched_init(void)
{
    list_init(&timer_list);

#if defined(USE_FIFO) + defined(USE_SJF) + defined(USE_STRIDE) > 1
#error "Choose only one scheduler"
#elif defined(USE_SJF)
    sched_class = &sjf_sched_class;
#elif defined(USE_STRIDE)
    sched_class = &stride_sched_class;
#elif defined(USE_FIFO)
    sched_class = &fifo_sched_class;
#ifdef FIFO_SELFTEST
    fifo_selftest();
#endif
#else
    sched_class = &default_sched_class;
#endif

    rq = &__rq;
    rq->max_time_slice = MAX_TIME_SLICE;
    sched_class->init(rq);

    cprintf("sched class: %s\n", sched_class->name);
#ifdef SCHED_SELFTEST
    sched_selftest();
#endif
}

void wakeup_proc(struct proc_struct *proc)
{
    assert(proc->state != PROC_ZOMBIE);
    bool intr_flag;
    local_intr_save(intr_flag);
    {
        if (proc->state != PROC_RUNNABLE)
        {
            proc->state = PROC_RUNNABLE;
            proc->wait_state = 0;
            if (proc != current)
            {
                sched_class_enqueue(proc);
            }
        }
        else
        {
            warn("wakeup runnable process.\n");
        }
    }
    local_intr_restore(intr_flag);
}

//lab4 请补充你在lab4中的代码
//LAB4 function3 2412677
void
schedule(void) {
    bool intr_flag;
    local_intr_save(intr_flag);
    current->need_resched = 0;

#ifdef SCHED_STATS
    if (current->state == PROC_ZOMBIE && current->sjf_estimate != 0) {
        // 每个测量任务只在退出调度时打印一次，避开用户态逐字符输出交错。
        cprintf("[STAT] pid=%d weight=%u arrival=%u start=%u finish=%u wait=%u runs=%d\n",
                current->pid, current->sjf_estimate, current->arrival_tick,
                current->first_tick, (uint32_t)ticks, current->wait_ticks, current->runs);
    }
#endif
    if (current->state == PROC_RUNNABLE) {
        sched_class_enqueue(current);
    }
    struct proc_struct *next = sched_class_pick_next();
    if (next != NULL) {
        sched_class_dequeue(next);
    } else {
        next = idleproc;
    }

    next->runs++;
    if (next != current) {
        proc_run(next);
    }
    local_intr_restore(intr_flag);
}
