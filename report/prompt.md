# 功能模块三：复制用户进程功能
### 负责人：黄泽恺 2411268

[PROMPT]

**任务**　在 WSL Ubuntu-22.04 的 `/home/zekai/projects/OS_labs/code` 中完成 Lab5 功能模块三。普通用户 `fork()` 创建拥有独立用户地址空间的子进程，父进程获得子进程 PID，子进程从同一次 `fork()` 返回 `0`。同时支持内核线程创建和 `CLONE_VM` 地址空间共享。

**操作要求**　直接修改项目中的实际文件。沿用 `kern/process/proc.c` 中已有的 Lab4 创建流程，在 `lab5 function3` 对应位置更新 `do_fork`、`copy_mm`，在 `kern/mm/vmm.c` 实现 `dup_mmap`，在 `kern/mm/pmm.c` 实现 `copy_range`。保留实验标记和已有接口。若现有页表回收逻辑无法满足本模块的失败回收规格，只做必要的局部修正。本次实现范围限于普通页复制、地址空间共享和相关资源回收。

**输出要求**　在 WSL 源码目录中验证三个改动文件的编译。系统调用、首个用户程序装载和退出回收链路齐备后，执行现有 `make grade`，重点核对 `forktest` 能创建和回收 32 个子进程、父子返回值正确，以及出现 `forktest pass.` 和 `init check memory pass.`。另外核对父子进程在同一用户虚拟地址读取相同的初值，各自写入后互不影响。汇报实际修改、执行的命令和结果。若联调受其他模块缺口阻塞，记录具体缺失的接口和已完成的验证。

[RELY]

- **进程和上下文**　`proc_struct` 的 `parent`、`cptr`、`optr`、`yptr` 维护进程树，`list_link` 和 `hash_link` 用于登记。复用 `alloc_proc`、`setup_kstack`、`put_kstack`、`copy_thread`、`get_pid`、`hash_proc`、`set_links` 和 `wakeup_proc`。`set_links` 已负责增加 `nr_process`。`copy_thread` 在子进程内核栈上复制 `trapframe`，设置 `gpr.a0 = 0` 并准备首次调度入口。`kernel_thread` 以 `stack == 0` 调用 `do_fork`，此时使用子进程内核栈。
- **地址空间与 VMA**　`mm_struct.pgdir` 是根页表的内核虚拟地址，`proc_struct.pgdir` 是供 `proc_run` 写入 `satp` 的物理基址，通过 `PADDR(mm->pgdir)` 获取。`alloc_proc` 已将后者默认设为 `boot_pgdir_pa`。复用 `mm_create`、`setup_pgdir`、`lock_mm`、`unlock_mm`、`mm_count_inc`、`exit_mmap`、`put_pgdir` 和 `mm_destroy`。`vma_create` 创建区间描述，`insert_vma_struct` 负责排序、设置 `vm_mm` 并更新 `map_count`。
- **页表与错误码**　使用 `USER_ACCESS`、`PGSIZE`、`PTE_V` 和现有 PTE 权限位。`get_pte(from, va, 0)` 查询源映射时不会分配页表。通过 `pte2page`、`page2kva`、`alloc_page`、`memcpy` 和 `page_insert` 复制页面并建立映射。`page_insert` 负责处理映射引用计数和 TLB 同步。进程数达到 `MAX_PROCESS` 时使用 `-E_NO_FREE_PROC`，资源不足时使用 `-E_NO_MEM`。

[GUARANTEE]

```c
/* kern/process/proc.c */
int do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf);
static int copy_mm(uint32_t clone_flags, struct proc_struct *proc);

/* kern/mm/vmm.c */
int dup_mmap(struct mm_struct *to, struct mm_struct *from);

/* kern/mm/pmm.c */
int copy_range(pde_t *to, pde_t *from, uintptr_t start, uintptr_t end, bool share);
```

必要的辅助函数使用 `static`，并留在所属源文件内。

[SPECIFICATION]

### `do_fork`

- **Pre-Condition**　`current` 是调用者，`tf` 是有效的执行现场。用户 `fork` 路径传入用户栈指针及已由系统调用入口推进 `epc` 的现场。
- **Post-Condition · 成功**　子进程拥有独立的 PCB、内核栈和 `trapframe`，地址空间按 `clone_flags` 建立。子进程取得唯一 PID，加入进程哈希表、全局进程链表和父子关系链。登记完成后才将其置为可运行。函数向父进程返回子 PID，子进程首次恢复执行时从 `fork()` 返回 `0`。
- **Post-Condition · 失败**　进程数达上限时返回 `-E_NO_FREE_PROC`。分配或复制失败时传播相应错误，并回收已取得的资源。进程树、哈希表和进程计数中不得留下创建失败的子进程。
- **Requirements**　PID 分配和进程登记在同一段本地中断保护的临界区内完成，退出临界区时恢复原中断状态。

### `copy_mm`

- **Pre-Condition**　`proc` 是尚未登记的子进程，`current` 是父进程。
- **Post-Condition · 父进程无用户地址空间**　返回 `0`，子进程保持 `mm == NULL`，沿用启动页表。
- **Post-Condition · 设置 `CLONE_VM`**　子进程复用父进程的 `mm` 和根页表，`mm` 引用计数增加一次，返回 `0`。
- **Post-Condition · 普通 `fork`**　为子进程创建独立的 `mm` 和根页表，保留内核映射。在源 `mm` 的锁保护下复制用户映像。成功后建立子进程持有的第一个引用，设置 `proc->mm` 和 `proc->pgdir`，返回 `0`。
- **Post-Condition · 失败**　释放本次创建的用户页、下级页表、根页表和 VMA 元数据，返回错误。源 `mm` 的锁在各返回路径上配对释放，父进程的映射及其引用计数保持正确。

### `dup_mmap`

- **Pre-Condition**　调用方已持有源 `mm` 的锁。源 VMA 有序且不重叠，目标是新建且未发布的地址空间，两者均已有根页表。
- **Post-Condition · 成功**　每个源 VMA 都有一个独立的目标 VMA，保留 `[vm_start, vm_end)` 和 `vm_flags`，并以 `share == false` 复制该区间的已映射页面。目标 VMA 的顺序、归属与 `map_count` 正确，返回 `0`。
- **Post-Condition · 失败**　传播分配或页复制错误。任何已建立的目标映射都必须落在已登记的目标 VMA 中，使 `copy_mm` 能回收部分完成的地址空间。

### `copy_range`

- **Pre-Condition**　`[start, end)` 是页对齐的合法用户虚拟地址区间，源和目标是不同的根页表，目标区间尚无用户叶映射。本模块调用该接口时传入 `share == false`。
- **Post-Condition · 成功**　跳过源端不存在或无效的 PTE。对每个有效源叶映射，在目标页表的相同虚拟地址建立映射，使用新物理页复制完整 `PGSIZE` 字节，保留源页的用户访问及读、写、执行权限。源 PTE 和源页引用计数保持原值，返回 `0`。
- **Post-Condition · 失败**　数据页或页表分配失败时返回对应错误。若新数据页尚未成功映射，由本函数释放。已经建立的映射及下级页表由调用链统一回收。
- **Requirements**　核对稀疏 VMA 或多个 VMA 共用下级页表时的回收行为。回收必须释放目标地址空间独占的空页表，并保留仍承载有效映射的页表及共享的内核映射。


# 功能模块四：其余系统调用功能

### 负责人：黄泽恺 2411268

[PROMPT]

**任务**　在 WSL Ubuntu-22.04 的 `/home/zekai/projects/OS_labs/code` 中完成 Lab5 功能模块四。实现当前进程退出、主动请求重新调度，以及向目标进程发送终止请求。

**操作要求**　直接在 `kern/process/proc.c` 的 `lab5 function4` 标记处实现 `do_exit`、`do_yield`、`do_kill`，保留模块标记并将 `YOUR CODE` 替换为学号 `2411268`。沿用当前进程树、地址空间和调度接口。把系统调用分发、首个用户程序装载和 `do_wait` 作为联调依赖。若发现依赖缺口，记录具体接口及其对验收的影响。

**输出要求**　先编译 `obj/kern/process/proc.o`。联调条件具备后执行 `make grade`，重点核对 `yield`、`exit`、`spin` 和 `forktest`。确认 `yield` 后能恢复执行，`exit` 的退出码可被 `waitpid` 正确读取且子进程只被回收一次，`spin` 中的忙循环子进程可被终止并回收，并检查 `init check memory pass.`。额外使用现有 `waitkill` 用例核对在 `waitpid` 中睡眠的进程收到终止请求后的行为。汇报实际修改、执行的命令和验证结果。

[RELY]

- **进程状态和关系**　`current` 指向当前进程，`idleproc` 和 `initproc` 是受保护的系统进程。`proc_struct` 中的 `state`、`exit_code`、`flags`、`wait_state`、`need_resched` 分别记录进程状态、退出码、标志、等待原因和重调度请求。`parent` 指向父进程，`cptr` 指向最年轻的子进程，`optr` 指向较年长的兄弟，`yptr` 指向较年轻的兄弟。`set_links` 和 `remove_links` 同时操作全局进程链表及 `nr_process`，移交子进程时只调整亲属关系。
- **地址空间**　模块三通过 `proc->mm` 持有地址空间引用。`mm_count_dec` 返回递减后的引用计数。`exit_mmap` 要求 `mm_count(mm) == 0`，负责解除用户映射和回收下级页表。`put_pgdir` 释放根页表，`mm_destroy` 释放 VMA 和 `mm`。当前分支的 `proc_run` 使用 `write_csr(satp, ...)` 切换 Sv39 根页表，再调用 `flush_tlb()`。`boot_pgdir_pa` 是启动根页表的物理地址。
- **等待和调度**　`wakeup_proc` 将进程置为 `PROC_RUNNABLE` 并清除等待状态，要求目标非 `PROC_ZOMBIE`。`WT_CHILD` 表示等待子进程并包含 `WT_INTERRUPTED` 位。`schedule` 会清除当前进程的 `need_resched`，再选择可运行进程。使用 `local_intr_save` 和 `local_intr_restore` 保护共享进程状态的更新。
- **终止请求**　`find_proc(pid)` 按 PID 查询进程。现有 `trap` 在返回用户态前检查 `PF_EXITING`，命中时调用 `do_exit(-E_KILLED)`，并在需要时调用 `schedule`。`tools/test_lab5.c` 要求 `do_yield() == 0` 且设置 `need_resched`，并要求 `do_kill(-1) == -E_INVAL`。

[GUARANTEE]

```c
/* kern/process/proc.c */
int do_exit(int error_code);
int do_yield(void);
int do_kill(int pid);
```

保留现有公开声明。必要的辅助函数使用 `static`。

[SPECIFICATION]

### `do_exit`

- **Pre-Condition**　`current` 是正在执行退出路径的进程。若 `current` 是 `idleproc` 或 `initproc`，触发内核 `panic`，阻止其进入退出流程。
- **Post-Condition · 地址空间**　若当前进程持有用户地址空间，先切换到启动根页表并刷新 TLB，再解除当前进程对 `mm` 的引用，同时将 `current->mm` 清空并将 `current->pgdir` 设为 `boot_pgdir_pa`。仅在引用计数降到 `0` 时，依次释放用户映射及下级页表、根页表、VMA 和 `mm`。没有用户 `mm` 的内核线程仍继续执行后续退出步骤。
- **Post-Condition · 进程状态**　将 `error_code` 原样保存到 `exit_code`，将当前进程置为 `PROC_ZOMBIE`。若父进程正在以 `WT_CHILD` 睡眠，唤醒父进程。
- **Post-Condition · 子进程移交**　将当前进程的所有子进程移交给 `initproc`，正确更新 `parent`、`cptr`、`optr` 和 `yptr`，并保留 `initproc` 原有的子进程。若移交了僵尸子进程，而且 `initproc` 正在以 `WT_CHILD` 睡眠，唤醒 `initproc`。
- **Requirements**　退出码、僵尸状态、子进程移交和相应唤醒在本地中断保护下完成。PCB、内核栈、PID 哈希条目和全局进程链表节点由 `do_wait` 最终回收。恢复原中断状态后调用 `schedule()`。成功退出后的进程不能继续执行，若 `schedule()` 意外返回则触发 `panic`。

### `do_yield`

- **Pre-Condition**　`current` 指向当前正在执行的进程。
- **Post-Condition**　将 `current->need_resched` 设为 `1`，返回 `0`。由现有 trap 返回路径在合适时机调用调度器，当前进程仍可在后续被选中继续执行。

### `do_kill`

- **Pre-Condition**　`pid` 是待查询的目标进程号。
- **Post-Condition · 首次请求**　目标存在、允许终止且尚未退出时，设置 `PF_EXITING` 并返回 `0`。若目标处于 `PROC_SLEEPING` 且 `wait_state & WT_INTERRUPTED` 为真，唤醒目标，让它在自己的执行路径中处理退出。正在运行、可运行或处于不可中断等待的目标只设置退出请求。
- **Post-Condition · 无效目标**　PID 无效、查无目标或目标为 `idleproc`、`initproc` 时，返回 `-E_INVAL`。
- **Post-Condition · 重复请求或已退出**　目标已设置 `PF_EXITING` 或已经处于 `PROC_ZOMBIE` 时，返回 `-E_KILLED`。
- **Requirements**　在同一段本地中断保护下完成目标查找、状态判断、标志修改和必要的唤醒。目标进程的退出及清理由其自身的安全检查点触发。联调时确认两条路径：忙循环用户进程能通过时钟中断回到内核检查退出请求，因终止请求而被唤醒的 `do_wait` 能及时检查 `PF_EXITING` 并进入 `do_exit(-E_KILLED)`。