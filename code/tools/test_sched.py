"""Run from code/: python3 -B tools/test_sched.py [--policies RR SJF FIFO]"""
import argparse
import csv
import re
import shutil
import subprocess
import tempfile
from pathlib import Path
from statistics import mean

from test_fifo import BENCHMARKS, FUNCTIONAL, capture_qemu, check_events

POLICIES = {
    "RR": ("-DSCHED_SELFTEST", "[RR] queue and ticks PASS"),
    "SJF": ("-DUSE_SJF -DSCHED_SELFTEST", "[SJF] stable queue and ticks PASS"),
    "FIFO": ("-DUSE_FIFO -DFIFO_SELFTEST", "[FIFO] queue selftest PASS"),
    "stride": ("-DUSE_STRIDE", "sched class: stride_scheduler"),
}
TICK_MS = 10


def build(work, out, policy, name, rebuild):
    symbol = "_binary_obj___user_" + name + "_out"
    flags = (f"DEFS={POLICIES[policy][0]} -DSCHED_STATS -DTEST={name} "
             f"-DTESTSTART={symbol}_start -DTESTSIZE={symbol}_size")
    command = ["make", "-j8", flags]
    if rebuild:
        command.append("-B")  # 切换算法时重新编译所有使用条件宏的文件。
    else:
        (work / "kern/process/proc.c").touch()  # 只有该文件引用 TEST。
    with (out / f"{name}.build.log").open("w") as log:
        subprocess.run(command, cwd=work, stdout=log, stderr=subprocess.STDOUT, check=True)


def boot(work, path, policy, name):
    text = capture_qemu(work, path)
    for marker in (f"sched class: {policy}_scheduler", POLICIES[policy][1],
                   f'name = "{name}"', f"[DONE] case={name}", "all user-mode processes have quit."):
        if marker not in text:
            raise ValueError(f"{path}: missing {marker}")
    if policy in ("RR", "SJF") and "[Test RR Scheduler] PASS" not in text:
        raise ValueError(f"{path}: RR test did not pass")
    return text


def measure(text, policy, name, run, details):
    # 回收顺序由父进程的 waitpid 决定，按 PID 匹配内核的实际执行记录。
    tasks = re.findall(r"\[TASK\] task=(\d+) pid=(\d+) weight=(\d+) arrival=\d+ status=0", text)
    stats = re.findall(r"\[STAT\] pid=(\d+) weight=(\d+) arrival=(\d+) start=(\d+) "
                       r"finish=(\d+) wait=(\d+) runs=(\d+)", text)
    by_pid = {int(pid): (int(task), int(weight)) for task, pid, weight in tasks}
    if (len(tasks) != 5 or len(stats) != 5 or len(by_pid) != 5
            or {int(row[0]) for row in stats} != by_pid.keys()
            or sorted(t for t, _ in by_pid.values()) != [1, 2, 3, 4, 5]):
        raise ValueError(f"{policy}/{name}/{run}: missing or duplicate records")

    order, samples = [], []
    earliest = min(int(row[2]) for row in stats)
    finish = earliest
    starts, counts = [], []
    for row in stats:
        pid, weight, arrival, start, end, wait, runs = map(int, row)
        task, expected = by_pid[pid]
        if not (weight == expected and arrival <= start < end and start-arrival <= wait < end-arrival):
            raise ValueError(row)
        if policy in ("FIFO", "SJF") and (start < finish or runs != 1 or wait != start-arrival):
            raise ValueError(f"{policy}: unexpected preemption {row}")
        order.append(task)
        starts.append(start)
        counts.append(runs)
        finish = max(finish, end)
        sample = ((start-arrival)*TICK_MS, (end-arrival)*TICK_MS, wait*TICK_MS)
        samples.append(sample)
        details.writerow([policy, name, run, task, pid, weight, (arrival-earliest)*TICK_MS,
                          (start-earliest)*TICK_MS, (end-earliest)*TICK_MS, *sample, runs, 0])

    expected_order = list(range(1, 6))
    if policy == "SJF":
        weights = dict(by_pid.values())
        expected_order.sort(key=weights.get)
    if policy in ("FIFO", "SJF") and order != expected_order:
        raise ValueError(f"{policy}: {order} != {expected_order}")
    if policy == "RR" and name == "sched_equal":
        if min(counts) < 2 or max(starts) >= min(int(row[4]) for row in stats):
            raise ValueError("RR: no evidence of time-slice rotation")
    span = (finish-earliest)*TICK_MS
    return [*map(mean, zip(*samples)), span, 5000/span]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--policies", nargs="+", choices=POLICIES, default=["RR", "SJF", "FIFO"])
    parser.add_argument("--runs", type=int, default=3)
    args = parser.parse_args()
    if args.runs < 1:
        parser.error("--runs must be positive")
    source = Path(__file__).resolve().parents[1]
    root = source.parent / "tmp"
    root.mkdir(exist_ok=True)
    results = Path(tempfile.mkdtemp(prefix="sched-", dir=root))
    print(results, flush=True)
    with tempfile.TemporaryDirectory(dir=root) as temp, \
         (results / "tasks.csv").open("w", newline="") as tasks, \
         (results / "summary.csv").open("w", newline="") as summary:
        work = Path(temp) / "code"
        shutil.copytree(source, work, ignore=shutil.ignore_patterns("obj", "bin", "__pycache__"))
        details, totals = csv.writer(tasks), csv.writer(summary)
        details.writerow("policy case run task pid weight arrival_ms start_ms finish_ms response_ms turnaround_ms wait_ms runs status".split())
        totals.writerow("policy case run response_ms turnaround_ms wait_ms makespan_ms tasks_per_second".split())
        for policy in args.policies:
            out = results / policy
            out.mkdir()
            functional = {"FIFO": list(FUNCTIONAL), "SJF": ["sjf_order"]}.get(policy, [])
            for index, name in enumerate(functional + BENCHMARKS):
                build(work, out, policy, name, index == 0)
                if name in functional:
                    text = boot(work, out / f"{name}.log", policy, name)
                    if name == "sjf_order":
                        events = re.findall(r"^\[EVENT\] (\w+)", text, re.M)
                        if events != ["long_yield", "late_short", "long_resume", "parent_resume"]:
                            raise ValueError(events)
                        print(name, "PASS", events, flush=True)
                    else:
                        check_events(name, text)
                    continue
                samples = []
                for run in range(1, args.runs + 1):
                    text = boot(work, out / f"{name}-{run}.log", policy, name)
                    sample = measure(text, policy, name, run, details)
                    totals.writerow([policy, name, run, *sample])
                    samples.append(sample)
                averages = [round(mean(col), 3) for col in zip(*samples)]
                totals.writerow([policy, name, "mean", *averages])
                tasks.flush()
                summary.flush()
                print(policy, name, "PASS", averages, flush=True)


if __name__ == "__main__":
    main()
