#include "sched_test.h"

int main(void)
{
    const int weights[] = {10, 1, 1, 1, 1};
    run_tasks("sched_longfirst", 5, weights, benchmark);
    return 0;
}
