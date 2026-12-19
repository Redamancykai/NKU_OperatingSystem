#include <unistd.h>
#include <proc.h>
#include <syscall.h>
#include <trap.h>
#include <stdio.h>
#include <pmm.h>
#include <assert.h>
#include <clock.h>
#include <error.h>
#include <vmm.h>

//lab5 请补充你在lab5中的代码
//lab5 function1 2412414
// 将退出码传给 do_exit()
static int sys_exit(uint64_t arg[])
{
    return do_exit((int)arg[0]);
}
// 将父进程的现场交给 do_fork()
static int sys_fork(uint64_t arg[])
{
    struct trapframe *tf = current->tf;
    return do_fork(0, tf->gpr.sp, tf);
}

static int sys_fork_with_estimate(uint64_t arg[])
{
    struct trapframe *tf = current->tf;
    return do_fork_with_estimate(0, tf->gpr.sp, tf, (uint32_t)arg[0]);
}
// 检查退出码地址，等待子进程
static int sys_wait(uint64_t arg[])
{
    uintptr_t store = arg[1];
    if (store != 0 && !user_mem_mapped(current->mm, store, sizeof(int), 1))
    {
        return -E_INVAL;
    }
    return do_wait((int)arg[0], (int *)store);
}
// 检查用户缓冲区，然后替换当前程序映像
static int sys_exec(uint64_t arg[])
{
    const uintptr_t name = arg[0], binary = arg[2];
    const size_t len = arg[1], size = arg[3];
    struct mm_struct *mm = current->mm;
    if (size == 0 || (len != 0 && !user_mem_mapped(mm, name, len, 0)) ||
        !user_mem_mapped(mm, binary, size, 0))
    {
        return -E_INVAL;
    }
    return do_execve((const char *)name, len, (unsigned char *)binary, size);
}
// 请求重新调度
static int sys_yield(uint64_t arg[])
{
    return do_yield();
}
// 给目标进程登记退出请求
static int sys_kill(uint64_t arg[])
{
    return do_kill((int)arg[0]);
}
// 返回当前 PID
static int sys_getpid(uint64_t arg[])
{
    return current->pid;
}
// 输出一个字符
static int sys_putc(uint64_t arg[])
{
    cputchar((int)arg[0]);
    return 0;
}
// 打印当前进程的用户页表映射
static int sys_pgdir(uint64_t arg[])
{
    print_pgdir();
    return 0;
}


static int sys_gettime(uint64_t arg[]){
    return (int)ticks*10;
}
static int sys_lab6_set_priority(uint64_t arg[]){
    uint64_t priority = (uint64_t)arg[0];
    lab6_set_priority(priority);
    return 0;
}
static int (*syscalls[])(uint64_t arg[]) = {
    [SYS_exit]              sys_exit,
    [SYS_fork]              sys_fork,
    [SYS_fork_with_estimate] sys_fork_with_estimate,
    [SYS_wait]              sys_wait,
    [SYS_exec]              sys_exec,
    [SYS_yield]             sys_yield,
    [SYS_kill]              sys_kill,
    [SYS_getpid]            sys_getpid,
    [SYS_putc]              sys_putc,
    [SYS_pgdir]             sys_pgdir,
    [SYS_gettime]           sys_gettime,
    [SYS_lab6_set_priority]  sys_lab6_set_priority,
};

#define NUM_SYSCALLS        ((sizeof(syscalls)) / (sizeof(syscalls[0])))

void syscall(void) // 读调用号、取参数、写结果
{
    struct trapframe *tf = current->tf;
    uintptr_t num = tf->gpr.a0; // a0 保存的是系统调用号
    if (num >= NUM_SYSCALLS || syscalls[num] == NULL)
    {
        tf->gpr.a0 = (uintptr_t)-E_INVAL;
        return;
    }
    // a1-a5 保存的是参数
    uint64_t args[] = {
        tf->gpr.a1, tf->gpr.a2, tf->gpr.a3, tf->gpr.a4, tf->gpr.a5,
    };
    tf->gpr.a0 = (uintptr_t)syscalls[num](args); // 调用系统调用处理函数，再把它的返回值写进 a0
}
