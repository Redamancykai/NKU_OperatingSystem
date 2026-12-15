#include <list.h>
#include <sync.h>
#include <proc.h>
#include <sched.h>
#include <stdio.h>
#include <assert.h>
#include <default_sched.h>

// Use the Lab 5 process list until the RR module defines its class.
#pragma weak default_sched_class

// the list of timer
static list_entry_t timer_list;

static struct sched_class *sched_class;

static struct run_queue *rq;

static inline void
sched_class_enqueue(struct proc_struct *proc)
{
    if (sched_class != NULL && proc != idleproc)
    {
        sched_class->enqueue(rq, proc);
    }
}

static inline void
sched_class_dequeue(struct proc_struct *proc)
{
    sched_class->dequeue(rq, proc);
}

static inline struct proc_struct *
sched_class_pick_next(void)
{
    return sched_class->pick_next(rq);
}

void sched_class_proc_tick(struct proc_struct *proc)
{
    if (sched_class != NULL && proc != idleproc)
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

#ifdef USE_FIFO
    sched_class = &fifo_sched_class;
#ifdef FIFO_SELFTEST
    fifo_selftest();
#endif
#else
    sched_class = &default_sched_class;
#endif

    if (sched_class == NULL)
    {
        cprintf("sched class: lab5 process list\n");
        return;
    }

    rq = &__rq;
    rq->max_time_slice = MAX_TIME_SLICE;
    sched_class->init(rq);

    cprintf("sched class: %s\n", sched_class->name);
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
            if (sched_class != NULL && proc != current)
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
//lab4 请补充你在lab4中的代码
//LAB4 function3 2412677
static struct proc_struct *
lab5_pick_next(void)
{
    list_entry_t *start = (current == idleproc) ? &proc_list : &current->list_link;
    list_entry_t *entry = start;
    struct proc_struct *next = idleproc;

    do {
        entry = list_next(entry);
        if (entry != &proc_list) {
            struct proc_struct *proc = le2proc(entry, list_link);
            if (proc->state == PROC_RUNNABLE) {
                next = proc;
                break;
            }
        }
    } while (entry != start);

    return next;
}

void
schedule(void) {
    bool intr_flag;
    local_intr_save(intr_flag);
    current->need_resched = 0;

    struct proc_struct *next;
    if (sched_class == NULL) {
        next = lab5_pick_next();
    } else {
        if (current->state == PROC_RUNNABLE) {
            sched_class_enqueue(current);
        }
        next = sched_class_pick_next();
        if (next != NULL) {
            sched_class_dequeue(next);
        } else {
            next = idleproc;
        }
    }

    next->runs++;
    if (next != current) {
        proc_run(next);
    }
    local_intr_restore(intr_flag);
}
