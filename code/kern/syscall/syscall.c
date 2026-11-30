#include <error.h>
#include <pmm.h>
#include <proc.h>
#include <stdio.h>
#include <syscall.h>
#include <unistd.h>
#include <vmm.h>

//lab5 function1 2412414
static bool
user_buffer_mapped(struct mm_struct *mm, uintptr_t addr, size_t len, bool write)
{
    if (mm == NULL || mm->pgdir == NULL || len > (uintptr_t)-1 - addr ||
        !user_mem_check(mm, addr, len, write))
    {
        return 0;
    }

    // The VMA can include pages that have not been mapped.
    const pte_t required = PTE_V | PTE_U | PTE_R | (write ? PTE_W : 0);
    const uintptr_t end = addr + len;
    for (uintptr_t va = ROUNDDOWN(addr, PGSIZE); va < end; va += PGSIZE)
    {
        pte_t *pte = get_pte(mm->pgdir, va, 0);
        if (pte == NULL || (*pte & required) != required)
        {
            return 0;
        }
    }
    return 1;
}

static int
sys_exit(uint64_t arg[])
{
    return do_exit((int)arg[0]);
}

static int
sys_fork(uint64_t arg[])
{
    struct trapframe *tf = current->tf;
    return do_fork(0, tf->gpr.sp, tf);
}

static int
sys_wait(uint64_t arg[])
{
    uintptr_t store = arg[1];
    if (store != 0 && !user_buffer_mapped(current->mm, store, sizeof(int), 1))
    {
        return -E_INVAL;
    }
    return do_wait((int)arg[0], (int *)store);
}

static int
sys_exec(uint64_t arg[])
{
    const uintptr_t name = arg[0], binary = arg[2];
    const size_t len = arg[1], size = arg[3];
    struct mm_struct *mm = current->mm;
    if (size == 0 || (len != 0 && !user_buffer_mapped(mm, name, len, 0)) ||
        !user_buffer_mapped(mm, binary, size, 0))
    {
        return -E_INVAL;
    }
    return do_execve((const char *)name, len, (unsigned char *)binary, size);
}

static int
sys_yield(uint64_t arg[])
{
    return do_yield();
}

static int
sys_kill(uint64_t arg[])
{
    return do_kill((int)arg[0]);
}

static int
sys_getpid(uint64_t arg[])
{
    return current->pid;
}

static int
sys_putc(uint64_t arg[])
{
    cputchar((int)arg[0]);
    return 0;
}

static int
sys_pgdir(uint64_t arg[])
{
    print_pgdir();
    return 0;
}

static int (*const syscalls[])(uint64_t arg[]) = {
    [SYS_exit]              sys_exit,
    [SYS_fork]              sys_fork,
    [SYS_wait]              sys_wait,
    [SYS_exec]              sys_exec,
    [SYS_yield]             sys_yield,
    [SYS_kill]              sys_kill,
    [SYS_getpid]            sys_getpid,
    [SYS_putc]              sys_putc,
    [SYS_pgdir]             sys_pgdir,
};

#define NUM_SYSCALLS        ((sizeof(syscalls)) / (sizeof(syscalls[0])))

void
syscall(void)
{
    struct trapframe *tf = current->tf;
    uintptr_t num = tf->gpr.a0;
    if (num >= NUM_SYSCALLS || syscalls[num] == NULL)
    {
        tf->gpr.a0 = (uintptr_t)-E_INVAL;
        return;
    }

    uint64_t args[] = {
        tf->gpr.a1, tf->gpr.a2, tf->gpr.a3, tf->gpr.a4, tf->gpr.a5,
    };
    tf->gpr.a0 = (uintptr_t)syscalls[num](args);
}
