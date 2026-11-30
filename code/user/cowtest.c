#include <elf.h>
#include <error.h>
#include <stdio.h>
#include <ulib.h>
#include <unistd.h>

#define PAGE_SIZE 4096

// Separate the observed pages from the stack and other mutable data.
static volatile unsigned char data_pages[2][PAGE_SIZE]
    __attribute__((aligned(PAGE_SIZE)));

__attribute__((noinline, noclone)) static void
cow_checkpoint(int stage, const volatile void *address, int result)
{
    register uintptr_t call asm("a0") = SYS_getpid;
    register uintptr_t marker_stage asm("a1") = stage;
    register const volatile void *marker_address asm("a2") = address;
    register uintptr_t marker asm("a3") = 0x434f57;
    register intptr_t marker_result asm("a4") = result;
    asm volatile("ecall" : "+r"(call) : "r"(marker_stage), "r"(marker_address),
                 "r"(marker), "r"(marker_result) : "memory");
}

static void
check_child_write(void)
{
    data_pages[0][0] = 11;
    data_pages[1][0] = 22;
    cow_checkpoint(0, data_pages, 0);

    int child = fork();
    assert(child >= 0);
    if (child == 0) {
        cow_checkpoint(1, data_pages, 0);
        assert(data_pages[0][0] == 11 && data_pages[1][0] == 22);
        data_pages[0][0] = 33;
        cow_checkpoint(2, data_pages, 0);
        data_pages[0][0] = 34;
        cow_checkpoint(3, data_pages, 0);
        assert(data_pages[0][0] == 34 && data_pages[1][0] == 22);
        exit(0);
    }
    int status;
    assert(waitpid(child, &status) == 0 && status == 0);
    assert(data_pages[0][0] == 11 && data_pages[1][0] == 22);
    cow_checkpoint(4, data_pages, 0);
    data_pages[0][0] = 44;
    cow_checkpoint(5, data_pages, 0);
}

static void
check_parent_write_and_wait(void)
{
    data_pages[0][PAGE_SIZE - 2] = 13;
    data_pages[0][PAGE_SIZE - 1] = 14;
    data_pages[1][0] = 22;
    data_pages[1][1] = 15;
    int observer = fork();
    assert(observer >= 0);
    if (observer == 0) {
        for (;;) {
            assert(data_pages[0][0] == 44);
            assert(data_pages[0][PAGE_SIZE - 2] == 13);
            assert(data_pages[0][PAGE_SIZE - 1] == 14);
            assert(data_pages[1][0] == 22 && data_pages[1][1] == 15);
            yield();
        }
    }
    data_pages[0][0] = 55;
    cow_checkpoint(6, data_pages, 0);

    int child = fork();
    assert(child >= 0);
    if (child == 0) {
        exit(0x12345678);
    }
    assert(waitpid(child, (int *)cow_checkpoint) == -E_INVAL);
    // The first two bytes are mapped, but the rest are above the user stack.
    volatile uint16_t *edge = (volatile uint16_t *)0x7ffffffeUL;
    uint16_t original_edge = *edge;
    assert(waitpid(child, (int *)edge) == -E_INVAL && *edge == original_edge);
    // The four bytes straddle two valid pages. Page 1 is still shared.
    assert(waitpid(child, (int *)&data_pages[0][PAGE_SIZE - 2]) == 0);
    assert(data_pages[0][PAGE_SIZE - 2] == 0x78);
    assert(data_pages[0][PAGE_SIZE - 1] == 0x56);
    assert(data_pages[1][0] == 0x34 && data_pages[1][1] == 0x12);
    cow_checkpoint(7, data_pages, 0);

    int status;
    assert(kill(observer) == 0);
    assert(waitpid(observer, &status) == 0 && status == -E_KILLED);
}

static void
check_nested_fork(void)
{
    int child = fork();
    assert(child >= 0);
    if (child == 0) {
        int grandchild = fork();
        assert(grandchild >= 0);
        if (grandchild == 0) {
            cow_checkpoint(8, data_pages, 0);
            data_pages[0][0] = 66;
            assert(data_pages[0][0] == 66);
            exit(0);
        }
        int status;
        assert(waitpid(grandchild, &status) == 0 && status == 0);
        assert(data_pages[0][0] == 55);
        exit(0);
    }
    int status;
    assert(waitpid(child, &status) == 0 && status == 0);
    assert(data_pages[0][0] == 55);
}

static void
check_allocation_failure(void)
{
    data_pages[0][0] = 55;
    cow_checkpoint(9, data_pages, 0);
    int child = fork();
    assert(child >= 0 || child == -E_NO_MEM);
    if (child == 0) {
        exit(0);
    }
    if (child > 0) {
        assert(waitpid(child, NULL) == 0);
    }
    assert(data_pages[0][0] == 55);
    cow_checkpoint(10, data_pages, child);
    data_pages[0][0] = 77;

    child = fork();
    assert(child >= 0);
    if (child == 0) {
        cow_checkpoint(11, data_pages, 0);
        data_pages[0][0] = 88;
        exit(0);
    }
    int status;
    assert(waitpid(child, &status) == 0);
    assert(status == 0 || status == -E_KILLED);
    assert(data_pages[0][0] == 77);
    cow_checkpoint(12, data_pages, status);
}

struct exit_program {
    struct elfhdr elf;
    struct proghdr program;
    uint32_t code[3];
};

static void
check_exec(void)
{
    // A minimal RV64 ELF that executes exit(42).
    static const struct exit_program image = {
        .elf = {
            .e_magic = ELF_MAGIC, .e_elf = {2, 1, 1},
            .e_type = 2, .e_machine = 243, .e_version = 1,
            .e_entry = 0x800020,
            .e_phoff = offsetof(struct exit_program, program),
            .e_ehsize = sizeof(struct elfhdr),
            .e_phentsize = sizeof(struct proghdr), .e_phnum = 1,
        },
        .program = {
            .p_type = ELF_PT_LOAD, .p_flags = ELF_PF_R | ELF_PF_X,
            .p_offset = offsetof(struct exit_program, code), .p_va = 0x800020,
            .p_filesz = 12, .p_memsz = 12,
        },
        .code = {0x00100513, 0x02a00593, 0x00000073}, // li a0,1; li a1,42; ecall
    };
    int child = fork(), status;
    assert(child >= 0);
    if (child == 0) {
        register uintptr_t call asm("a0") = SYS_exec;
        register const char *name asm("a1") = "cow-exec";
        register size_t name_size asm("a2") = sizeof("cow-exec") - 1;
        register const struct exit_program *binary asm("a3") = &image;
        register size_t binary_size asm("a4") = sizeof(image);
        asm volatile("ecall" : "+r"(call) : "r"(name), "r"(name_size),
                     "r"(binary), "r"(binary_size) : "memory");
        panic("exec returned %d", (int)call);
    }
    assert(waitpid(child, &status) == 0 && status == 42);
    assert(data_pages[0][0] == 77);
}

static void
check_rejected_store(uintptr_t address)
{
    int child = fork(), status;
    assert(child >= 0);
    if (child == 0) {
        asm volatile("sb zero, 0(%0)" : : "r"(address) : "memory");
        exit(0);
    }
    assert(waitpid(child, &status) == 0 && status == -E_KILLED);
}

int
main(void)
{
    check_child_write();
    check_parent_write_and_wait();
    check_nested_fork();
    check_allocation_failure();
    check_exec();
    check_rejected_store((uintptr_t)cow_checkpoint);
    check_rejected_store(0x400000);
    check_rejected_store(0x80000000UL - 256 * PAGE_SIZE);
    cprintf("cowtest pass.\n");
    return 0;
}
