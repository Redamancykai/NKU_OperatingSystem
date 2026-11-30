"""Build with make build-cowtest and start QEMU with make debug.

In a second terminal, run from code/:
    gdb-multiarch -nx -batch bin/kernel -ex 'set confirm off' \
        -ex 'target remote localhost:1234' -ex 'source tools/check_cow_pages.py'
"""

import gdb

PAGE_SIZE = 4096
PTE_V, PTE_W, PTE_U, PTE_COW = 1, 4, 16, 256
E_NO_MEM, E_KILLED = 4, 9
SYS_GETPID, COW_MARKER, STORE_PAGE_FAULT = 18, 0x434f57, 15
EXPECTED = list(range(13))
seen = []
snapshots = {}
errors = []


def mappings(proc, address):
    pgdir = int(proc["mm"]["pgdir"])
    kernel_offset = int(gdb.parse_and_eval("va_pa_offset"))
    pages = gdb.parse_and_eval("pages")
    base = int(gdb.parse_and_eval("nbase"))
    result = []
    for va in (address, address + PAGE_SIZE):
        table = pgdir
        for shift in (30, 21, 12):
            entry = table + ((va >> shift) & 0x1ff) * 8
            pte = int(gdb.parse_and_eval("*(unsigned long *)%#x" % entry))
            assert pte & PTE_V, "missing mapping at %#x" % va
            ppn = (pte >> 10) & ((1 << 44) - 1)
            table = (kernel_offset + ppn * PAGE_SIZE) & ((1 << 64) - 1)
        assert pte & PTE_U, "expected user page at %#x" % va
        result.append((ppn, pte & (PTE_W | PTE_COW), int(pages[ppn - base]["ref"])))
    return result


def check_stage(stage, address, result):
    current = gdb.parse_and_eval("current")
    actual = mappings(current, address)
    snapshots[stage] = actual
    gdb.write("stage %d (PFN, W/COW, references): %s\n" % (stage, actual))
    initial, untouched = [page[0] for page in snapshots[0]]

    if stage == 0:
        assert actual == [(initial, PTE_W, 1), (untouched, PTE_W, 1)]
    elif stage == 1:
        assert actual == [(initial, PTE_COW, 2), (untouched, PTE_COW, 2)], (
            "fork should share both data pages"
        )
        assert mappings(current["parent"], address) == actual
    elif stage == 2:
        assert actual[0][0] != initial and actual[0][1:] == (PTE_W, 1)
        assert actual[1] == (untouched, PTE_COW, 2)
        assert mappings(current["parent"], address)[0] == (initial, PTE_COW, 1)
    elif stage == 3:
        assert actual == snapshots[2], "the second write should reuse the private page"
    elif stage == 4:
        assert actual == [(initial, PTE_COW, 1), (untouched, PTE_COW, 1)]
    elif stage == 5:
        assert actual == [(initial, PTE_W, 1), (untouched, PTE_COW, 1)]
    elif stage == 6:
        observer = mappings(current["cptr"], address)
        assert observer[0] == (initial, PTE_COW, 1)
        assert actual[0][0] != initial and actual[0][1:] == (PTE_W, 1)
        assert actual[1] == observer[1] == (untouched, PTE_COW, 2)
    elif stage == 7:
        observer = mappings(current["cptr"], address)
        assert actual[0] == snapshots[6][0]
        assert actual[1][0] != untouched and actual[1][1:] == (PTE_W, 1)
        assert observer == [(initial, PTE_COW, 1), (untouched, PTE_COW, 1)]
    elif stage == 8:
        assert all(flags == PTE_COW and refs == 3 for _, flags, refs in actual)
        assert mappings(current["parent"], address) == actual
        assert mappings(current["parent"]["parent"], address) == actual

    elif stage == 9:
        assert actual[0][1:] == (PTE_W, 1)
    elif stage == 10:
        assert result == -E_NO_MEM, "fork did not return -E_NO_MEM"
        assert actual[0] == (snapshots[9][0][0], PTE_COW, 1)
        assert actual[1][0] == snapshots[9][1][0] and actual[1][2] == 1
    elif stage == 11:
        assert actual[0][1:] == (PTE_COW, 2)
        assert mappings(current["parent"], address)[0] == actual[0]
    elif stage == 12:
        assert result == -E_KILLED, "the process did not exit after the failed COW allocation"
        assert actual[0] == (snapshots[9][0][0], PTE_COW, 1)


class Checkpoint(gdb.Breakpoint):
    def stop(self):
        try:
            regs = gdb.parse_and_eval("current->tf->gpr")
            if int(regs["a0"]) != SYS_GETPID or int(regs["a3"]) != COW_MARKER:
                return False
            stage = int(regs["a1"])
            assert stage == EXPECTED[len(seen)], "unexpected checkpoint order"
            self.address = int(regs["a2"])
            check_stage(stage, self.address, int(regs["a4"].cast(gdb.lookup_type("long"))))
            seen.append(stage)
        except Exception as error:
            errors.append(str(error))
        return bool(errors) or stage in (9, 11, 12)


class AllocationFailure(gdb.Breakpoint):
    def arm(self, stage, address):
        self.stage = stage
        self.address = address
        self.remaining = 3 if stage == 9 else 1
        self.enabled = True

    def stop(self):
        if self.stage == 9:
            # Two page-table pages allow the first group of child mappings.
            # Fail the next allocation, after fork has already shared them.
            frame = gdb.newest_frame()
            while frame is not None and frame.name() != "copy_range":
                frame = frame.older()
            if frame is None:
                return False
        else:
            tf = gdb.parse_and_eval("current->tf")
            if int(tf["cause"]) != STORE_PAGE_FAULT or int(tf["tval"]) != self.address:
                return False
        self.remaining -= 1
        return self.remaining == 0


checkpoint = Checkpoint("*syscall", type=gdb.BP_HARDWARE_BREAKPOINT)
allocation = AllocationFailure("*default_alloc_pages", type=gdb.BP_HARDWARE_BREAKPOINT)
allocation.enabled = False
for stage in (9, 11):
    gdb.execute("continue")
    if errors or not seen or seen[-1] != stage:
        break
    allocation.arm(stage, checkpoint.address)
    gdb.execute("continue")
    if allocation.remaining != 0:
        errors.append("allocation failure was not injected at stage %d" % stage)
        break
    allocation.enabled = False
    # Return NULL at allocator entry before it changes any allocator state.
    gdb.execute("set $a0 = 0")
    gdb.execute("set $pc = $ra")
    gdb.write("Injected allocation failure after stage %d.\n" % stage)
if not errors:
    gdb.execute("continue")
if errors or seen != EXPECTED:
    gdb.write("COW page-table checks failed: %s\n" % "; ".join(errors), gdb.STDERR)
    gdb.execute("quit 1")
allocation.delete()
checkpoint.delete()
gdb.write("COW page-table checks passed.\n")
gdb.execute("detach")
