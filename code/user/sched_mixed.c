#include "sched_test.h"

int main(void)
{
    const int weights[] = {6, 2, 8, 1, 4};
    run_tasks("sched_mixed", 5, weights, benchmark);
    return 0;
}
