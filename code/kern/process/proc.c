#include <proc.h>
#include <kmalloc.h>
#include <string.h>
#include <sync.h>
#include <pmm.h>
#include <error.h>
#include <sched.h>
#include <elf.h>
#include <intr.h>
#include <vmm.h>
#include <trap.h>
#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include <unistd.h>

/* ------------- process/thread mechanism design&implementation -------------
(an simplified Linux process/thread mechanism )
introduction:
  ucore implements a simple process/thread mechanism. process contains the independent memory sapce, at least one threads
for execution, the kernel data(for management), processor state (for context switch), files(in lab6), etc. ucore needs to
manage all these details efficiently. In ucore, a thread is just a special kind of process(share process's memory).
------------------------------
process state       :     meaning               -- reason
    PROC_UNINIT     :   uninitialized           -- alloc_proc
    PROC_SLEEPING   :   sleeping                -- try_free_pages, do_wait, do_sleep
    PROC_RUNNABLE   :   runnable(maybe running) -- proc_init, wakeup_proc,
    PROC_ZOMBIE     :   almost dead             -- do_exit

-----------------------------
process state changing:

  alloc_proc                                 RUNNING
      +                                   +--<----<--+
      +                                   + proc_run +
      V                                   +-->---->--+
PROC_UNINIT -- proc_init/wakeup_proc --> PROC_RUNNABLE -- try_free_pages/do_wait/do_sleep --> PROC_SLEEPING --
                                           A      +                                                           +
                                           |      +--- do_exit --> PROC_ZOMBIE                                +
                                           +                                                                  +
                                           -----------------------wakeup_proc----------------------------------
-----------------------------
process relations
parent:           proc->parent  (proc is children)
children:         proc->cptr    (proc is parent)
older sibling:    proc->optr    (proc is younger sibling)
younger sibling:  proc->yptr    (proc is older sibling)
-----------------------------
related syscall for process:
SYS_exit        : process exit,                           -->do_exit
SYS_fork        : create child process, dup mm            -->do_fork-->wakeup_proc
SYS_wait        : wait process                            -->do_wait
SYS_exec        : after fork, process execute a program   -->load a program and refresh the mm
SYS_clone       : create child thread                     -->do_fork-->wakeup_proc
SYS_yield       : process flag itself need resecheduling, -- proc->need_sched=1, then scheduler will rescheule this process
SYS_sleep       : process sleep                           -->do_sleep
SYS_kill        : kill process                            -->do_kill-->proc->flags |= PF_EXITING
                                                                 -->wakeup_proc-->do_wait-->do_exit
SYS_getpid      : get the process's pid

*/

// the process set's list
list_entry_t proc_list;

#define HASH_SHIFT 10
#define HASH_LIST_SIZE (1 << HASH_SHIFT)
#define pid_hashfn(x) (hash32(x, HASH_SHIFT))

// has list for process set based on pid
static list_entry_t hash_list[HASH_LIST_SIZE];

// idle proc
struct proc_struct *idleproc = NULL;
// init proc
struct proc_struct *initproc = NULL;
// current proc
struct proc_struct *current = NULL;

static int nr_process = 0;

void kernel_thread_entry(void);
void forkrets(struct trapframe *tf);
void switch_to(struct context *from, struct context *to);

//lab4 请补充你在lab4中的代码

//lab5 function2 2412414 update alloc_proc
//LAB4 function2 2412414
// 申请并初始化一个 PCB，交给后续创建流程。
static struct proc_struct *
alloc_proc(void)
{
    // 申请一个 PCB。内存不足时，把失败交给调用方处理。
    struct proc_struct *proc = kmalloc(sizeof(*proc));
    if (proc == NULL)
    {
        return NULL;
    }

    // 清除旧数据，再填上有特殊含义的初值。
    memset(proc, 0, sizeof(*proc));   // 把整个 PCB 清零，避免留下旧数据。
    proc->state = PROC_UNINIT;        // 线程还在创建中，暂时不能被调度。
    proc->pid = -1;                   // 用 -1 表示还没有分配正式的 PID。
    proc->pgdir = boot_pgdir_pa;      // 记录启动根页表的物理地址，内核线程共享这份页表。
    // 先把两个链表节点设为独立状态，等创建完成后再登记。
    list_init(&proc->list_link);
    list_init(&proc->hash_link);
    return proc;
}


// set_proc_name - set the name of proc
char *
set_proc_name(struct proc_struct *proc, const char *name)
{
    memset(proc->name, 0, sizeof(proc->name));
    return memcpy(proc->name, name, PROC_NAME_LEN);
}

// get_proc_name - get the name of proc
char *
get_proc_name(struct proc_struct *proc)
{
    static char name[PROC_NAME_LEN + 1];
    memset(name, 0, sizeof(name));
    return memcpy(name, proc->name, PROC_NAME_LEN);
}

// set_links - set the relation links of process
static void
set_links(struct proc_struct *proc)
{
    list_add(&proc_list, &(proc->list_link));
    proc->yptr = NULL;
    if ((proc->optr = proc->parent->cptr) != NULL)
    {
        proc->optr->yptr = proc;
    }
    proc->parent->cptr = proc;
    nr_process++;
}

// remove_links - clean the relation links of process
static void
remove_links(struct proc_struct *proc)
{
    list_del(&(proc->list_link));
    if (proc->optr != NULL)
    {
        proc->optr->yptr = proc->yptr;
    }
    if (proc->yptr != NULL)
    {
        proc->yptr->optr = proc->optr;
    }
    else
    {
        proc->parent->cptr = proc->optr;
    }
    nr_process--;
}

// get_pid - alloc a unique pid for process
static int
get_pid(void)
{
    static_assert(MAX_PID > MAX_PROCESS);
    struct proc_struct *proc;
    list_entry_t *list = &proc_list, *le;
    static int next_safe = MAX_PID, last_pid = MAX_PID;
    if (++last_pid >= MAX_PID)
    {
        last_pid = 1;
        goto inside;
    }
    if (last_pid >= next_safe)
    {
    inside:
        next_safe = MAX_PID;
    repeat:
        le = list;
        while ((le = list_next(le)) != list)
        {
            proc = le2proc(le, list_link);
            if (proc->pid == last_pid)
            {
                if (++last_pid >= next_safe)
                {
                    if (last_pid >= MAX_PID)
                    {
                        last_pid = 1;
                    }
                    next_safe = MAX_PID;
                    goto repeat;
                }
            }
            else if (proc->pid > last_pid && next_safe > proc->pid)
            {
                next_safe = proc->pid;
            }
        }
    }
    return last_pid;
}






// forkret -- the first kernel entry point of a new thread/process
// NOTE: the addr of forkret is setted in copy_thread function
//       after switch_to, the current proc will execute here.
static void
forkret(void)
{
    forkrets(current->tf);
}

// 准备第一次切换时要恢复的寄存器现场。
static void
copy_thread(struct proc_struct *proc, uintptr_t esp, struct trapframe *tf)
{
    // 在子线程内核栈顶留出空间，把临时中断帧复制进去。
    proc->tf = (struct trapframe *)(proc->kstack + KSTACKSIZE) - 1;
    *proc->tf = *tf;
    // 把子线程的返回值设为 0。
    proc->tf->gpr.a0 = 0;
    // 设置 sret 之后实际使用的栈指针。未提供 esp 时，从中断帧起始地址向低地址用栈。
    proc->tf->gpr.sp = esp != 0 ? esp : (uintptr_t)proc->tf;

    // 让 switch_to 恢复后先进入 forkret。此时的 sp 指向中断帧，方便恢复寄存器。
    proc->context.ra = (uintptr_t)forkret;
    proc->context.sp = (uintptr_t)proc->tf;
}

// hash_proc - add proc into proc hash_list
static void
hash_proc(struct proc_struct *proc)
{
    list_add(hash_list + pid_hashfn(proc->pid), &(proc->hash_link));
}

// unhash_proc - delete proc from proc hash_list
static void
unhash_proc(struct proc_struct *proc)
{
    list_del(&(proc->hash_link));
}

// find_proc - find proc frome proc hash_list according to pid
struct proc_struct *
find_proc(int pid)
{
    if (0 < pid && pid < MAX_PID)
    {
        list_entry_t *list = hash_list + pid_hashfn(pid), *le = list;
        while ((le = list_next(le)) != list)
        {
            struct proc_struct *proc = le2proc(le, hash_link);
            if (proc->pid == pid)
            {
                return proc;
            }
        }
    }
    return NULL;
}

//lab5 function2 2412414 update kernel_thread
// 把要执行的函数和参数打包起来，再交给 do_fork 创建线程。
int
kernel_thread(int (*fn)(void *), void *arg, uint32_t clone_flags)
{
    // 先准备一份空的临时中断帧。
    struct trapframe tf = {0};
    // 汇编入口用 s0 找到线程函数，用 s1 取出传给函数的参数。
    tf.gpr.s0 = (uintptr_t)fn;
    tf.gpr.s1 = (uintptr_t)arg;
    // sret 会先跳到统一的汇编入口，再由它调用线程函数。
    tf.epc = (uintptr_t)kernel_thread_entry;
    // SPP 让线程进入 S 态，SPIE 让 sret 恢复中断使能。恢复现场期间保持 SIE 为 0。
    tf.status = (read_csr(sstatus) | SSTATUS_SPP | SSTATUS_SPIE) & ~(uintptr_t)SSTATUS_SIE;
    // 共享内核页表，并让子线程使用自己的栈。do_fork 会保存一份中断帧副本。
    return do_fork(clone_flags | CLONE_VM, 0, &tf);
}


// setup_kstack - alloc pages with size KSTACKPAGE as process kernel stack
static int
setup_kstack(struct proc_struct *proc)
{
    struct Page *page = alloc_pages(KSTACKPAGE);
    if (page != NULL)
    {
        proc->kstack = (uintptr_t)page2kva(page);
        return 0;
    }
    return -E_NO_MEM;
}

// put_kstack - free the memory space of process kernel stack
static void
put_kstack(struct proc_struct *proc)
{
    free_pages(kva2page((void *)(proc->kstack)), KSTACKPAGE);
}

// setup_pgdir - alloc one page as PDT
static int
setup_pgdir(struct mm_struct *mm)
{
    struct Page *page;
    if ((page = alloc_page()) == NULL)
    {
        return -E_NO_MEM;
    }
    pde_t *pgdir = page2kva(page);
    memcpy(pgdir, boot_pgdir_va, PGSIZE);

    mm->pgdir = pgdir;
    return 0;
}

// put_pgdir - free the memory space of PDT
static void
put_pgdir(struct mm_struct *mm)
{
    free_page(kva2page(mm->pgdir));
}

//lab5 function3 2411268
static int
copy_mm(uint32_t clone_flags, struct proc_struct *proc)
{
    struct mm_struct *old_mm = current->mm;
    if (old_mm == NULL)
    {
        return 0;
    }

    struct mm_struct *mm = old_mm;
    if (!(clone_flags & CLONE_VM))
    {
        mm = mm_create();
        if (mm == NULL)
        {
            return -E_NO_MEM;
        }

        int ret = setup_pgdir(mm);
        if (ret != 0)
        {
            mm_destroy(mm);
            return ret;
        }

        lock_mm(old_mm);
        ret = dup_mmap(mm, old_mm);
        unlock_mm(old_mm);
        if (ret != 0)
        {
            exit_mmap(mm);
            put_pgdir(mm);
            mm_destroy(mm);
            return ret;
        }
    }

    mm_count_inc(mm);
    proc->mm = mm;
    proc->pgdir = PADDR(mm->pgdir);
    return 0;
}



//lab5 function2 2412414
static int
load_segment(struct mm_struct *mm, const unsigned char *binary, size_t size,
             const struct proghdr *ph)
{
    const uintptr_t stack_bottom = USTACKTOP - USTACKSIZE;
    if (ph->p_offset > size || ph->p_filesz > size - ph->p_offset ||
        ph->p_filesz > ph->p_memsz)
    {
        return -E_INVAL_ELF;
    }
    if (ph->p_memsz == 0)
    {
        return 0;
    }
    if (ph->p_va < USERBASE || ph->p_va >= stack_bottom ||
        ph->p_memsz > stack_bottom - ph->p_va)
    {
        return -E_INVAL_ELF;
    }

    uint32_t vm_flags = 0;
    uint32_t perm = PTE_U;
    if (ph->p_flags & ELF_PF_R)
    {
        vm_flags |= VM_READ;
        perm |= PTE_R;
    }
    if (ph->p_flags & ELF_PF_W)
    {
        vm_flags |= VM_WRITE;
        perm |= PTE_W;
    }
    if (ph->p_flags & ELF_PF_X)
    {
        vm_flags |= VM_EXEC;
        perm |= PTE_X;
    }
    if (vm_flags == 0 || (perm & (PTE_W | PTE_R)) == PTE_W)
    {
        return -E_INVAL_ELF;
    }

    const uintptr_t start = ROUNDDOWN(ph->p_va, PGSIZE);
    const uintptr_t end = ROUNDUP(ph->p_va + ph->p_memsz, PGSIZE);
    list_entry_t *list = &mm->mmap_list;
    for (list_entry_t *le = list_next(list); le != list; le = list_next(le))
    {
        const struct vma_struct *vma = le2vma(le, list_link);
        if (start < vma->vm_end && vma->vm_start < end)
        {
            return -E_INVAL_ELF;
        }
    }

    int ret = mm_map(mm, start, end - start, vm_flags, NULL);
    if (ret != 0)
    {
        return ret == -E_NO_MEM ? ret : -E_INVAL_ELF;
    }

    const uintptr_t file_end = ph->p_va + ph->p_filesz;
    for (uintptr_t va = start; va < end; va += PGSIZE)
    {
        struct Page *page = pgdir_alloc_page(mm->pgdir, va, perm);
        if (page == NULL)
        {
            return -E_NO_MEM;
        }
        unsigned char *dst = page2kva(page);
        memset(dst, 0, PGSIZE);

        const uintptr_t first = va < ph->p_va ? ph->p_va : va;
        const uintptr_t last = va + PGSIZE < file_end ? va + PGSIZE : file_end;
        if (first < last)
        {
            memcpy(dst + (first - va),
                   binary + ph->p_offset + (first - ph->p_va), last - first);
        }
    }
    return 0;
}

static int
load_icode(unsigned char *binary, size_t size)
{
    enum { ELFCLASS64 = 2, ELFDATA2LSB = 1, EV_CURRENT = 1,
           ET_EXEC = 2, EM_RISCV = 243, INITIAL_STACK_PAGES = 4 };
    struct elfhdr elf;
    if (binary == NULL || size < sizeof(elf))
    {
        return -E_INVAL_ELF;
    }
    memcpy(&elf, binary, sizeof(elf));
    if (elf.e_magic != ELF_MAGIC || elf.e_elf[0] != ELFCLASS64 ||
        elf.e_elf[1] != ELFDATA2LSB || elf.e_elf[2] != EV_CURRENT ||
        elf.e_version != EV_CURRENT || elf.e_type != ET_EXEC ||
        elf.e_machine != EM_RISCV || elf.e_ehsize != sizeof(elf) ||
        elf.e_phentsize != sizeof(struct proghdr) || elf.e_phoff > size ||
        elf.e_phnum > (size - elf.e_phoff) / sizeof(struct proghdr) ||
        (elf.e_entry & 1))
    {
        return -E_INVAL_ELF;
    }

    struct mm_struct *mm = mm_create();
    if (mm == NULL)
    {
        return -E_NO_MEM;
    }
    int ret = setup_pgdir(mm);
    if (ret != 0)
    {
        mm_destroy(mm);
        return ret;
    }

    bool executable_entry = 0;
    for (size_t i = 0; i < elf.e_phnum; i++)
    {
        struct proghdr ph;
        memcpy(&ph, binary + elf.e_phoff + i * sizeof(ph), sizeof(ph));
        if (ph.p_type != ELF_PT_LOAD)
        {
            continue;
        }
        ret = load_segment(mm, binary, size, &ph);
        if (ret != 0)
        {
            goto bad_mm;
        }
        if ((ph.p_flags & ELF_PF_X) && elf.e_entry >= ph.p_va &&
            elf.e_entry - ph.p_va < ph.p_memsz)
        {
            executable_entry = 1;
        }
    }
    if (!executable_entry)
    {
        ret = -E_INVAL_ELF;
        goto bad_mm;
    }

    ret = mm_map(mm, USTACKTOP - USTACKSIZE, USTACKSIZE,
                 VM_READ | VM_WRITE | VM_STACK, NULL);
    if (ret != 0)
    {
        goto bad_mm;
    }
    // The current kernel has no demand paging for user stacks.
    static_assert(INITIAL_STACK_PAGES < USTACKPAGE);
    for (size_t i = 1; i <= INITIAL_STACK_PAGES; i++)
    {
        struct Page *page = pgdir_alloc_page(mm->pgdir, USTACKTOP - i * PGSIZE,
                                             PTE_U | PTE_R | PTE_W);
        if (page == NULL)
        {
            ret = -E_NO_MEM;
            goto bad_mm;
        }
        memset(page2kva(page), 0, PGSIZE);
    }

    struct trapframe *tf = current->tf;
    uintptr_t status = tf->status;
    memset(tf, 0, sizeof(*tf));
    tf->epc = elf.e_entry;
    tf->gpr.sp = USTACKTOP;
    tf->status = (status & ~(uintptr_t)(SSTATUS_SPP | SSTATUS_SIE)) | SSTATUS_SPIE;

    mm_count_inc(mm);
    current->mm = mm;
    current->pgdir = PADDR(mm->pgdir);
    lsatp(current->pgdir);
    flush_tlb();
    asm volatile(".option push\n\t.option arch, +zifencei\n\tfence.i\n\t.option pop"
                 ::: "memory");
    return 0;

bad_mm:
    exit_mmap(mm);
    put_pgdir(mm);
    mm_destroy(mm);
    return ret;
}

int
do_execve(const char *name, size_t len, unsigned char *binary, size_t size)
{
    struct mm_struct *old_mm = current->mm;
    const bool from_user = old_mm != NULL;
    char proc_name[PROC_NAME_LEN + 1] = {0};
    if (len > PROC_NAME_LEN)
    {
        len = PROC_NAME_LEN;
    }
    if (len != 0 && !copy_from_user(old_mm, proc_name, name, len, 0))
    {
        return -E_INVAL;
    }
    if (binary == NULL || size < sizeof(struct elfhdr))
    {
        return -E_INVAL_ELF;
    }

    size_t snapshot_pages = 0;
    struct Page *snapshot = NULL;
    if (from_user)
    {
        if (!user_mem_check(old_mm, (uintptr_t)binary, size, 0))
        {
            return -E_INVAL;
        }
        // Read the image while the original address space is still active.
        snapshot_pages = size / PGSIZE + (size % PGSIZE != 0);
        snapshot = alloc_pages(snapshot_pages);
        if (snapshot == NULL)
        {
            return -E_NO_MEM;
        }
        unsigned char *copy = page2kva(snapshot);
        if (!copy_from_user(old_mm, copy, binary, size, 0))
        {
            free_pages(snapshot, snapshot_pages);
            return -E_INVAL;
        }
        binary = copy;

        lsatp(boot_pgdir_pa);
        flush_tlb();
        current->pgdir = boot_pgdir_pa;
        current->mm = NULL;
        if (mm_count_dec(old_mm) == 0)
        {
            exit_mmap(old_mm);
            put_pgdir(old_mm);
            mm_destroy(old_mm);
        }
    }

    int ret = load_icode(binary, size);
    if (snapshot != NULL)
    {
        free_pages(snapshot, snapshot_pages);
    }
    if (ret != 0)
    {
        return from_user ? do_exit(ret) : ret;
    }
    set_proc_name(current, proc_name);
    return 0;
}

int
do_wait(int pid, int *code_store)
{
    if (pid < 0)
    {
        return -E_BAD_PROC;
    }
    for (;;)
    {
        bool intr_flag;
        local_intr_save(intr_flag);
        if (current->flags & PF_EXITING)
        {
            local_intr_restore(intr_flag);
            return do_exit(-E_KILLED);
        }

        bool found = 0;
        struct proc_struct *child;
        for (child = current->cptr; child != NULL; child = child->optr)
        {
            if (pid == 0 || child->pid == pid)
            {
                found = 1;
                if (child->state == PROC_ZOMBIE)
                {
                    break;
                }
            }
        }
        if (!found)
        {
            local_intr_restore(intr_flag);
            return -E_BAD_PROC;
        }
        if (child != NULL)
        {
            if (code_store != NULL && !copy_to_user(current->mm, code_store,
                                                    &child->exit_code, sizeof(*code_store)))
            {
                local_intr_restore(intr_flag);
                return -E_INVAL;
            }
            unhash_proc(child);
            remove_links(child);
            local_intr_restore(intr_flag);
            put_kstack(child);
            kfree(child);
            return 0;
        }

        // Publish the wait before another process can exit and wake us.
        current->state = PROC_SLEEPING;
        current->wait_state = WT_CHILD;
        schedule();
        local_intr_restore(intr_flag);
    }
}


//lab5 function3 2411268
// 分配线程所需的资源，准备好以后再登记和唤醒。
int
do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf)
{
    // 进程数达到上限时，在分配资源前返回错误。
    if (nr_process >= MAX_PROCESS)
    {
        return -E_NO_FREE_PROC;
    }

    // 分配子线程的 PCB，并记下创建它的当前线程。
    struct proc_struct *proc = alloc_proc();
    if (proc == NULL)
    {
        return -E_NO_MEM;
    }
    proc->parent = current;

    // 给子线程分配内核栈。失败时只需释放 PCB。
    int ret = setup_kstack(proc);
    if (ret != 0)
    {
        goto free_proc;
    }
    // 处理地址空间。失败时需要释放已经分配的栈和 PCB。
    ret = copy_mm(clone_flags, proc);
    if (ret != 0)
    {
        goto free_kstack;
    }
    // 在子线程自己的栈上准备首次运行现场。
    copy_thread(proc, stack, tf);

    // 暂时关闭本地中断，让 PID 分配、登记和计数更新在同一个临界区完成。
    bool intr_flag;
    local_intr_save(intr_flag);
    int pid = get_pid();
    proc->pid = pid;
    // 哈希表用于按 PID 查找，普通进程链表用于调度。
    hash_proc(proc);
    set_links(proc);
    // Publish the runnable state only after the child's registration is complete.
    wakeup_proc(proc);
    local_intr_restore(intr_flag);
    return pid;

// 失败时按取得资源的相反顺序释放。只有栈已经分配成功时才走到这里。
free_kstack:
    put_kstack(proc);
// 释放 PCB，保留原来的错误码。
free_proc:
    kfree(proc);
    return ret;
}


//lab5 function4 2411268
int
do_exit(int error_code)
{
    struct proc_struct *proc = current;
    if (proc == idleproc || proc == initproc)
    {
        panic("idleproc and initproc cannot exit");
    }

    struct mm_struct *mm = proc->mm;
    if (mm != NULL)
    {
        lsatp(boot_pgdir_pa);
        flush_tlb();
        proc->pgdir = boot_pgdir_pa;
        proc->mm = NULL;
        if (mm_count_dec(mm) == 0)
        {
            exit_mmap(mm);
            put_pgdir(mm);
            mm_destroy(mm);
        }
    }

    bool intr_flag;
    local_intr_save(intr_flag);
    proc->exit_code = error_code;
    proc->state = PROC_ZOMBIE;

    struct proc_struct *parent = proc->parent;
    if (parent->state == PROC_SLEEPING && parent->wait_state == WT_CHILD)
    {
        wakeup_proc(parent);
    }

    if (proc->cptr != NULL)
    {
        struct proc_struct *oldest = proc->cptr;
        bool has_zombie = 0;
        for (struct proc_struct *child = proc->cptr; child != NULL; child = child->optr)
        {
            child->parent = initproc;
            oldest = child;
            has_zombie |= child->state == PROC_ZOMBIE;
        }

        // Move the whole sibling chain without changing the process registry.
        oldest->optr = initproc->cptr;
        if (initproc->cptr != NULL)
        {
            initproc->cptr->yptr = oldest;
        }
        initproc->cptr = proc->cptr;
        proc->cptr = NULL;
        if (has_zombie && initproc->state == PROC_SLEEPING && initproc->wait_state == WT_CHILD)
        {
            wakeup_proc(initproc);
        }
    }
    local_intr_restore(intr_flag);

    schedule();
    panic("zombie process resumed after schedule");
}

int
do_yield(void)
{
    current->need_resched = 1;
    return 0;
}

int
do_kill(int pid)
{
    int ret = -E_INVAL;
    bool intr_flag;
    local_intr_save(intr_flag);
    struct proc_struct *proc = find_proc(pid);
    if (proc != NULL && proc != idleproc && proc != initproc)
    {
        if ((proc->flags & PF_EXITING) || proc->state == PROC_ZOMBIE)
        {
            ret = -E_KILLED;
        }
        else
        {
            proc->flags |= PF_EXITING;
            if (proc->state == PROC_SLEEPING && (proc->wait_state & WT_INTERRUPTED))
            {
                wakeup_proc(proc);
            }
            ret = 0;
        }
    }
    local_intr_restore(intr_flag);
    return ret;
}


#define __KERNEL_EXECVE(name, binary, size) ({           \
    cprintf("kernel_execve: pid = %d, name = \"%s\".\n", \
            current->pid, name);                         \
    kernel_execve(name, binary, (size_t)(size));         \
})

#define KERNEL_EXECVE(x) ({                                    \
    extern unsigned char _binary_obj___user_##x##_out_start[], \
        _binary_obj___user_##x##_out_size[];                   \
    __KERNEL_EXECVE(#x, _binary_obj___user_##x##_out_start,    \
                    _binary_obj___user_##x##_out_size);        \
})

#define __KERNEL_EXECVE2(x, xstart, xsize) ({   \
    extern unsigned char xstart[], xsize[];     \
    __KERNEL_EXECVE(#x, xstart, (size_t)xsize); \
})

#define KERNEL_EXECVE2(x, xstart, xsize) __KERNEL_EXECVE2(x, xstart, xsize)


//lab5 function2 2412414
static int
kernel_execve(const char *name, unsigned char *binary, size_t size)
{
    struct trapframe *tf = (struct trapframe *)(current->kstack + KSTACKSIZE) - 1;
    current->tf = tf;
    tf->status = read_csr(sstatus);
    int ret = do_execve(name, strlen(name), binary, size);
    if (ret != 0)
    {
        cprintf("kernel_execve: name = \"%s\", error = %e.\n", name, ret);
        return ret;
    }

    intr_disable();
    forkrets(tf);
    panic("kernel_execve returned from forkrets");
}

static int
user_main(void *arg)
{
#ifdef TEST
    return KERNEL_EXECVE2(TEST, TESTSTART, TESTSIZE);
#else
    return KERNEL_EXECVE(exit);
#endif
}

static int
init_main(void *arg)
{
    kmalloc_trim();
    const size_t free_pages_before = nr_free_pages();
    const size_t allocated_before = kallocated();
    const int processes_before = nr_process;

    int pid = kernel_thread(user_main, NULL, 0);
    if (pid < 0)
    {
        panic("cannot create user_main (error %e)", pid);
    }
    int ret;
    while ((ret = do_wait(0, NULL)) == 0)
    {
    }
    assert(ret == -E_BAD_PROC && current == initproc && current->cptr == NULL);
    assert(nr_process == processes_before);
    cprintf("all user-mode processes have quit.\n");

    kmalloc_trim();
    const size_t free_pages_after = nr_free_pages();
    if (free_pages_after == free_pages_before && kallocated() == allocated_before)
    {
        cprintf("init check memory pass.\n");
    }
    else
    {
        warn("init memory check: free pages before=%lu, after=%lu\n",
             free_pages_before, free_pages_after);
    }

    #ifdef DEBUG_GRADE
        readline(NULL);
    #endif

    for (;;)
    {
        bool intr_flag;
        local_intr_save(intr_flag);
        current->state = PROC_SLEEPING;
        current->wait_state = 0;
        schedule();
        local_intr_restore(intr_flag);
    }
}

// 在启动时建立空闲线程 idleproc 和第一个普通内核线程 initproc。
void
proc_init(void)
{
    // 名称数组补足长度，供 set_proc_name 按固定长度读取。
    static const char idle_name[PROC_NAME_LEN + 1] = "idle";
    static const char init_name[PROC_NAME_LEN + 1] = "init";

    // 先初始化普通进程链表和 PID 哈希表的每个桶。
    list_init(&proc_list);
    for (size_t i = 0; i < HASH_LIST_SIZE; i++)
    {
        list_init(&hash_list[i]);
    }

    // 给正在运行的启动代码分配一个 PCB，作为空闲线程。
    idleproc = alloc_proc();
    if (idleproc == NULL)
    {
        panic("cannot allocate idleproc\n");
    }
    // 空闲线程使用保留的 PID 0，并继续使用启动时已有的栈。
    idleproc->pid = 0;
    idleproc->state = PROC_RUNNABLE;
    idleproc->kstack = (uintptr_t)bootstack;
    // 请求稍后的 cpu_idle 发起第一次调度。
    idleproc->need_resched = 1;
    set_proc_name(idleproc, idle_name);
    // 把空闲线程也计入总数，再把当前执行流标记为 idleproc。
    nr_process++;
    current = idleproc;

    // 创建运行 init_main 的线程。此时 current 是 idleproc，因此它会成为父线程。
    int pid = kernel_thread(init_main, "Hello world!!", 0);
    if (pid <= 0)
    {
        panic("cannot create initproc (error %d)\n", pid);
    }
    // 用返回的 PID 找到新线程的 PCB，再设置名称。
    initproc = find_proc(pid);
    if (initproc == NULL)
    {
        panic("cannot find initproc (pid %d)\n", pid);
    }
    set_proc_name(initproc, init_name);
}

//LAB4 function3 2412677
void proc_run(struct proc_struct *proc)
{
    if (proc == current)
    {
        return;
    }

    bool intr_flag;
    local_intr_save(intr_flag);
    struct proc_struct *prev = current;
    current = proc;
    write_csr(satp, ((uintptr_t)SATP_MODE_SV39 << 60) |
                    (proc->pgdir >> RISCV_PGSHIFT));
    flush_tlb();
    switch_to(&prev->context, &proc->context);
    local_intr_restore(intr_flag);
}

void cpu_idle(void)
{
    while (1)
    {
        if (current->need_resched)
        {
            schedule();
        }
    }
}
