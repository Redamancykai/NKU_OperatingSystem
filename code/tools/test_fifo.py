"""Run from code/ with the RISC-V toolchain and QEMU on PATH."""
import csv
import os
import re
import select
import subprocess
import tempfile
import time
from pathlib import Path
from statistics import mean

FUNCTIONAL = {
    "fifo_basic": [f"{event} {i}" for i in range(1, 6) for event in ("start", "end")],
    "fifo_yield": [f"round {i} {r}" for r in range(1, 4) for i in range(1, 4)],
    "fifo_nonpreempt": [event for i in range(1, 4) for event in
                        (f"phase {i} 1", f"phase {i} 2", f"phase {i} 3", f"finish {i}")],
    "fifo_wait": ["parent_wait", "first_exit", "second_run", "parent_resume"],
}
BENCHMARKS = ["sched_equal", "sched_longfirst", "sched_shortfirst", "sched_mixed"]


def build(name, directory):
    # 每次强制重建，防止沿用上轮的调度类或 TEST 宏。
    command = ["make", "-B", "-j6"]
    if name:
        symbol = "_binary_obj___user_" + name + "_out"
        command.append(f"DEFS=-DUSE_FIFO -DFIFO_SELFTEST -DTEST={name} "
                       f"-DTESTSTART={symbol}_start -DTESTSIZE={symbol}_size")
    with (directory / f"{name or 'default'}.build.log").open("w") as log:
        subprocess.run(command, stdout=log, stderr=subprocess.STDOUT, check=True)


def capture_qemu(work, path):
    command = ["qemu-system-riscv64", "-machine", "virt", "-nographic",
               "-bios", "default", "-kernel", "bin/ucore.img", "-monitor", "none"]
    # 直接读管道，避免 WSL 在 Windows 文件系统上同时读写同一个日志。
    raw = bytearray()
    with subprocess.Popen(command, cwd=work, stdout=subprocess.PIPE, stderr=subprocess.STDOUT) as vm:
        try:
            deadline = time.monotonic() + 30
            while b"init check memory pass." not in raw:
                remaining = deadline - time.monotonic()
                if remaining <= 0 or not select.select([vm.stdout], [], [], remaining)[0]:
                    raise TimeoutError(path)
                chunk = os.read(vm.stdout.fileno(), 8192)
                raw.extend(chunk)
                if not chunk or b"panic" in raw:
                    raise RuntimeError(path)
        finally:
            vm.terminate()
            try:
                vm.wait(timeout=3)
            except subprocess.TimeoutExpired:
                vm.kill()
            path.write_bytes(raw)
    # 日志按原字节保存，解析时移除可能插入行中的周期性时钟输出。
    return raw.decode(errors="replace").replace("\r", "").replace("100 ticks\n", "")


def boot(name, path):
    output = capture_qemu(Path.cwd(), path)
    for marker in ("[FIFO] queue selftest PASS", "sched class: FIFO_scheduler",
                   f'name = "{name}"', f"[DONE] case={name}", "all user-mode processes have quit."):
        if marker not in output:
            raise ValueError(f"{path}: missing {marker}")
    return output


def check_events(name, output):
    events = re.findall(r"^\[EVENT\] (.+)$", output, re.M)
    sequence = [event.split(" pid=")[0].split(" elapsed=")[0] for event in events]
    if sequence != FUNCTIONAL[name]:
        raise ValueError(f"{name}: {events}")
    print(name, "PASS", events)


def measure(name, run, output, writer):
    tasks = re.findall(r"\[TASK\] task=(\d+) pid=(\d+) weight=(\d+) arrival=(\d+) status=0", output)
    times = re.findall(r"\[TIME\] task=(\d+) pid=(\d+) start=(\d+) finish=(\d+)", output)
    if len(tasks) != 5 or len(times) != 5:
        raise ValueError("missing task records")
    origin = min(int(row[3]) for row in tasks)
    responses, turnarounds = [], []
    previous = origin
    for index, (task, timing) in enumerate(zip(tasks, times), 1):
        number, pid, weight, arrival = map(int, task)
        start, finish = map(int, timing[2:])
        if task[:2] != timing[:2] or number != index or start < max(previous, arrival) or finish <= start:
            raise ValueError((task, timing))
        previous = finish
        responses.append(start - arrival)
        turnarounds.append(finish - arrival)
        writer.writerow([name, run, number, pid, weight, arrival - origin, start - origin,
                         finish - origin, responses[-1], turnarounds[-1], 0])
    # 无阻塞、无主动让出的 FIFO 负载，等待时间近似等于响应时间。
    span = previous - origin
    return mean(responses), mean(turnarounds), mean(responses), span, 5000 / span


def main():
    root = Path("../tmp")
    root.mkdir(exist_ok=True)
    directory = Path(tempfile.mkdtemp(prefix="fifo-", dir=root)).resolve()
    print(directory)
    with (directory / "tasks.csv").open("w", newline="") as tasks, \
         (directory / "summary.csv").open("w", newline="") as summary:
        details = csv.writer(tasks)
        details.writerow("case run task pid weight arrival_ms start_ms finish_ms response_ms turnaround_ms status".split())
        results = csv.writer(summary)
        results.writerow("case run response_ms turnaround_ms estimated_wait_ms makespan_ms tasks_per_second".split())
        try:
            for name in [*FUNCTIONAL, *BENCHMARKS]:
                build(name, directory)
                if name in FUNCTIONAL:
                    check_events(name, boot(name, directory / f"{name}.log"))
                    continue
                samples = []
                for run in range(1, 4):
                    output = boot(name, directory / f"{name}-{run}.log")
                    sample = measure(name, run, output, details)
                    results.writerow([name, run, *sample])
                    samples.append(sample)
                averages = [round(mean(column), 3) for column in zip(*samples)]
                results.writerow([name, "mean", *averages])
                print(name, "PASS", averages)
        finally:
            build(None, directory)


if __name__ == "__main__":
    main()
