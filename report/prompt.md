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

# 功能模块二：Round Robin 调度算法

### 负责人：郑奕杰 2412677

[PROMPT]

**任务**　在 RISC-V uCore Lab 6 中实现默认的 RR 调度类，让不主动让出 CPU 的计算进程也能交替运行。

**操作要求**　在仓库的 `code/` 目录下修改 `kern/schedule/default_sched.c`，将实验标记改为 `//lab6 function2 2412677`。复用模块一的中断分发、调度入口和链表，保留 FIFO 选择开关和原评分用例。用简短中文注释解释剩余时间片和队列归属。

**输出要求**　说明五个接口如何协作，给出编译命令、QEMU 调度现象和 `make grade` 原始输出。若模块三尚未合入，单独运行课程 RR 用例，分别记录两项结果。比较 Lab 5 与 Lab 6 的 `schedule()`，说明沿用旧逻辑的后果。分析 RR 的优缺点和时间片大小的影响，说明如何修改提示词以支持优先级和多核调度。

[RELY]

- `kern/schedule/sched.h` 定义 `struct sched_class`、`struct run_queue` 和 `MAX_TIME_SLICE`（5 个节拍）。`sched_init()` 先于 `proc_init()` 启动。框架负责中断保护、过滤空闲进程和上下文切换。
- `wakeup_proc()` 将唤醒的进程加入队列。`schedule()` 将仍能运行的当前进程重新入队，选择下一个进程，再单独出队。时钟中断经 `sched_class_proc_tick()` 分发，返回用户态前检查 `need_resched`。
- `proc_struct` 的 `run_link`、`rq`、`time_slice` 分别记录链表节点、队列归属和剩余时间片。`list_link` 留给全局进程表。

[GUARANTEE]

在 `kern/schedule/default_sched.c` 中实现并绑定以下接口。默认启动时由 `sched_init()` 选用 `default_sched_class`，核对启动名为 `RR_scheduler`。

```c
static void RR_init(struct run_queue *rq);
static void RR_enqueue(struct run_queue *rq, struct proc_struct *proc);
static void RR_dequeue(struct run_queue *rq, struct proc_struct *proc);
static struct proc_struct *RR_pick_next(struct run_queue *rq);
static void RR_proc_tick(struct run_queue *rq, struct proc_struct *proc);
struct sched_class default_sched_class;
```

[SPECIFICATION]

**Pre-Condition**　待初始化的队列可写，可能全零。首次入队前 `proc->rq == NULL`，`run_link` 已由 `list_init()` 初始化。出队目标属于指定队列。

**Post-Condition**　队列按入队顺序排列，`proc_num` 等于实际节点数，`run_link` 与 `proc->rq` 的归属一致。五个接口的时间和额外空间开销均为 O(1)。

| 接口 | 行为与边界条件 |
|---|---|
| `RR_init` | 初始化空链表，计数归零，`lab6_run_pool` 置空。仅在 `max_time_slice` 非正时采用默认上限。 |
| `RR_enqueue` | 跳过空闲进程和已在本队列中的进程。断言节点独立，用 `list_add_before()` 插到队尾，设置归属并递增计数。仅在剩余时间片非正或超出上限时补足。 |
| `RR_dequeue` | 断言归属正确、节点已链接且计数非零。用 `list_del_init()` 恢复节点自环，清空归属并递减计数。 |
| `RR_pick_next` | 空队列返回 `NULL`，否则用 `list_next()` 和 `le2proc()` 取得队首进程。重复选择不改变队列。 |
| `RR_proc_tick` | 剩余时间片为正时减一，耗尽时设置 `need_resched`。保留已有调度请求，不在回调中切换进程。 |

**功能测试**　启用 `SCHED_SELFTEST`，运行 `test_lab6_rr_scheduler()` 和补充自测，覆盖重复入队、删除中间节点、重新入队及无效时间片。用 `sched_equal.c` 运行五个不主动让出的计算任务。要求首个任务完成前所有任务均已开始，每个任务至少被选中两次。检查子进程退出状态和内存回收。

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

## SJF 实现

### 负责人：郑奕杰 2412677

[PROMPT]

**任务**　在 Lab 6 实现可单独启用的非抢占式短作业优先调度。对同一批固定计算量的任务比较 SJF、FIFO 和 RR，解释长任务先到和短任务先到的差异。

**操作要求**　在仓库的 `code/` 目录下新增 `kern/schedule/default_sched_sjf.c`。复用现有调度类接口和测试负载，为用户程序提供带工作量估计的创建接口。保留普通 `fork()`、FIFO、RR 和 Stride 的语义。禁止按 PID、程序名或预设执行顺序特判。

**输出要求**　提供可复现实验的脚本、原始运行记录、每轮及每组统计。结合结果说明三种算法各自适用的场景，分析估计误差和长任务饥饿的影响。

[RELY]

- `kern/process/proc.c` 在创建子进程时调用 `wakeup_proc()`，此时子进程首次入队。等子进程运行用户代码再设置估计值，就会错过第一次选择。
- `user/sched_test.h` 统一创建、计算和回收子进程。四种 `sched_*.c` 工作负载采用相同的基础循环次数。使用独立 PCB 字段存放估计，不能占用 `lab6_priority`。

[GUARANTEE]

在 `kern/schedule/default_sched.h` 声明调度类，启用 `USE_SJF` 时由 `sched_init()` 选择 `SJF_scheduler`。在调度类中绑定以下五个接口。

```c
static void SJF_init(struct run_queue *rq);
static void SJF_enqueue(struct run_queue *rq, struct proc_struct *proc);
static void SJF_dequeue(struct run_queue *rq, struct proc_struct *proc);
static struct proc_struct *SJF_pick_next(struct run_queue *rq);
static void SJF_proc_tick(struct run_queue *rq, struct proc_struct *proc);
struct sched_class sjf_sched_class;
```

用户库提供 `int fork_with_estimate(uint32_t estimate)`。通过系统调用 254 把估计传给 `do_fork_with_estimate()`，在首次唤醒前写入子进程的 `sjf_estimate`。普通 `fork()` 传入 0，表示长度未知。

[SPECIFICATION]

**Pre-Condition**　估计值表示相对 CPU 工作量。正常入队的进程处于 `PROC_RUNNABLE`，节点独立且无队列归属。所有测试负载均有限。

**Post-Condition**　按预计工作量升序排列，同长按最近一次入队顺序选择。未知长度任务排在所有已知长度任务之后，彼此保持 FIFO 顺序。

| 接口 | 行为与边界条件 |
|---|---|
| `SJF_init` | 初始化空链表，计数归零，清空斜堆。 |
| `SJF_enqueue` | 跳过空闲进程和重复入队。已知长度任务插到第一个更长或长度未知的任务之前，找不到则追加到队尾。未知长度直接入队尾。更新归属和计数，最坏耗时 O(n)。 |
| `SJF_dequeue` | 检查归属和计数，摘除指定节点并恢复自环，清空归属并递减计数。 |
| `SJF_pick_next` | 空队列返回 `NULL`，否则只返回队首进程。选择和出队各耗时 O(1)。 |
| `SJF_proc_tick` | 保留时间片和已有调度请求。短任务晚到不抢占当前任务，等当前任务让出、阻塞或退出后再选择。 |

**功能测试**　用 `user/sjf_order.c` 让运行中的长任务创建短任务，继续计算超过 50 ms 后再主动让出。预期事件顺序为 `long_yield → late_short → long_resume → parent_resume`。另用内核自测检查等长任务重新入队及未知长度任务的排序。

**数据与验收**

1. 在 `code/` 下执行 `python3 -B tools/test_sched.py --policies RR SJF FIFO --runs 3`。复用 FIFO 部分的四组负载，每轮创建五个任务，每个任务执行 3000 万次乘以权重的固定循环。统一编译优化和 QEMU 配置。
2. 核对调度类名、程序名、退出状态和内存回收。按 PID 关联实际运行记录与任务编号。五个任务均已就绪时，混合负载的 SJF 顺序应为 P4、P2、P5、P1、P3，等长负载应保持创建顺序。
3. 开启 `SCHED_STATS`，用内核节拍记录首次入队 A、首次选中 S 和退出调度 C，每节拍 10 ms。响应时间为 S−A，周转时间为 C−A，等待时间为每次出队与对应入队的时间差之和。每轮吞吐量为完成任务数除以从最早入队到最后完成的秒数。
4. 保留 QEMU 原始日志，输出 `tasks.csv` 和 `summary.csv`。按负载比较三种算法的平均响应时间、周转时间、就绪等待时间和吞吐量。
