#ifndef __KERN_SCHEDULE_SCHED_RR_H__
#define __KERN_SCHEDULE_SCHED_RR_H__

#include <sched.h>

extern struct sched_class default_sched_class;
extern struct sched_class stride_sched_class;
extern struct sched_class fifo_sched_class;
#ifdef FIFO_SELFTEST
void fifo_selftest(void);
#endif

#endif /* !__KERN_SCHEDULE_SCHED_RR_H__ */

