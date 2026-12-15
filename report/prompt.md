# 功能模块一：调度器框架准备、代码更新与理解

### 负责人：黄泽恺 2411268

### 任务一：更新进程控制块初始化

[PROMPT]

**任务**　在 RISC-V uCore Lab6 的 `alloc_proc()` 中初始化 PCB 的六个调度字段，使新进程能安全地加入 RR 或 Stride 运行队列。

**操作要求**　在 WSL 的 `/home/zekai/projects/OS_labs/code` 下，直接修改 `kern/process/proc.c` 中 `//lab6 function1-1` 标记对应的函数。保留实验标记、前序初始化和错误处理，只在整体清零后、成功返回前补充代码及简短中文注释。

**输出要求**　展示新增代码，说明六个字段的初值及理由，执行 `make` 并报告结果。

[RELY]

- `kern/process/proc.h` 定义 `struct proc_struct`。`rq` 是运行队列指针，`run_link` 和 `lab6_run_pool` 分别是 PCB 内嵌的链表节点和斜堆节点。
- `libs/list.h` 提供 `list_init()`，`libs/skew_heap.h` 提供 `skew_heap_init()`。整体清零无法建立链表自引用关系。
- `proc_init()` 用该函数创建 `idleproc`。`do_fork()` 在完成子进程登记后才调用 `wakeup_proc()`，首次入队由调度器分配时间片。

[GUARANTEE]

仅更新 `static struct proc_struct *alloc_proc(void);`，沿用现有接口和 PCB 存储空间。

[SPECIFICATION]

**Pre-Condition**　`kmalloc()` 可用，`boot_pgdir_pa` 有效。调用时 `current` 可能为空。

**Post-Condition**　分配失败时直接返回 `NULL`。成功时返回尚未入队的 PCB，并满足以下条件。

- 保留 `PROC_UNINIT`、`pid = -1`、`pgdir = boot_pgdir_pa` 以及 `list_link`、`hash_link` 的原有初始化。
- `rq = NULL`，`time_slice = 0`。用 `list_init()` 使 `run_link` 的前驱和后继均指向自身。
- 用 `skew_heap_init()` 将 `lab6_run_pool` 的左右孩子和父指针置空。`lab6_stride = 0`，`lab6_priority = 1`，保证步长计算的默认除数有效。

**Requirements**　不依赖父进程，不提前分配 PID、唤醒进程或修改运行队列。新增操作耗时和额外空间均为 O(1)。

### 任务二：更新时钟中断处理

[PROMPT]

**任务**　将 Lab6 的 Supervisor 时钟中断接入统一调度框架，让当前调度类负责时间片和重新调度请求。

**操作要求**　在 WSL 的 `/home/zekai/projects/OS_labs/code` 下，直接修改 `kern/trap/trap.c` 中 `//lab6 function1-2` 对应的 `IRQ_S_TIMER` 分支。保留标记、中断原因解析和其他分支，为节拍传递添加简短中文注释。

**输出要求**　展示修改后的分支，解释节拍传递与进程切换的时机，执行 `make` 并报告结果。

[RELY]

- `kern/driver/clock.h` 声明 `clock_set_next_event()` 和 `extern volatile size_t ticks`。`trap.c` 中 `TICK_NUM` 为 100，`print_ticks()` 在 `DEBUG_GRADE` 下可能终止测试。
- `kern/schedule/sched.c` 的 `sched_class_proc_tick(struct proc_struct *proc)` 将普通进程的节拍交给 `sched_class->proc_tick(rq, proc)`，并处理空闲进程和调度类尚未接入的情况。
- `trap()` 在返回用户态前检查 `need_resched`，必要时调用 `schedule()`。

[GUARANTEE]

仅更新 `void interrupt_handler(struct trapframe *tf);` 中的 Supervisor 时钟中断处理逻辑。

[SPECIFICATION]

**Pre-Condition**　`tf` 指向有效中断现场，时钟设备已初始化。`current` 可以是普通进程、空闲进程或 `NULL`。

**Post-Condition**　每次收到 `IRQ_S_TIMER`，按以下顺序处理。

1. 调用 `clock_set_next_event()` 安排下一次中断，将 `ticks` 增加一次。
2. 若 `current != NULL`，无论中断来自用户态还是内核态，均调用一次 `sched_class_proc_tick(current)`。空指针时仅跳过该调用。
3. 若更新后的 `ticks` 是 `TICK_NUM` 的整数倍，调用 `print_ticks()`，随后按原流程退出分支。

**Requirements**　移除原有的 `!trap_in_kernel(tf)` 限制和直接设置 `need_resched` 的语句。中断分支不修改时间片或队列，不直接调用具体算法和进程切换函数。新增分发操作的时间和空间开销均为 O(1)。

# 扩展练习 Challenge 1：实现其他基本调度算法

## FIFO 实现

### 负责人：黄泽恺 2411268

[PROMPT]

**任务**　在 RISC-V uCore Lab6 中实现非抢占式 FIFO（FCFS）调度器，验证就绪顺序、主动让出、阻塞唤醒和非抢占行为。设计可供 RR、Stride 和 SJF 复用的性能测试，定量分析任务顺序的影响。

**操作要求**　在 WSL 的 `/home/zekai/projects/OS_labs/code` 下直接修改工程。复用调度框架和 PCB 内嵌节点，保留其他调度模块、实验标记及评分脚本。为关键队列操作和统计方法添加简短中文注释。

**输出要求**　列出文件改动，展示调度类和五个接口的核心代码。用 `make` 编译并在 QEMU 中逐项验证，提交实际命令、事件日志、统计表和问题修复记录。若 RR 或 Stride 尚未接入，说明 `make grade` 的依赖和 FIFO 独立测试范围。

[RELY]

- `kern/schedule/sched.h` 定义 `struct sched_class` 和 `struct run_queue`。FIFO 使用 `run_list` 和 `proc_num`，保留框架设置的 `max_time_slice`。
- `kern/process/proc.h` 中 `run_link` 是就绪队列节点，`rq` 记录归属。`list_link` 和 `hash_link` 分别用于全局进程链表和哈希表。
- `libs/list.h` 提供 `list_init`、`list_add_before`、`list_del_init`、`list_empty` 和 `list_next`。用 `le2proc(le, run_link)` 取得 PCB。
- `wakeup_proc()` 负责唤醒入队。`schedule()` 将仍可运行的当前进程重新入队，选择并移除下一进程，队列为空时运行 `idleproc`。框架负责中断保护和上下文切换。
- `do_yield()` 设置 `need_resched`。`sched_class_proc_tick()` 将普通进程的时钟节拍转给调度类。
- `user/libs/ulib.h` 提供 `fork()`、`yield()`、`waitpid()`、`exit()`、`getpid()` 和 `gettime_msec()`。时钟分辨率为 10 ms，默认 RR 时间片为 5 个节拍。

[GUARANTEE]

在 `kern/schedule/default_sched_fifo.c` 中实现并绑定以下接口。

```c
static void FIFO_init(struct run_queue *rq);
static void FIFO_enqueue(struct run_queue *rq, struct proc_struct *proc);
static void FIFO_dequeue(struct run_queue *rq, struct proc_struct *proc);
static struct proc_struct *FIFO_pick_next(struct run_queue *rq);
static void FIFO_proc_tick(struct run_queue *rq, struct proc_struct *proc);
struct sched_class fifo_sched_class;
```

在 `kern/schedule/default_sched.h` 声明调度类，在 `sched.c` 的 `sched_init()` 中提供可切换的 FIFO 入口。启动时核对 `FIFO_scheduler` 和实际用户程序名称，避免误用 Lab5 兼容路径。

在 `user/` 下创建下列八个测试程序。可将公共负载和采集逻辑提取到测试头文件，用宿主机脚本校验日志和统计数据。

[SPECIFICATION]

**Pre-Condition**　队列指针有效。正常入队的进程处于 `PROC_RUNNABLE`，`rq` 为空且 `run_link` 独立。正常出队的进程属于目标队列。

**Post-Condition**　队列顺序与最近一次入队顺序一致，`proc_num` 始终等于实际节点数。各接口均使用 O(1) 时间和额外空间。

| 接口 | 行为与边界条件 |
|---|---|
| `FIFO_init` | 初始化空链表，`proc_num` 清零，`lab6_run_pool` 置空。 |
| `FIFO_enqueue` | 在哨兵前插入队尾，设置 `proc->rq` 并递增计数。检查重复入队、非法状态和空闲进程。 |
| `FIFO_dequeue` | 检查归属及非零计数，用 `list_del_init()` 删除指定节点，清空归属并递减计数，保持其余节点顺序。 |
| `FIFO_pick_next` | 空队列返回 `NULL`，否则只返回队首 PCB。重复选择不改变队列，出队由框架完成。 |
| `FIFO_proc_tick` | 保持时间片及已有调度请求。当前进程持续运行至主动让出、阻塞或退出。 |

**功能测试**　使用独立、可关闭的内核自测覆盖空队列、单节点、重复选择、删除中间节点、重新入队、计数归零及节拍前后调度标志。用户态按实际执行事件验证顺序。

| 文件 | 负载及预期结果 |
|---|---|
| `fifo_basic.c` | 依次创建 5 个计算任务，记录编号、PID 和起止事件，按入队顺序依次完成。 |
| `fifo_yield.c` | 3 个进程各运行 3 轮，轮间调用 `yield()`。父进程阻塞后，每轮顺序均为 P1、P2、P3。 |
| `fifo_nonpreempt.c` | 至少 3 个任务各运行明显超过 50 ms，输出阶段标记。单个任务完成前，其他子进程的事件不得插入。 |
| `fifo_wait.c` | 父进程等待第一个子进程。该子进程退出后，已就绪的第二个子进程应先于被唤醒的父进程运行。 |

**性能测试**　每组创建 5 个子进程，计算量为统一基础迭代次数乘以权重。防止编译器消除计算，使最短任务也经历多个节拍。计时期间减少串口输出。

| 文件 | P1–P5 权重 | 观察目标 |
|---|---|---|
| `sched_equal.c` | 4、4、4、4、4 | 等长任务的响应、周转和吞吐量 |
| `sched_longfirst.c` | 10、1、1、1、1 | 长任务引起的护航效应 |
| `sched_shortfirst.c` | 1、1、1、1、10 | 总工作量相同时，到达顺序对等待时间的影响 |
| `sched_mixed.c` | 6、2、8、1、4 | 不同长度任务的综合表现 |

**数据与验收**

1. 检查 `fork()` 和 `waitpid()` 返回值，部分创建失败时回收已创建的子进程。所有任务有限执行，避免等待其他进程运行的忙等屏障。
2. 每组独立运行至少 3 次。跨算法比较时统一任务顺序、工作量、编译参数和 QEMU 配置，仅在 FIFO 下检查专属顺序。
3. 按场景、轮次、任务编号和 PID 汇总权重、退出状态、到达时刻 A、首次执行时刻 S 和完成时刻 C。统一时间基准，注明 `fork()` 前采样的 A 是近似值。
4. 父子进程地址空间独立，通过事件日志汇总数据。不能用回收顺序推断执行顺序，也不能用固定截止时间代替固定计算量。
5. 响应时间为 S−A，周转时间为 C−A，等待时间为周转时间减去实际 CPU 服务时间和阻塞时间。仅在无阻塞、无让出的非抢占 FIFO 负载下用响应时间估算等待时间。
6. 总完成时间为 max(C)−min(A)，吞吐量为完成任务数除以总秒数。保留原始日志，按任务、轮次及场景输出明细和均值，单位为 ms 和 tasks/s。注明估算项及无法测量的指标。
