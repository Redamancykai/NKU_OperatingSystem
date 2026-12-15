#include "sched_test.h"

int main(void)
{
    const int weights[] = {4, 4, 4, 4, 4};
    run_tasks("sched_equal", 5, weights, benchmark);
    return 0;
}
