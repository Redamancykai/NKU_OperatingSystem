# 功能模块一 · 用户态系统调用功能

### 负责人　黄子恒 2412414

[PROMPT]

**任务**　完成 RISC-V uCore Lab 5 的用户态系统调用功能。用户程序执行 `ecall` 后，内核识别异常、按调用号选择处理函数，并将结果写回用户寄存器。用现有的异常返回路径恢复用户程序执行。

**操作要求**　在当前仓库直接修改实际文件。在 `code/kern/trap/trap.c` 的模块一标记处更新 `exception_handler`，在 `code/kern/syscall/syscall.c` 中补齐分发表引用的九个处理函数和 `syscall`。保留模块一的 `lab5` 标记，把对应的 `YOUR CODE` 替换为学号 `2412414`。分页查看功能可在 `code/kern/mm/pmm.c` 补齐已有声明的 `print_pgdir`。进程管理入口用当前分支的实现和声明，`do_wait` 和 `do_execve` 的实现由模块二交付。评分脚本和测试代码用于验收。

**输出要求**　交付源码改动，说明实际执行的验证命令、结果和待联调项。

1. 在 WSL 的 `code/` 下执行 `make obj/kern/trap/trap.o obj/kern/syscall/syscall.o obj/kern/mm/pmm.o`。核对分发表引用的函数在使用前已声明或定义，且内核侧 `print_pgdir` 有定义。
2. 按 `tools/test_lab5.c` 中 `test_lab5_syscall` 的要求核对异常入口。对于 `SYS_getpid`，原 `epc = 0x1000`，调用后应为 `0x1004`，返回寄存器应得到当前 PID。调用号 `0`、未实现的表项及超出表长的编号应返回 `-E_INVAL`。如暂时只能检查源码或编译目标文件，在结果中标明实际验证方式。
3. 模块二接通后，运行 `make build-hello` 和 `make qemu`，观察 `hello pass.`，确认用户态字符输出、PID 返回和异常返回。用 `pgdir` 核对当前进程的用户映射，用 `badarg` 核对非法等待参数被拒绝后仍能用合法地址取回退出码，用 `exit`、`yield` 和 `forktest` 联调进程控制。最后使用当前工具链对应的 GDB 运行 `make grade`，本机可用 `make grade GDB=gdb-multiarch`。记录实际通过的用例。如果整核链接仍缺少模块二的函数，指出具体缺失符号。

[RELY]

- **异常现场**　`code/kern/trap/trap.h` 中 `struct trapframe` 的 `cause` 是异常原因，`epc` 是返回地址，`gpr.a0`–`gpr.a5` 和 `gpr.sp` 保存对应的通用寄存器。用户态 `ecall` 的异常原因为 `CAUSE_USER_ECALL`，定义在 `code/libs/riscv.h`。正常入口 `trap()` 已将当前异常现场放入 `current->tf`，并在分发之后处理 `PF_EXITING` 及 `need_resched`。评分中的直接调用也会设置 `current->tf`。
- **调用号与参数 ABI**　`code/libs/unistd.h` 定义 `SYS_*`，`code/user/libs/syscall.c` 按 `a0` 放调用号、`a1`–`a5` 放参数、`a0` 取结果的约定发起调用。内核已有按编号指定下标的 `syscalls[]`，其中存在空槽，`NUM_SYSCALLS` 表示表长。错误码使用 `code/libs/error.h`。
- **进程管理和输出**　`code/kern/process/proc.h` 声明 `current`、`do_exit`、`do_fork`、`do_wait`、`do_execve`、`do_yield` 和 `do_kill`。普通 `fork()` 使用 `clone_flags == 0`，由已有 `do_fork` 返回子 PID，并为子进程准备 `a0 == 0` 的现场。`code/libs/stdio.h` 声明 `void cputchar(int c)`。
- **用户内存**　`code/kern/mm/vmm.h` 提供 `bool user_mem_check(struct mm_struct *mm, uintptr_t start, size_t len, bool write)` 和用户内存复制接口。`current->mm` 指向当前用户地址空间，`mm->pgdir` 是其根页表的内核虚拟地址。`user_mem_check` 核对 VMA 范围及权限，实际访问还需有效的用户页映射。可用 `get_pte(mm->pgdir, va, 0)` 只读查询本实验使用的 4 KiB 用户页。
- **页表查看**　`code/kern/mm/pmm.h` 已声明 `void print_pgdir(void)`，当前内核缺少定义。`mmu.h` 提供 Sv39 页表索引和 `PTE_V`、`PTE_U`、`PTE_R`、`PTE_W`、`PTE_X` 等标志位，`memlayout.h` 提供 `USERBASE` 和 `USERTOP`。用户程序 `code/user/pgdir.c` 通过用户库发起 `SYS_pgdir`。

[GUARANTEE]

```c
/* code/kern/trap/trap.c */
void exception_handler(struct trapframe *tf);

/* code/kern/syscall/syscall.c */
void syscall(void);
static int sys_exit(uint64_t arg[]);
static int sys_fork(uint64_t arg[]);
static int sys_wait(uint64_t arg[]);
static int sys_exec(uint64_t arg[]);
static int sys_yield(uint64_t arg[]);
static int sys_kill(uint64_t arg[]);
static int sys_getpid(uint64_t arg[]);
static int sys_putc(uint64_t arg[]);
static int sys_pgdir(uint64_t arg[]);

/* code/kern/mm/pmm.c，补齐已有公开声明的依赖 */
void print_pgdir(void);
```

保持上述接口签名及现有调用号。额外辅助函数使用 `static`，限定在所属源文件内。

[SPECIFICATION]

### 异常入口与分发

**`exception_handler`**

- **Pre-Condition**　`tf` 是有效的异常现场。进入用户系统调用分支时，`current->tf` 与传入的 `tf` 指向同一个现场。
- **Post-Condition · 用户系统调用**　命中 `CAUSE_USER_ECALL` 时，先将 `tf->epc` 加 `4`，再调用一次 `syscall()`。若调用返回，直接结束该异常分支。这样普通调用从下一条用户指令继续，`fork` 复制的子进程现场也具有已经前移的 `epc`。成功的 `exec` 可以由模块二设置新的用户入口。
- **Requirements**　先识别 `CAUSE_USER_ECALL`，再进入原来的异常处理逻辑。其他异常沿用现有分支，包括 S 态断点和非法指令的处理。复用现有 `trap()` 与 `sret` 返回路径。

**`syscall`**

- **Pre-Condition**　`current->tf` 保存本次调用的现场，其中 `gpr.a0` 是调用号，`gpr.a1` 至 `gpr.a5` 是五个入参槽。
- **Post-Condition · 合法调用**　按顺序提取五个参数，调用分发表对应函数。处理函数返回时，将其结果写到该调用现场的 `gpr.a0`，正确保留负错误码的符号。
- **Post-Condition · 非法调用**　在索引前以寄存器原始宽度检查调用号是否小于 `NUM_SYSCALLS`。对越界编号和空槽，将 `-E_INVAL` 写入 `gpr.a0` 并返回。高位非零的编号不能因截断变成合法编号。
- **Requirements**　`epc` 由异常入口推进。分发层负责取参、查表和写回结果，具体进程状态由各处理函数调用的内核入口管理。

### 常规系统调用

**Pre-Condition**　`arg[0]` 至 `arg[4]` 分别对应 `a1` 至 `a5`。每个函数只读取自身需要的参数。

| 函数 | Post-Condition |
|---|---|
| `sys_exit` | 将 `arg[0]` 转为 `int` 退出码，交给 `do_exit`。成功退出的进程不会返回用户程序。 |
| `sys_fork` | 用 `clone_flags = 0`、`current->tf->gpr.sp` 和 `current->tf` 调用 `do_fork`。直接返回子 PID 或错误码，子端的返回值由已有进程创建逻辑设置。 |
| `sys_yield` | 调用 `do_yield()` 并返回其结果。调度由现有异常返回路径根据重调度标记触发。 |
| `sys_kill` | 将 `arg[0]` 转为 `int` PID，调用 `do_kill` 并返回其结果。 |
| `sys_getpid` | 返回 `current->pid`。 |
| `sys_putc` | 将 `arg[0]` 按 `int` 传给 `cputchar`，随后返回 `0`。 |
| `sys_pgdir` | 调用内核 `print_pgdir()`，随后返回 `0`。 |

**`print_pgdir` 的依赖规格**　以当前进程的 `mm->pgdir` 为根，只读查看 `[USERBASE, USERTOP)` 内的有效用户叶映射。输出字段为用户虚拟地址范围及读、写、执行权限。区分非叶页表项和叶映射，逐级遍历时跳过无效项。没有当前用户地址空间或根页表时安全返回。

### 读写用户指针的系统调用

**`sys_wait`**

- **Pre-Condition**　`arg[0]` 是 PID，`arg[1]` 是用于保存退出码的可选用户地址。
- **Post-Condition**　PID 转为 `int`。结果指针为 `NULL` 时允许等待并忽略退出码。对于非空指针，进入 `do_wait` 前核对整个 `sizeof(int)` 范围属于当前用户地址空间、可写且具有有效用户映射。无效地址返回 `-E_INVAL`。合法参数交给 `do_wait(pid, code_store)`，透传其结果。
- **Requirements**　对用户地址的检查在等待或回收动作之前完成。进程筛选、睡眠、退出码写入和资源回收由 `do_wait` 完成。

**`sys_exec`**

- **Pre-Condition**　四个参数顺序为 `name`、`len`、`binary`、`size`，与 `do_execve(const char *name, size_t len, unsigned char *binary, size_t size)` 一致。
- **Post-Condition**　按接口类型转换参数。名称按显式长度 `len` 处理，`len == 0` 时跳过名称内存访问。对需要读取的名称及 ELF 缓冲区，检查地址加长度的溢出，并核对整个区间在当前用户地址空间内可读且已映射。ELF 缓冲区长度为零或用户范围无效时返回 `-E_INVAL`。合法参数交给 `do_execve`，透传返回值。
- **Requirements**　分发层负责参数校验，ELF 解析、用户数据的生命周期、地址空间替换及新 `trapframe` 由模块二处理。联调时核对 `do_execve` 在释放旧地址空间前已安全取得仍需读取的名称和 ELF 数据。内核启动首个程序时使用模块二的 `kernel_execve` 路径。


# 功能模块二 · 创建并加载第一个用户进程

### 负责人　黄子恒 2412414

[PROMPT]

**任务**　完成 RISC-V uCore Lab 5 的首个用户进程启动和等待回收功能。让 `initproc` 创建运行 `user_main` 的内核线程，由该线程加载内嵌的用户 ELF，经 `sret` 进入 U 态。用户进程退出后，父进程可以等待、取得退出码并回收子进程。

**操作要求**　直接修改当前仓库的 `code/kern/process/proc.c`。实现 `load_icode`、`do_execve`、`kernel_execve`、`user_main`、`do_wait`，更新 `init_main`。复用已迁入的 `alloc_proc`、`kernel_thread`，将它们作为联调复核项。保留模块二的 `lab5` 标记，完成对应位置的实现或复核后将 `YOUR CODE` 换为 `2412414`。沿用模块一的系统调用入口、模块三的进程创建和模块四的退出及唤醒接口。使用现有评分代码验收，保留 `proc_init` 和 `init_main` 的签名及评分注入点。

**输出要求**　交付源码和实际验证结果。依次检查装载、执行、等待和回收。

1. 在 WSL 的 `code/` 下执行 `make obj/kern/process/proc.o` 和 `make`，确认模块一引用的 `do_wait`、`do_execve` 正常链接。
2. 执行 `make build-hello` 和 `make qemu`。核对测试程序实际被选中，用户程序能输出 `hello pass.` 并退出，`initproc` 能回收子进程。用 `testbss` 核对 BSS 初值，用 `pgdir` 核对用户页和栈的权限。
3. 用 `exit`、`badarg` 和 `forktest` 验证退出码、非法等待参数和多子进程回收。用 `waitkill` 核对正在等待的进程收到终止请求后的行为。运行 `make grade GDB=gdb-multiarch` 并记录各项结果，列明剩余失败的触发条件和涉及的接口。直接入口或资源失败路径如仅做过代码检查，应注明验证方式。

[RELY]

- **进程创建与切换**　`proc_init` 已创建 `idleproc` 和运行 `init_main` 的 `initproc`。`alloc_proc` 会清零 PCB、初始化链表节点并设置启动页表物理地址。`kernel_thread` 用 `SSTATUS_SPP` 和 `SSTATUS_SPIE` 准备首次进入 S 态的现场，并复用 `do_fork`。`copy_thread` 把 `trapframe` 放在子进程内核栈顶部，`forkrets(tf)` 会切到该现场并进入 `__trapret`。
- **ELF 与构建目标**　`code/libs/elf.h` 定义 `struct elfhdr`、`struct proghdr`、`ELF_MAGIC`、`ELF_PT_LOAD` 和段权限标志。`tools/user.ld` 定义本实验用户程序的链接布局。现有 `KERNEL_EXECVE` 和 `KERNEL_EXECVE2` 提供程序名、二进制起始符号和长度。`make build-<程序>` 通过 `TEST`、`TESTSTART`、`TESTSIZE` 指定要启动的用户程序。
- **地址空间**　`mm_create` 和 `setup_pgdir` 建立带有内核映射的新根页表，`mm_map` 登记用户 VMA，`pgdir_alloc_page` 分配并映射用户页。`mm->pgdir` 是内核虚拟地址，`current->pgdir` 存储供 `satp` 使用的物理地址。用 `PADDR` 转换，沿用 `lsatp`、`flush_tlb` 和引用计数接口。`exit_mmap` 要求 `mm_count(mm) == 0`，随后可用 `put_pgdir` 和 `mm_destroy` 释放根页表、VMA 及 `mm`。
- **用户数据与进程名**　模块一的 `sys_exec` 和 `sys_wait` 已检查用户缓冲区的 VMA、权限及实际页映射。`copy_from_user` 和 `copy_to_user` 可用于带范围检查的复制。`set_proc_name` 从输入读取固定的 `PROC_NAME_LEN` 字节，调用前可先准备足长、已清零的内核缓冲区。`alloc_pages`、`page2kva` 和 `free_pages` 可用于容量按页计算的 ELF 临时缓冲区。
- **父子进程与回收**　`current->cptr` 指向最年轻的子进程，`optr` 指向较年长的兄弟。`do_exit` 释放用户地址空间、记录 `exit_code`、置为 `PROC_ZOMBIE` 并唤醒以 `WT_CHILD` 等待的父进程，还会把孤儿移交给 `initproc`。`do_kill` 设置 `PF_EXITING` 并唤醒可中断等待者。`unhash_proc`、`remove_links`、`put_kstack`、`kfree` 用于回收剩余资源，`remove_links` 同时更新父子关系、全局链表和 `nr_process`。
- **复核依据**　`tools/test_lab5.c` 检查 `do_wait(-1, NULL) == -E_BAD_PROC`。`tools/grade.sh` 检查 `all user-mode processes have quit.` 和 `init check memory pass.`。`nr_free_pages()` 统计物理空闲页，当前 SLOB 会保留已扩展的分配器页，且 `kallocated()` 的底层计数目前固定返回 `0`。排查回收时应结合进程状态、页表释放和分配器保留情况判断。

[GUARANTEE]

```c
/* code/kern/process/proc.c */
static int load_icode(unsigned char *binary, size_t size);
int do_execve(const char *name, size_t len, unsigned char *binary, size_t size);
static int kernel_execve(const char *name, unsigned char *binary, size_t size);
static int user_main(void *arg);
int do_wait(int pid, int *code_store);
static int init_main(void *arg);
```

沿用 `proc.h` 声明的公开接口。必要的辅助函数在 `proc.c` 内使用 `static`。保留 `alloc_proc()` 和 `kernel_thread()` 的原有实现，依据联调结果做必要的局部调整。

[SPECIFICATION]

### 加载并进入用户态

**`load_icode`**

- **Pre-Condition**　调用方已准备可在内核中读取的 ELF 数据和有效的 `current->tf`。当前进程尚未安装新的用户地址空间。
- **Post-Condition · ELF 装载成功**　校验 ELF 头、程序头数组和每个 `ELF_PT_LOAD` 的文件范围、内存范围及权限。在检查越界与算术溢出后，按 `p_va`、`p_offset`、`p_filesz`、`p_memsz` 装载数据。处理首尾非页对齐的段，清零 BSS 及新增页中未被 ELF 文件填充的字节。根据段标志设置用户页和 VMA 的读、写、执行权限。对本实验不支持的重叠布局返回错误，避免重叠 VMA 触发内核断言。
- **Post-Condition · 用户栈和执行现场**　建立 `[USTACKTOP - USTACKSIZE, USTACKTOP)` 的用户栈 VMA，显式映射启动所需的栈页，保留栈底保护页。确认 `e_entry` 位于可执行用户映射中。把 `current->tf->epc` 设为 ELF 入口、`gpr.sp` 设为 `USTACKTOP`，清除 `SSTATUS_SPP` 和现场中的 `SSTATUS_SIE`，设置 `SSTATUS_SPIE`。装载全部成功后再建立 `mm` 引用、设置 `current->mm` 和 `current->pgdir` 并切换页表，返回 `0`。确保新页表转换和新写入指令在执行前完成必要的同步。
- **Post-Condition · 失败**　非法 ELF 返回 `-E_INVAL_ELF`，资源耗尽返回 `-E_NO_MEM`。释放本次建立的用户页映射、下级页表、根页表及 VMA，避免把部分装载的地址空间或执行现场发布给当前进程。

**`do_execve`**

- **Pre-Condition**　当前进程及其异常现场有效。内核启动路径传入内嵌 ELF，用户调用路径传入由 `sys_exec` 检查过的用户范围。名称按 `len` 读取，`len == 0` 时使用空名称。
- **Post-Condition · 准备和替换**　先按 `PROC_NAME_LEN` 限制复制名称至清零的内核缓冲区。用户 ELF 在旧地址空间解除前需取得可继续读取的内核副本。校验分配长度和按页取整后的容量，并在所有返回路径释放临时缓冲区。处理旧 `mm` 时先切到启动页表，再解除当前进程持有的引用，仅在最后一个引用释放时销毁旧映射。随后调用 `load_icode`，成功后更新进程名并返回 `0`。
- **Post-Condition · 失败**　替换前发现参数无效或复制失败，返回错误并保留原映像。开始替换后若装载失败，按进程退出路径结束已失去可运行映像的用户进程。内核启动路径可把错误返回给 `kernel_execve` 的调用方处理。

**`kernel_execve`**

- **Pre-Condition**　当前正在 S 态运行的过渡线程拥有有效的内核栈，传入的名称和内嵌二进制可由内核读取。
- **Post-Condition**　在当前线程内核栈顶部准备有效 `trapframe` 并交给 `do_execve`。成功时将新现场交给 `forkrets`，经 `__trapret` 和 `sret` 从入口地址开始在 U 态执行。失败时向过渡线程返回错误。普通用户态 `exec` 继续复用它自身的系统调用返回路径。

**`user_main`**

- **Pre-Condition**　由 `init_main` 通过 `kernel_thread` 创建并首次在 S 态运行。
- **Post-Condition**　编译时定义了 `TEST` 时使用 `KERNEL_EXECVE2(TEST, TESTSTART, TESTSIZE)` 选择对应程序，否则通过 `KERNEL_EXECVE(exit)` 启动指导书使用的默认用户程序。装载成功后进入用户态，失败时报告程序名和错误并结束该过渡线程。

### 启动与回收

**`do_wait`**

- **Pre-Condition**　当前进程是等待者。`pid > 0` 表示指定子进程，`pid == 0` 表示任意子进程。`code_store == NULL` 表示忽略退出码。
- **Post-Condition · 无匹配子进程**　负 PID、目标不存在、目标并非当前进程的子进程，或等待任意子进程时已无子进程，返回 `-E_BAD_PROC`。
- **Post-Condition · 子进程尚未退出**　在本地中断保护下查询子进程并把当前进程置为 `PROC_SLEEPING`、`WT_CHILD`，通过 `schedule` 让出 CPU。唤醒后重新扫描，处理 `PF_EXITING` 时沿用 `do_exit(-E_KILLED)`。扫描与设置等待状态之间不得丢失子进程退出唤醒。
- **Post-Condition · 找到僵尸子进程**　若需要退出码，在回收前通过现有安全复制接口写入 `code_store`。写入失败则返回 `-E_INVAL`，该子进程仍可被再次等待。写入成功或调用方忽略退出码时，在临界区移除 PID 哈希和进程链表、更新亲属关系，再释放内核栈和 PCB，返回 `0`。同一子进程只回收一次。

**`init_main`**

- **Pre-Condition**　当前运行者是 `initproc`，进程表和内存管理已经初始化。
- **Post-Condition**　记录资源基线，创建运行 `user_main` 的内核线程，并循环用 `do_wait(0, NULL)` 等待和回收子进程，包括后来由 `do_exit` 移交的孤儿。所有子进程收完后，确认 `initproc` 的子链表为空、进程登记数量恢复，并核对内存回收。满足检查条件后输出 `all user-mode processes have quit.` 和 `init check memory pass.`。之后在受保护的系统进程状态下让出 CPU，并继续允许时钟和评分流程运行。线程创建失败要报告实际错误。

**复核项**　编译和启动联调后，核对 `alloc_proc` 已初始化 `wait_state`、`exit_code`、`cptr`、`yptr` 和 `optr`，并确认 `kernel_thread` 创建的 `user_main` 先从 S 态执行，再通过 `kernel_execve` 进入 U 态。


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

# 扩展练习 Challenge

### 负责人：郑奕杰 2412677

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
