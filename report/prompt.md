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