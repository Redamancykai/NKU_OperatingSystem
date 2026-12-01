# 操作系统实验报告

## 实验基本信息

| 项目 | 内容 |
|------|------|
| **实验名称** | Lab 5:用户程序 |
| **小组成员** | 2411268-黄泽恺、2412414-黄子恒、2412677-郑奕杰 |
| **完成日期** | 2026-12-01 |

### 小组分工

练习分工

| 成员 | 负责的练习/模块 |
|------|----------------|
| 2411268-黄泽恺 | 功能模块三、功能模块四、分支任务：gdb 调试系统调用以及返回 |
| 2412414-黄子恒 | 功能模块一、功能模块二 |
| 2412677-郑奕杰 | 扩展练习 Challenge |

实验报告分工

| 成员 | 负责的章节 |
|------|----------------|
| 2411268-黄泽恺 | 实验目的、实验环境、章节逻辑主线梳理、复制用户进程和系统调用相关实现和 GDB 调试全流程演示、测试与验证 |
| 2412414-黄子恒 | 用户态系统调用和用户进程加载相关实现 |
| 2412677-郑奕杰 | 报告总结与知识点梳理，实现了 Copy on Write 机制，以及相关测试和报告 |

---

## 一、实验目的

<!-- 说明本次实验的主要目标和预期成果 -->

本实验的主要目的是：

1. 了解第⼀个⽤户进程创建过程
2. 了解系统调⽤框架的实现机制
3. 了解 ucore 如何实现系统调⽤ sys_fork/sys_exec/sys_exit/sys_wait 来进⾏进程管理

---

## 二、实验环境

WSL: Ubuntu-22.04。

| 成员 | AI 编程工具 | 底层模型 | 备注 |
|------|------------|---------|------|
| 2411268-黄泽恺 | ChatGPT Work | GPT-6.2 Sol | - |
| 2412414-黄子恒 | ChatGPT Work | GPT-6.2 Sol | - |
| 2412677-郑奕杰 | ChatGPT Work | GPT-6.2 Sol | - |

**说明：**
- **AI 编程工具**：指具体使用的终端工具、编辑器插件、桌面应用或浏览器界面
- **底层模型**：指该工具使用的大语言模型及版本

---

## 三、实验整体逻辑分析

### 3.1 本章节的逻辑主线

本实验在 Lab 2–4 已具备的物理页分配、Sv39 页表、异常处理和内核线程调度基础上，建立了用户程序从装载到回收的完整过程。从运行过程看，主线是“装载用户程序 → 响应系统调用 → 复制和管理用户进程”。写时复制扩展沿用普通 `fork` 的接口，将数据页的复制推迟到实际写入时。

启动时，`initproc` 创建一个负责装载用户程序的内核线程。装载代码建立用户地址空间，将 ELF 入口、用户栈指针和目标特权级写入 `trapframe`，再经 `sret` 开始执行用户程序。用户程序执行 `ecall` 时，内核换到自己的栈上保存现场，分发系统调用，将结果写回，并恢复用户现场。

默认的 `exit` 用例串起了这些环节。父子进程从同一次 `fork` 得到不同返回值，子进程让出 CPU 后带退出码结束，父进程通过 `waitpid` 取回退出码并回收子进程。最后，`initproc` 检查剩余进程数和空闲物理页数，为整个生命周期提供验收依据。

```mermaid
flowchart TD
    A["kern_init → proc_init<br/>建立运行基础，创建 initproc"]

    subgraph M1["装载首个用户程序"]
        B["init_main → user_main<br/>选择嵌入内核的用户 ELF"]
        C["kernel_execve → do_execve → load_icode<br/>建立用户页表、栈和 trapframe"]
        D["forkrets → __trapret → sret<br/>首次进入 U 态"]
        B --> C --> D
    end

    subgraph M2["系统调用与异常返回"]
        E["用户程序执行 ecall"]
        F["__alltraps → trap → syscall<br/>换栈、保存现场并分发调用"]
        G["__trapret → sret<br/>恢复现场，返回用户程序"]
        E --> F --> G
    end

    subgraph M3["进程创建、调度与回收"]
        H["do_fork<br/>建立子进程及其运行现场"]
        I["do_yield → need_resched<br/>在返回路径请求调度"]
        J["do_exit<br/>释放地址空间，保存退出码并唤醒等待者"]
        K["do_wait<br/>读取退出码，回收内核栈和 PCB"]
        J --> K
    end

    A --> B
    D --> E
    F --> H --> G
    F --> I --> G
    F --> J
```

### 3.2 功能的逐步实现

#### 3.2.1 扩充异常入口与返回路径，建立系统调用通道

`__alltraps` 通过交换 `sp` 和 `sscratch` 换到内核栈。来自 S 态的异常沿用当前内核栈，避免覆盖正在使用的现场。返回时，`RESTORE_ALL` 根据保存的 `SPP` 准备下一次异常所需的 `sscratch`，恢复用户或内核的寄存器，再执行 `sret`。

识别到 `CAUSE_USER_ECALL` 后，`exception_handler()` 将保存的 `epc` 前移 4 字节。`syscall()` 从 `a0` 取得调用号，从 `a1` 至 `a5` 读取参数，并将处理结果写回 `a0`。双重 GDB 中的 `SYS_putc` 跟踪验证了从换栈、分发到返回 `ecall` 下一条指令的过程。

#### 3.2.2 装载首个 ELF，建立用户地址空间和执行现场

`init_main()` 创建 `user_main()`。后者选出已经链接到内核镜像中的用户 ELF，通过 `kernel_execve()` 进入装载流程。`load_icode()` 根据 `PT_LOAD` 段建立带权限的用户映射，复制文件内容、清零 BSS，并准备用户栈。

装载完成后，内核将入口地址和用户栈顶写入 `trapframe`，使 `sret` 返回 U 态。此时 `hello` 可以输出自身 PID，`testbss` 可以检查全局数组的初始内容和用户映射的边界。

#### 3.2.3 复制用户进程，准备父子各自的运行现场

`do_fork()` 为子进程分配 PCB 和内核栈，并调用 `copy_mm()` 与 `copy_thread()` 准备地址空间和返回现场。基础实现通过 `dup_mmap()` 和 `copy_range()` 逐个复制 VMA 与实际映射的用户页。子进程现场中的 `a0` 被设为 0，父进程则取得子进程 PID。地址空间和现场准备完成后，内核才登记并唤醒子进程。

这一步将父子进程的执行进度与资源分开管理。`forktest` 用 32 个子进程检查创建与等待的完整过程，并在全部回收后检查空闲物理页数。

#### 3.2.4 完善调度、退出与等待，完成进程生命周期

`do_yield()` 和用户态时钟中断通过 `need_resched` 请求调度，因此主动让出和时钟抢占都可复用同一条返回路径。`do_kill()` 标记目标进程需要退出，必要时唤醒处于可中断等待的目标，由目标进程在自己的执行路径上进入 `do_exit()`。

`do_exit()` 解除地址空间引用，保存退出码并唤醒等待的父进程。孤儿子进程移交给 `initproc`。父进程通过 `do_wait()` 读取退出码，随后回收子进程的 PCB 和内核栈。`spin` 用忙循环检查时钟抢占能否让父进程重新获得 CPU，`exit` 检查退出码和等待回收。

#### 3.2.5 加入写时复制，延迟可写页面的复制

扩展实现继续为普通 `fork` 建立独立页表。父子映射最初可以指向同一物理页，原来可写的映射暂时撤销 `PTE_W`，并设置 `PTE_COW`。首次写入时，内核检查权限和物理页引用数。还有其他映射引用时，给写入者复制一页。只剩一个引用时，在原页恢复写权限。处理完成后，CPU 从故障指令处重试。

因此，写时复制的验收同时检查物理页号、PTE 权限和引用计数。这样可以确认父子在写入前共享页面，以及真正需要分离映射的时刻。

---

## 四、实验内容与实现

<!-- 
说明：本部分按照 exercises 文档中的练习顺序组织
每个功能模块或者练习中可能包含多项任务，请根据实际情况调整
-->

### 功能模块一：用户态系统调用

**负责人：** 2412414-黄子恒

#### 模块功能描述

我先用 `getpid()` 串起一次调用。用户库把调用号放进 `a0`，把参数放进 `a1` 到 `a5`，然后执行 `ecall`。内核的 `exception_handler()` 识别出用户态系统调用后，先把保存的 `epc` 加 4，再进入 `syscall()`。分发函数用完整的 64 位调用号查表，遇到越界值或空槽就返回 `-E_INVAL`。处理结果写回 `trapframe` 里的 `a0`，最后随 `sret` 带回用户态。这里提前推进 `epc` 也关系到 `fork()`，因为子进程复制的是当时的现场，父子进程都要从 `ecall` 的下一条指令接着跑。 [异常入口](../code/kern/trap/trap.c#L142) · [系统调用分发](../code/kern/syscall/syscall.c#L118)

分发表接入了 `exit`、`fork`、`wait`、`exec`、`yield`、`kill`、`getpid`、`putc` 和 `pgdir` 九个入口。较容易漏掉的是用户指针检查。比如 `wait` 要写入一个完整的 `int`，即使地址在可写的 VMA 里，也要看这几个字节实际落在哪些页上。`exec` 的名称和 ELF 则需要可读映射。我在入口先查范围和权限，再逐页确认映射。补齐的 `print_pgdir()` 用当前进程的页表输出用户虚拟地址和权限，后面也用它检查了装载后的栈。 [缓冲区检查](../code/kern/syscall/syscall.c#L11) · [页表输出](../code/kern/mm/pmm.c#L656)

#### 最终提示词

我把这 11 个函数放在一份提示词里，按异常入口与分发、常规调用、用户指针三组写规格。`[RELY]` 直接引用仓库的调用号、寄存器约定和进程接口，`[GUARANTEE]` 列出函数签名。写 `[SPECIFICATION]` 时，我把检查点写成可以观察的结果，比如 `epc` 从 `0x1000` 变成 `0x1004`，无效编号返回 `-E_INVAL`，非法等待地址被拒绝后还能用合法地址取到退出码。 [模块一的 Prompt 与 Spec](prompt.md#功能模块一--用户态系统调用功能)

#### 实现迭代过程

先补异常入口、分发表和九个处理函数。分发表在骨架里已经引用了这些处理函数，我把定义放到表前，三处内核目标文件就能编译了。当时 `do_wait()` 和 `do_execve()` 还没接通，我先在临时 QEMU 副本里用替身检查传参和错误返回。原有的 `test_lab5_syscall` 通过了，也测了空槽、越界和高位非零的调用号。

复核时，我又看了用户库的反汇编，发现原来的封装会用 `sd` 向一个 4 字节的 `int` 写 8 字节，还会读取调用方没传的可变参数。我把它改成用固定寄存器传参，空余参数填零，从 `a0` 直接取结果。重新编译后，在 QEMU 的临时装载环境里跑通了仓库自带的 `hello`、`pgdir` 和 `yield`。看到用户程序打印 PID、让出 CPU 后继续运行，最后通过 `SYS_exit` 退出，我才把内核侧的自检和实际用户程序的表现对上。 [用户库封装](../code/user/libs/syscall.c#L6)

### 功能模块二：创建并加载第一个用户进程

**负责人：** 2412414-黄子恒

#### 模块功能描述

这一部分我分两步做，先让第一个用户程序跑起来，再让 `initproc` 把退出的子进程收回来。Lab 4 迁来的 `alloc_proc()` 会清零整个 PCB，新增的等待状态和父子链字段也会被清好。`kernel_thread()` 创建的 `user_main()` 先在 S 态运行，这两个函数保留原来的实现。 [PCB 初始化](../code/kern/process/proc.c#L88) · [内核线程创建](../code/kern/process/proc.c#L271)

`user_main()` 根据构建目标选中已经嵌进内核的 ELF。没有指定测试程序时会启动 `exit`。`load_icode()` 核对 ELF 头和程序段的范围，为 `PT_LOAD` 段建映射，先清零新页，再把文件里的内容复制到对应位置。这样 `p_memsz` 超出 `p_filesz` 的部分就会保持为零，也就是 BSS 要的初始状态。用户栈先映射栈顶四页，页权限是可读写，栈底留出保护页。 [ELF 装载](../code/kern/process/proc.c#L463)

装好以后，`kernel_execve()` 把新的现场交给 `forkrets`，经过 `__trapret` 和 `sret` 才真正进入用户态。这个过程让我把页表和执行现场分开想清楚了。页表决定用户程序能访问哪些地址，`trapframe` 里的 `epc`、`sp` 和 `SPP` 决定 CPU 接下来从哪里、用哪个栈、以什么特权级执行。用户态自己调用 `exec` 时，`do_execve()` 先把还要读取的 ELF 复制到内核，再释放旧地址空间。换完程序后 PID 保持原值。 [地址空间替换](../code/kern/process/proc.c#L566) · [首次进入用户态](../code/kern/process/proc.c#L873)

最后是 `init_main()` 和 `do_wait()`。发现子进程还在运行时，父进程在关中断的情况下完成检查和设置 `WT_CHILD`，再让出 CPU。这样子进程退出时，父进程的等待状态已经设好，`do_exit()` 可以唤醒它。找到僵尸子进程后，先把退出码写到调用方给的地址，再从进程表摘除并释放内核栈和 PCB。写入失败时，父进程还能用合法地址再等一次。 [等待和回收](../code/kern/process/proc.c#L633) · [启动与收尾](../code/kern/process/proc.c#L901)

#### 最终提示词

第二份提示词把六个要实现或改写的函数分成装载和回收两组，另外把迁来的两个函数写进依赖。装载部分重点约定 ELF 读到哪里、什么时候切换页表、分配到一半失败要释放哪些资源。等待部分把没有子进程、子进程还活着、已经退出三种情况分开写。这样遇到问题时，可以先用 `hello` 定位启动链，再用 `exit` 和 `badarg` 检查等待和回收。 [模块二的 Prompt 与 Spec](prompt.md#功能模块二--创建并加载第一个用户进程)

#### 实现迭代过程

`proc.o` 和整核编译通过后，我用 `make build-hello`、`make qemu` 先验了一次完整启动，截取的关键输出如下。

```text
kernel_execve: pid = 2, name = "hello".
Hello world!!.
I am process 2.
hello pass.
all user-mode processes have quit.
init check memory pass.
```

随后用 `pgdir` 核对代码页是 `r-x`、栈页是 `rw-`，用 `testbss` 确认全局数组的初值为零。`exit` 和 `badarg` 也通过了，后者在非法等待参数被拒绝后，仍能取回子进程的退出码 `0xbeaf`。我还在临时副本里从用户态直接发起 `exec`，观察到无效长度被拒绝后原程序继续运行，换成合法 ELF 后同一个 PID 跑起了 `hello`。另一次故障注入让分配第二页用户栈失败，内核返回内存不足，退出后内存自检仍通过。

`forktest` 比较容易让人误以为有进程没收干净。实际日志已经打出 `forktest pass.`，32 个子进程全部回收，但空闲物理页从 31584 变成了 31581。我在临时副本给 SLOB 新增页加了计数，差的三页都留在分配器里供后续复用。当前按照严格的空闲页基线检查，这一项仍会扣分。原版 `waitkill` 也会卡在忙循环子进程上。我只在测试副本给这个循环加了 `yield()`，随后看到了等待中的父进程被唤醒并退出，`initproc` 收完了重新挂过来的子进程。原版的时钟调度问题还有待联调。

### 功能模块三：复制用户进程功能

**负责人：** 2411268-黄泽恺

#### 模块功能描述

**需要实现/修改的函数：**

```c
int do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf) (kern/process/proc.c)  
static int copy_mm(uint32_t clone_flags, struct proc_struct *proc) (kern/process/proc.c)  
int dup_mmap(struct mm_struct *to, struct mm_struct *from) (kern/mm/vmm.c)  
int copy_range(pde_t *to, pde_t *from, uintptr_t start, uintptr_t end, bool share) (kern/mm/pmm.c)
```

**功能说明：**

普通 `fork()` 通过 `sys_fork()` 把父进程的用户栈指针和 `trapframe` 交给 `do_fork()`。子进程先获得独立的 PCB 和内核栈，随后复制地址空间与执行现场。`copy_thread()` 把子进程现场中的 `a0` 设为 0，父进程则从系统调用得到子进程的 PID。PID 分配、哈希表登记、父子关系更新和子进程唤醒都在本地关中断的临界区内完成，因此调度器看到的是一个已经准备好的子进程。

`copy_mm()` 根据父进程的地址空间和 `CLONE_VM` 标志选择处理方式。父进程没有用户地址空间时，子进程沿用启动页表。设置 `CLONE_VM` 时，子进程共享父进程的 `mm` 并增加一次引用计数。普通 `fork()` 为子进程建立独立的 `mm` 和根页表，在源 `mm` 的锁保护下调用 `dup_mmap()`。后者逐个复制 VMA 的区间和权限，`copy_range()` 再将每个已映射用户页的完整内容复制到新的物理页，并在相同虚拟地址建立具有相同访问权限的映射。源地址空间中的空洞保持未映射，父子进程后续写入各自的物理页。

#### 最终提示词

以下是经过迭代优化后，最终成功实现该功能的提示词：

````markdown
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
````

#### 实现迭代过程

##### 第一次迭代：接通复制链路并验证失败回收

我先沿用 Lab 4 的进程创建流程，把四个函数按进程、VMA 和页映射的层次接起来。实现时，先把新 VMA 登记到子进程的 `mm`，再复制页内容。这样即使只复制了一部分，`copy_mm()` 也能按已登记的区间回收。复核时发现，旧的 `exit_range()` 只根据本次扫描到的目录项判断是否能释放上级目录。多个 VMA 共用该目录或地址区间有空洞时，这个判断可能遗漏其他有效项。我改为在释放空的叶页表后检查整个目录，只回收确实为空的目录。

##### 第二次迭代：联调检查

用户态链路接通后，`forktest` 能创建并回收 32 个子进程，已经打印 `forktest pass.`，但同一次运行的物理空闲页比基线少 3 页。我在临时副本给 SLOB 增加统计，确认这 3 页都已经完全空闲，只是仍留在小块分配器的空闲链表里。联调时加入 `kmalloc_trim()`，在 `init_main()` 的两次统计前把完全空闲的整页归还物理页分配器，并保留空闲块两端不足一页的片段。重新运行 `make grade` 后，`forktest` 的进程检查和内存检查都通过。


### 功能模块四：其余系统调用功能

**负责人：** 2411268-黄泽恺

#### 模块功能描述

**需要实现/修改的函数：**

```c
int do_exit(int error_code) (kern/process/proc.c)  
int do_yield(void) (kern/process/proc.c)  
int do_kill(int pid) (kern/process/proc.c)
```

**功能说明：**

`do_exit()` 先切回启动页表并刷新 TLB，再解除当前进程对用户地址空间的引用。独占的地址空间在引用计数归零时释放，共享的地址空间由剩余持有者继续使用。接着保存退出码、把当前进程置为僵尸态，并唤醒正在等待子进程的父进程。如果当前进程还有子进程，就把整条子进程链交给 `initproc`，移交的子进程中有僵尸时也唤醒正在等待的 `initproc`。退出进程随后交出 CPU，由父进程在 `do_wait()` 中读取退出码并释放其内核栈和 PCB。

`do_yield()` 设置当前进程的 `need_resched`，由 trap 返回路径调用调度器。`do_kill()` 在同一段关中断的临界区中查找目标并设置 `PF_EXITING`。目标正在进行可中断等待时立即唤醒，它会在 `do_wait()` 循环或返回用户态前检查标志，按 `-E_KILLED` 退出。无效 PID 和受保护的系统进程返回 `-E_INVAL`，重复请求和已经退出的目标返回 `-E_KILLED`。

#### 最终提示词

以下是经过迭代优化后，最终成功实现该功能的提示词：

````markdown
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
````

#### 实现迭代过程

##### 第一次迭代：实现退出、让出与终止请求

我先把退出进程能自行释放的地址空间资源，与父进程必须通过 `do_wait()` 回收的 PCB 和内核栈分开处理。移交子进程时只更新父子和兄弟指针，保留进程在全局链表和 PID 哈希表中的登记。三个函数所在的 `proc.o` 编译通过后，我在临时 QEMU 内核中直接运行了调度和进程退出路径，验证了让出 CPU 后能恢复执行、退出码能保留、可中断等待能被唤醒、孤儿进程能移交，以及独占和共享地址空间的释放时机。

##### 第二次迭代：修复联调的调度问题

接入用户态系统调用后，`exit` 能走完父子等待流程，但 `spin` 的子进程进入忙循环后，父进程一直得不到 CPU。排查发现时钟中断只安排下一次时钟事件和更新计数。我在从用户态进入的时钟中断中设置 `need_resched`，让 trap 返回路径能够抢占忙循环进程。此外，将无法处理的用户态同步异常收束到退出流程，避免反复返回同一条故障指令。评分脚本还需要命中 `readline` 才会进入下一项，我在 `DEBUG_GRADE` 下让 `init_main()` 完成内存检查后到达这个断点。修正后，`yield`、`exit`、`spin` 和 `forktest` 都通过了原版评分脚本，完整 `make grade` 得分为 `130/130`。

### Challenge：扩展练习

**负责人：** 2412677-郑奕杰

#### 模块功能描述

##### 1. 普通 `fork` 的写时复制

普通用户进程调用 `fork()` 后，父子进程各有一套页表。同一个虚拟地址最初指向同一物理页，父子进程都可以读。对于原本可写的页，`copy_range()` 清除两边页表项中的 `PTE_W`，并置上软件保留位 `PTE_COW`（`0x100`）。这个标记记录了撤销写权限的原因。代码段本来就只读，子进程继承它的权限，写入代码段仍会触发非法访问。带 `CLONE_VM` 的进程沿用同一个 `mm_struct`，写入对共享地址空间的其他进程可见。

`kern/mm/pmm.c` 中，`copy_range()` 先用 `page_insert(to, page, va, perm)` 把原物理页映射到子页表，增加一次引用。子映射建立成功后，再更新父页表项并调用 `sync_page_table(from, va, 0)`。这一步使父进程 TLB 中缓存的可写权限失效，父进程下次写该页时也会触发写页故障。

| 原映射状态 | 触发条件 | 内核处理及结果 |
| --- | --- | --- |
| 可写，独占物理页 | 普通 `fork` | 父子页表项都变为只读 COW，物理页引用数由 1 变为 2 |
| 只读 COW | 再次 `fork` | 子进程继承 COW 标记，原页增加一个引用 |
| 只读 COW，引用数大于 1 | 任一进程首次写 | 复制一页给写入者，新页可写，旧页引用数减一 |
| 只读 COW，引用数等于 1 | 最后一个持有者写 | 在原页恢复写权限并清除 COW 标记，物理页号不变 |
| 原本只读，无 COW 标记 | 用户进程写入 | 按非法写处理，终止该进程 |
| 有效映射 | 进程退出或 `exec` 释放旧地址空间 | 撤销映射，引用数降到 0 时释放物理页 |

用户态写指令触发 `CAUSE_STORE_PAGE_FAULT` 时，`exception_handler()` 将故障地址 `tf->tval` 交给 `resolve_cow()`。后者先检查该地址所在的 VMA 是否允许写，再检查叶页表项是否有效、用户可读、带有 COW 标记且当前不可写。在本实验的单核环境中，检查引用数和更新映射期间关闭本地中断。共享页需要分配新页并复制 `PGSIZE` 字节，独占页只需更新权限。处理成功后保留 `epc`，返回用户态重新执行刚才的写指令。

内核也会向用户页写数据。例如，`waitpid` 要把子进程的退出码写到父进程提供的地址。`sys_wait()` 先检查整个 `int` 的地址范围，`copy_to_user()` 再逐页解除目标页的 COW 状态，等所有页都可写后才执行 `memcpy()`。写回成功后，`do_wait()` 才回收子进程。

Dirty COW 涉及 Linux 私有只读映射的竞争条件，结果是原本受只读权限保护的内容可以被改写。在 uCore 中，`fork()` 后的代码页保持只读。内核向可写数据段回写退出码时，如果目标页仍由父子进程共享，`copy_to_user()` 会先为写入者取得私有页。

##### 2. 用户程序何时进入内存

构建时，`code/Makefile` 先生成各用户程序的 ELF 文件，再用 `--format=binary $(USER_BINS)` 将这些文件的完整字节链接进内核，最后由 `objcopy` 生成 `bin/ucore.img`。QEMU 启动时通过 `-kernel` 将镜像装入客户机内存。此时各用户程序的 ELF 内容已经驻留在内存中，进程执行它们所需的用户页表要到 `exec` 时才建立。

以默认的 `exit` 程序为例，`user_main()` 调用 `KERNEL_EXECVE(exit)`，利用链接器生成的符号取得 ELF 的起始地址和大小。随后 `load_icode()` 遍历 `PT_LOAD` 段，为段分配用户页，复制文件中的字节，将段内剩余的 BSS 区域清零。它还建立用户栈，将 `epc` 设为 ELF 入口、`sp` 设为 `USTACKTOP`，切换页表。返回用户态后，CPU 才开始执行该程序。

常见的 Linux 系统在 `execve` 时按路径从文件系统找到可执行文件，为其可装入段建立文件映射，进程访问时再按需调入页面。Lab 5 把测试程序随内核一起打包，省去了查找文件和从磁盘读入程序的过程，可以直接观察 ELF 装载、用户页表建立和特权级切换。相应地，加入新的内置测试程序需要重新构建镜像。

#### 最终提示词

以下是经过迭代优化后，最终成功实现该功能的提示词：

````markdown
[PROMPT]

**任务**　在 `code` 中为普通用户进程 `fork` 实现写时复制（COW）。修改 `kern/mm/pmm.c` 与 `kern/mm/vmm.c` 处理共享映射和首次写入，修改 `kern/trap/trap.c` 接入用户态写页故障，调整 `kern/syscall/syscall.c` 的用户缓冲区预检。同步更新相关头文件。`CLONE_VM` 沿用共享地址空间的原有语义。

**操作要求**　直接修改项目文件。沿用现有页表、引用计数和进程回收接口，可以调整队友已经实现的相关路径。保留原有评分标准和用例。新增独立的用户测试与 GDB 检查脚本，观测物理页号、页表权限和引用计数。

**输出要求**　交付 COW 实现、测试以及可复查的运行结果。改动前运行 `make grade GDB=gdb-multiarch` 保存基线，用页表断言确认原版会立即复制。改动后用相同命令重跑 13 个原有用例，并检查父写、子写、多代 `fork`、只读页、跨页写回、分配失败与资源回收。

[RELY]

- `kern/mm/mmu.h` 定义 `PGSIZE`、`PTE_V`、`PTE_U`、`PTE_R` 和 `PTE_W`。`PTE_SOFT` 是 Sv39 的软件保留位掩码，可从中选择一位作为 `PTE_COW`。
- `struct Page.ref` 记录物理页映射引用。`get_pte(..., 0)` 查询现有页表项，`pte2page()` 取得页描述符。`page_insert()` 建立或替换映射，负责引用计数及 TLB 同步。解除用户映射后，最后一个引用释放时回收物理页。
- `struct mm_struct.pgdir` 是根页表。VMA 以 `vm_start`、`vm_end`、`vm_flags` 记录范围和权限。`user_mem_check()` 检查整个地址范围的 VMA 权限，并限制对栈底保护页的写入。
- `copy_mm()` 为普通 `fork` 创建独立用户地址空间，然后调用 `dup_mmap()`。失败时沿已有路径回收子进程的部分映射和页表。
- `struct trapframe` 的 `cause`、`tval`、`epc` 分别提供异常原因、故障地址和被中断的指令地址。用户态 store page fault 的原因为 `CAUSE_STORE_PAGE_FAULT`。
- `sys_wait()` 预检退出码缓冲区，`do_wait()` 通过 `copy_to_user()` 写回。写回成功后才摘除并释放待回收的子进程。

[GUARANTEE]

```c
/* kern/mm/pmm.c */
int copy_range(pde_t *to, pde_t *from, uintptr_t start, uintptr_t end);

/* kern/mm/vmm.c */
int dup_mmap(struct mm_struct *to, struct mm_struct *from);
int resolve_cow(struct mm_struct *mm, uintptr_t addr);
bool user_mem_mapped(struct mm_struct *mm, uintptr_t addr, size_t len, bool write);
bool copy_to_user(struct mm_struct *mm, void *dst, const void *src, size_t len);

/* kern/trap/trap.c */
void exception_handler(struct trapframe *tf);

/* kern/syscall/syscall.c */
static int sys_wait(uint64_t arg[]);
static int sys_exec(uint64_t arg[]);
```

在页表头文件声明 COW 标记。新增 `user/cowtest.c` 和 `tools/check_cow_pages.py`。文件内部辅助函数使用 `static`。`sys_exec()` 继续按原语义验证用户提供的可读数据。

[SPECIFICATION]

### `dup_mmap()` 与 `copy_range()`

- **Pre-Condition**　普通 `fork` 已提供相互独立的根页表。源 VMA 的范围合法且按页对齐，目标地址空间尚未发布。
- **Post-Condition**　目标 VMA 保留源范围和权限，已有用户映射在同一虚拟地址处共享对应物理页。每建立一个子映射增加一次引用。未映射的地址保持未映射。
- **Case 1**　源页原本可写时，父子两边都撤销写权限并设置 COW 标记。降权完成后，父进程的 TLB 与页表权限一致。
- **Case 2**　源页已标记 COW 时延续该状态。真正只读的源映射保留只读属性。
- **Case 3**　VMA 或页表分配失败时返回错误。目标中已建立的映射都归属于已登记的 VMA，可由既有清理路径释放。父进程仍能读写原本允许写入的页。

### `resolve_cow()` 与 `exception_handler()`

- **Pre-Condition**　`resolve_cow()` 接收待写入的用户地址。能够解除 COW 的映射必须位于允许写入的 VMA，且叶 PTE 有效，允许用户读，处于带 COW 标记的只读状态。
- **Post-Condition**　成功时写入者得到可写、无 COW 标记的映射。其他进程仍看到旧值。非法地址或权限错误返回 `-E_INVAL`，物理页分配失败返回 `-E_NO_MEM`，原映射及内容保留。
- **Case 1**　物理页仍被多个映射引用时，写入者取得同内容的新物理页，旧页引用数减一。
- **Case 2**　映射只持有最后一个引用时，在原物理页上恢复写权限。
- **Case 3**　用户态写页故障处理成功时，`exception_handler()` 保留 `epc` 以重试写指令。处理失败时继续执行既有用户异常退出逻辑。
- **Requirements**　在单 hart 执行条件下保护引用计数检查和页表更新。更新后的权限通过 TLB 同步生效，用户态 `ecall` 沿用原有处理。

### `user_mem_mapped()`、`copy_to_user()` 与系统调用入口

- **Pre-Condition**　系统调用传入地址和长度。写回以调用者当前地址空间为目标，缓冲区可以跨页。
- **Post-Condition**　预检检查地址溢出、VMA 权限及范围覆盖的实际用户映射。读检查要求实际可读。写检查接受实际可写的页或具备合法写权限的 COW 页。
- **Case 1**　全部目标页能够写入时，先准备各页的映射，再写入完整数据。共享页的其他持有者保留原值。
- **Case 2**　存在非法页或准备可写映射失败时，`copy_to_user()` 返回失败，目标缓冲区不出现部分写入。`waitpid` 保留待回收的子进程，调用者可以用合法地址重试。
- **Requirements**　缓冲区预检不分配页面。`sys_exec()` 保留对名称和 ELF 内容的可读映射检查，`sys_wait()` 保留空退出码指针的既有语义。
````

#### 实现迭代过程

##### 1. 用两页数据区分立即复制和写时复制

原版运行 `make grade GDB=gdb-multiarch` 得到 `130/130`。立即复制也能让父子进程读到各自的值，因此 `user/cowtest.c` 另外设置了两个按 4096 字节对齐的数据页，在 `fork` 前分别写入 11 和 22。`tools/check_cow_pages.py` 在进程尚未改写这两页时读取父子页表。基线中父进程的两个物理页号为 525490、525491，子进程读到 525505、525506，脚本在第一个共享断言处报告 `fork should share both data pages`。

改用 COW 后，同一用例得到下表。每格依次给出物理页号、写权限状态和引用数，W 表示可写，COW 表示只读且带 COW 标记。

| 观测时刻 | 第一页 | 第二页 |
| --- | --- | --- |
| 父进程调用 `fork` 前 | 525491，W，1 | 525492，W，1 |
| `fork` 后，父子页表一致 | 525491，COW，2 | 525492，COW，2 |
| 子进程将第一页写为 33 | 525506，W，1 | 525492，COW，2 |
| 子进程将第一页再写为 34 | 525506，W，1 | 525492，COW，2 |
| 子进程退出，父进程读到 11 和 22 | 525491，COW，1 | 525492，COW，1 |
| 父进程将第一页写为 44 | 525491，W，1 | 525492，COW，1 |

子进程第一次写才换到物理页 525506，第二次写沿用该页。第二页始终指向 525492。子进程退出后，父进程在原页 525491 恢复写权限。

##### 2. 检查内核写回和失败后的映射

跨页用例让一个子进程持续检查旧值，另一个子进程以 `0x12345678` 退出。父进程先用代码页地址和只有前两个字节位于用户栈内的缓冲区调用 `waitpid`，两次均得到 `-E_INVAL`，后一个缓冲区原有的两字节保持不变。随后把目标换到两个有效页的交界处，重试取回同一个子进程的退出码。第一页末尾为 `78 56`，第二页开头为 `34 12`。GDB 记录到父进程的第二页由共享的 525492 换为私有的 525509，观察进程仍读到旧值。

连续两次 `fork` 后，祖孙三代对两个测试页的引用数均为 3。另两组检查在分配子页表和分配首次写所需的私有页时分别注入失败。前者使 `fork` 返回 `-E_NO_MEM`，已建立的子映射得到清理，父进程仍可写原页。后者使写入的子进程以 `-E_KILLED` 退出，父进程读到的值仍为 77。对只读代码页、未映射地址和栈底保护页的写入也都按非法访问处理。

##### 3. 最终运行结果

`make build-cowtest` 构建专测镜像后，GDB 脚本通过了编号 0 至 12 的全部检查点，QEMU 随后输出 `cowtest pass.` 和 `init check memory pass.`。单独运行 `forktree` 时，GDB 记录到 31 个不同的用户进程以状态 0 退出。`waitkill` 输出 `kill parent ok.` 和 `kill child1 ok.`。最后用与基线相同的命令重跑原版 13 个用例，结果为 `Total Score: 130/130`。

### 分支任务：gdb 调试系统调用以及返回

**负责人：** 2411268-黄泽恺

#### 调试目的

跟踪 `exit` 用户程序通过 `cprintf` 发起的一次 `SYS_putc('I')`。在用户态执行 `ecall` 前记录系统调用号、字符参数和栈指针，再用宿主机 GDB 观察 QEMU 如何模拟陷入与返回，用 RISC-V GDB 验证 ucore 的切栈、系统调用分发和用户态续执行。我们的主要目的是观察到系统调用的完整流程。

#### 调试过程

##### 1. 启动 QEMU，连接两个 GDB

在虚拟机中打开三个终端，分别运行 QEMU，宿主机 GDB 和 RISC-V GDB，这一步和 Lab2 的观察页表地址翻译一致。

本次实验需要在 RISC-V GDB，也就是终端③输入 `add-symbol-file obj/__user_exit.out` 并确认，使 GDB 能解析 `user/libs/syscall.c` 中的断点。

![三终端启动 QEMU、附加宿主机 GDB 与加载用户态符号](images/lab5-gdb-01-three-terminals.png)

*图 1　左侧为 QEMU 控制台，中间为宿主机 GDB，右侧为 RISC-V GDB。*

##### 2. 停在用户态 `ecall` 前

在终端③用 `b user/libs/syscall.c:18` 设置断点，执行 `continue` 后停在内联汇编附近。用 `x/12i $pc` 查看汇编，再用 `si` 逐步走到 `0x800102` 的 `ecall` 前。此时 `a0=0x1e`，对应调用号 30，即 `SYS_putc`。第一个参数 `a1=0x49` 对应字符 `I`，用户栈指针为 `0x7ffffe40`。

![用户态 ecall 前的指令与寄存器](images/lab5-gdb-02-user-ecall.png)

*图 2　用户态系统调用封装装载参数后，停在 `0x800102` 的 `ecall`。*

##### 3. 观察 QEMU 异常和 ucore 处理调用

在终端②按 `Ctrl+C` 暂停 QEMU 进程，设置 `b helper_raise_exception if exception == 8`，再输入 `continue`。回到终端③执行一次 `si`，终端②在 QEMU 的 vCPU 线程命中断点。宿主机 GDB 显示 `exception=8`、`env->pc=0x800102`、`env->priv=0`，以及 `env->gpr[10]=0x1e`、`env->gpr[11]=0x49`。其中 `8` 是 RISC-V 的 U 态环境调用异常编号，`30` 则是 ucore 的系统调用号。

再用 `tb riscv_cpu_do_interrupt thread 3` 跟踪同一 vCPU 线程。结合本地 QEMU 的 `target/riscv/cpu_helper.c`，同步异常按 `medeleg` 判断委托。委托到 S 态时，QEMU 把当前 PC 保存到 `sepc`，将异常编号写入 `scause`，再把 PC 设到 `stvec` 的基址并切到 S 态。图 1 中 OpenSBI 打印的 `MEDELEG` 值为 `0xf0b509`，其第 8 位为 1。

![宿主机 GDB 捕获用户态环境调用异常](images/lab5-gdb-03-qemu-ecall.png)

*图 3　QEMU 异常 helper 中的 PC、特权级和参数，以及随后设置的异常交付断点。*

恢复终端②运行后，终端③结束此前的单步，停在 `0xffffffffc0200d98 <__alltraps>`。执行入口的 `csrrw sp,sscratch,sp` 前，`sp=0x7ffffe40`，`sscratch=0xffffffffc04af000`。执行后两者互换，ucore 开始使用内核栈保存 trapframe。

接着用 `tb kern/syscall/syscall.c:syscall` 停在内核分发函数，读到 `current->tf->epc=0x800106`、`gpr.a0=0x1e` 和 `gpr.a1=0x49`。这是因为 `exception_handler()` 在识别 `CAUSE_USER_ECALL` 后，先将 trapframe 的 `epc` 加 4 再调用 `syscall()`。内核根据保存的 `a0` 选择 `sys_putc()`，取 `a1` 中的字符传给 `cputchar()`，并把处理函数返回的 0 写回 trapframe 的 `a0`。

![内核异常入口的换栈与系统调用分发参数](images/lab5-gdb-04-kernel-trap-syscall.png)

*图 4　单步前后 `sp` 与 `sscratch` 互换。*

##### 4. 观察 `sret` 返回用户态

在终端③用 `disassemble __trapret, forkrets` 找到 `sret`，再用 `hb *0xffffffffc0200e68` 设置硬件断点。命中时，`RESTORE_ALL` 已经恢复寄存器。现场读到 `sepc=0x800106`、`sstatus.SPP=0`、`a0=0` 和 `sp=0x7ffffe40`。其中 `sepc` 对应这次 `ecall` 的下一条指令，`SPP=0` 表示将返回 U 态。

![执行 sret 前的返回地址、SPP 与寄存器](images/lab5-gdb-05-before-sret.png)

*图 5　客体停在 `__trapret` 中的 `sret` 前，用户栈和返回值已恢复。*

在终端②用 `tb helper_sret` 设置临时断点并继续运行，再在终端③执行一次 `si`。终端②命中时，`env->priv=1`，`env->sepc=0x800106`。继续跟到 `riscv_cpu_set_mode()`，看到参数 `newpriv=0`。执行 `finish` 回到 `helper_sret()` 后，`env->priv` 变为 0。本地 `target/riscv/op_helper.c` 显示，`helper_sret()` 从 `sepc` 取返回地址，从 `SPP` 取目标特权级，并用 `SPIE` 恢复 `SIE`，随后切换特权级并返回目标 PC。

![宿主机 GDB 验证 helper_sret 将特权级从 S 态切到 U 态](images/lab5-gdb-06-qemu-sret.png)

*图 6　`helper_sret()` 入口的 `priv=1`。`riscv_cpu_set_mode()` 返回后，`priv=0`。*

在终端②继续运行后，终端③停在用户库的 `0x800106`，当前指令为 `sd a0,28(sp)`。此时 `a0=0`，`sp=0x7ffffe40`，与 `sret` 前恢复的值一致。这条 `sd` 随后会把返回值存到用户栈。由客体 PC、栈指针及图 6 的特权级变化，可以确认同一次调用完成了 U 态进入 S 态、内核处理和返回 U 态的全过程。

![sret 后用户库继续执行并保留系统调用返回值](images/lab5-gdb-07-user-return.png)

*图 7　终端③恢复到 `ecall` 后的第一条用户态指令，返回值为 0。*

#### TCG 指令翻译及其与 Lab2 的联系

QEMU 的 TCG 将客体指令译成中间操作，再生成宿主机可执行代码，并以翻译块为单位执行。本地 `target/riscv/insn_trans/trans_privileged.c.inc` 中，`trans_ecall()` 调用 `generate_exception()`。后者生成同步客体 PC 和调用异常 helper 的操作，结束当前翻译块。生成的代码运行时，`helper_raise_exception()` 设置异常编号并退出到 CPU 执行循环，随后由 `riscv_cpu_do_interrupt()` 更新模拟的 CSR 和特权级。`trans_sret()` 则生成对 `helper_sret()` 的调用，将 helper 返回的地址用作新的客体 PC，并退出当前翻译块。图 3 和图 6 的 GDB 断点观测的是这些生成的代码执行时进入的 C helper。

Lab2 的访存调试也经过 TCG。客体访存指令先译为宿主机侧的执行代码，运行到访存操作时再查询 QEMU 的软件 TLB，未命中时根据客体页表完成虚拟地址到物理地址的转换。两次实验都可以在客体 GDB 定位触发操作的指令，再切到宿主机 GDB 观察 QEMU 对应的实现。Lab2 关注访存时的地址转换，本次关注同步异常与特权级切换。

---

## 五、测试与验证

在项目的 `code` 目录下执行 `make qemu`，检查内核启动和默认用户程序的运行情况。随后执行 `make grade`，检查异常处理、用户程序装载、系统调用和进程管理等功能。

### 5.1 内核启动与用户程序运行

![make qemu 启动后的 OpenSBI 输出](images/lab5-qemu-01-opensbi.png)

*图 8　OpenSBI 在 QEMU 的单 hart RISC-V 平台上启动，随后将执行权交给位于 `0x80200000` 的内核入口，进入 S 态。*

![内核自检与默认 exit 用户程序的运行输出](images/lab5-qemu-02-exit.png)

*图 9　内核从设备树识别出 128 MB 物理内存，通过物理页分配、启动页表和虚拟内存管理自检，并初始化时钟中断。*

默认用户程序 `exit` 以 PID 2 启动，并通过 `fork()` 创建 PID 3 的子进程。输出中的 `waitpid 3 ok.` 表明父进程成功等待并回收了子进程。随后控制台打印 `exit pass.` 和 `all user-mode processes have quit.`，表明默认用例已执行完毕。

### 5.2 自动评分结果

![make grade 的 13 个用例和 130/130 总分](images/lab5-grade-130-of-130.png)

*图 10　`make grade` 的 13 个用例均通过结果和输出检查，总分为 **130/130**。*

其中，`yield` 和 `spin` 分别检查主动让出与时钟抢占下的进程控制，`exit` 检查退出码传递与等待回收，`forktest` 检查批量创建并回收子进程后的内存状态。

---

## 六、实验总结与收获

### 对操作系统的理解

#### 6.1 本实验的重要知识点及其与 OS 原理的联系

| 知识点 | 本实验中的体现 | 与 OS 原理的联系及差异 |
|---|---|---|
| 特权级与系统调用 | `ecall` 进入 S 态，异常入口使用 `sscratch` 换栈，`syscall()` 按调用号分发，`sret` 恢复用户现场。 | 硬件提供受控的特权级切换，内核约定传参方式并校验用户地址。双重 GDB 中观察到的异常号 8 由 CPU 解释，调用号 30 由内核解释为 `SYS_putc`。 |
| 进程映像与执行现场 | `load_icode()` 建立用户页表并设置 ELF 入口和用户栈。`fork` 保留父子的返回位置，通过 `a0` 区分返回值。 | 地址空间描述程序可以访问的内存，`trapframe` 决定从哪里继续执行。`exec` 可以更换地址空间和运行入口，同时保留进程的 PID。 |
| 阻塞、唤醒与资源回收 | `do_wait()` 在临界区内检查子进程并发布 `WT_CHILD`。`do_exit()` 保存退出码、唤醒父进程，并由等待方回收 PCB 和内核栈。 | 检查和发布等待状态需要连贯完成，以免错过唤醒。僵尸态保留退出信息，也让正在使用的内核栈有机会在切换后安全释放。 |
| 调度与抢占 | `yield` 和用户态时钟中断设置 `need_resched`，由 trap 返回路径执行调度。 | 主动让出和时钟抢占对应不同的触发时机。`spin` 中子进程始终忙循环，需要时钟抢占才能让父进程重新获得 CPU。 |
| 写时复制与页表一致性 | 父子暂时共享原物理页。首次写入时，内核依据 VMA 权限、`PTE_COW` 和引用计数复制页面或恢复写权限。 | 写时复制把分配成本延后到实际写入时。页表改写后还要同步 TLB，确保缓存中的旧权限及时失效。 |

本实验使我们进一步理解了异常返回地址如何决定后续执行。首次装载时，返回地址是 ELF 的入口。普通系统调用处理后，返回地址前移到下一条指令。写时复制处理成功后，返回地址仍是发生故障的指令，以便在新的映射上重试。三条路径共用现场恢复代码，区别体现在内核为返回现场准备的 PC 和权限。

#### 6.2 OS 原理中重要、但本实验尚未完整涉及的知识点

1. **基于文件的程序装载、按需分页与页面置换。** 实验把用户 ELF 随内核镜像载入内存，装载时为可装入段主动分配页面。通用系统还需维护与文件关联的映射、在缺页时加载数据，以及在内存紧张时选择并换出页面。

2. **多核同步与跨核 TLB 失效。** 本实验以单 hart 运行，部分页表操作和进程状态更新依赖本地中断保护。多个核同时执行时，还要为共享数据建立跨核同步与内存顺序保证，并通知其他核使相关 TLB 项失效。

3. **复杂调度策略与完整信号机制。** 当前调度器沿进程链表查找下一项可运行进程，`kill` 以退出标志和唤醒实现终止。实际系统还需要在时间片、优先级、公平性和负载均衡之间作出安排，并支持信号屏蔽及用户处理函数。

### AI 协作开发的经验

本次实验沿用 `[PROMPT]`、`[RELY]`、`[GUARANTEE]` 和 `[SPECIFICATION]` 四段式框架。先确定要修改的调用链，再核对工程里的结构体、宏和函数签名，最后写出成功、失败和资源回收时应看到的状态。例如，`waitpid` 遇到非法写回地址后，改用合法地址仍应能够取得同一个退出码。这个验收条件同时约束用户指针检查和 PCB 回收的顺序。

联调时，我们用具体的状态变化核对 AI 给出的解释。`forktest` 打印通过信息后仍少了三个空闲物理页。通过给 SLOB 增加临时统计，确认三个页面均已完全空闲，只是仍由小块分配器持有。随后在两次基线统计前调用 `kmalloc_trim()`，将完全空闲的整页归还物理页分配器，再用原评分脚本检查。COW 扩展也采用同样的验证思路，通过页表断言直接核对共享、复制及权限恢复时机。

双重 GDB 调试中，AI 帮助我们区分客体断点与宿主机断点，并定位 QEMU 中处理 `ecall` 和 `sret` 的代码。客体侧曾将 `$sepc` 错输成 `$spec`，GDB 显示 `void`。更正后读到 `0x800106`，再用返回用户态时的实际 PC 复核。源码、寄存器和运行结果相互印证，才能将工具给出的解释写进实验结论。

---