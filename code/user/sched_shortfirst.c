#include "sched_test.h"

int main(void)
{
    const int weights[] = {1, 1, 1, 1, 10};
    run_tasks("sched_shortfirst", 5, weights, benchmark);
    return 0;
}
