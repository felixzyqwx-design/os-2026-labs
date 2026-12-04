"""Build and test a disposable copy of Lab 5; keep serial and build logs."""

import argparse
import os
from pathlib import Path
import shutil
import socket
import subprocess
import tempfile


CODE = Path(__file__).resolve().parents[2]
END = "init check memory pass."
CASES = {
    "exit": ("exit pass.", END),
    "forktest": (*(f"I am child {i}" for i in range(32)), "forktest pass.", END),
    "forktree": ("I am ''", "I am '1111'", END),
    "waitkill": ("kill parent ok.", "kill child1 ok.", END),
    "execprobe": ("execprobe replacement and rejection pass.", END),
    "cowcheck": ("cowcheck user isolation pass.", END),
    "core-edges": (
        "edge PCB initialization, exhausted PCB/stack allocation and fork rollback pass.",
        "edge duplicate kill, scheduler stack and s0-s11 preservation pass.",
        "edge malformed ELF and mid-load allocation rollback pass.",
        END,
    ),
    "cow-pages": (
        "supervisor 16/32-bit trap returns pass.",
        "RV64 DIVW division-by-zero result: -1.",
        "8193-byte heap allocation and reclamation pass.",
        "syscall sparse, wide and out-of-range numbers pass.",
        "CLONE_VM retains and releases the shared mm by reference.",
        "cow partial clone rolled back without changing the parent.",
        "cow pages shared and write-protected.",
        "cow revoked write permission preserved the shared mapping.",
        "cow exhausted allocation preserved mappings and contents.",
        "cow split, kernel writeback, read-only protection and sole-owner promotion pass.",
        "cow sparse page table reclamation pass.",
        END,
    ),
}


def record(command, cwd, output, timeout, env=None):
    try:
        result = subprocess.run(
            command, cwd=cwd, env=env, stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT, timeout=timeout,
        )
    except subprocess.TimeoutExpired as error:
        output.write_bytes(error.stdout or b"")
        raise RuntimeError(f"Timed out, see {output}") from error
    output.write_bytes(result.stdout)
    if result.returncode:
        raise RuntimeError(f"{command[0]} exited {result.returncode}, see {output}")
    return result.stdout.decode("utf-8", errors="replace")


def add_probe(work, include, calls):
    proc = work / "kern/process/proc.c"
    source = proc.read_text()
    position = "static int init_main(void *arg)\n{"
    assert source.count(position) == 1
    source = source.replace(
        position,
        f'#include "../../tools/tests/{include}"\n\n' + position + "\n"
        + "\n".join(f"    {name}();" for name in calls),
    )
    proc.write_text(source)


def run_case(work, logs, case, ram, direct):
    if case == "cow-pages":
        add_probe(work, "cow_pages.inc", ("check_supervisor_traps", "check_abi_and_shared_mm", "check_cow_pages"))
        case_to_build = "hello"
    elif case == "core-edges":
        shutil.copyfile(work / "tools/tests/switch_probe.S", work / "kern/process/switch_probe.S")
        add_probe(work, "core_edges.inc", ("check_fork_failures", "check_switch_and_kill", "check_elf_failures"))
        case_to_build = "hello"
    else:
        case_to_build = case
    flags = "DEFS=-DLAB5_COW=0" if direct else "DEFS=-DLAB5_COW=1"
    definitions = (
        f"{flags} -DTEST={case_to_build}"
        f" -DTESTSTART=_binary_obj___user_{case_to_build}_out_start"
        f" -DTESTSIZE=_binary_obj___user_{case_to_build}_out_size"
    )
    record(["make", "-j4", definitions], work, logs / f"{case}-build.txt", 60)
    command = [
        "qemu-system-riscv64", "-machine", "virt", "-m", f"{ram}M", "-smp", "1",
        "-nographic", "-bios", "default", "-kernel", "bin/ucore.img",
    ]
    output = logs / f"{case}-serial.txt"
    serial = record(command, work, output, 20)
    observed = set(serial.splitlines()) if case == "forktest" else serial
    missing = [line for line in CASES[case] if line not in observed]
    if missing or "kernel panic" in serial or "user panic" in serial:
        raise RuntimeError(f"{case} missing {missing} or panicked, see {output}")
    print(f"{case}: PASS ({ram} MiB)")


def run_grade(work, logs, direct):
    record(["python3", "tools/inject.py", "."], work, logs / "grade-inject.txt", 15)
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        port = sock.getsockname()[1]
    output = logs / "grade.txt"
    env = dict(os.environ, LAB5_GDB_PORT=str(port))
    if direct:
        env["DEFS"] = "-DLAB5_COW=0"
    try:
        grade = record(["sh", "tools/grade.sh"], work, output, 150, env)
    finally:
        for serial in work.glob(".*.log"):
            shutil.copyfile(serial, logs / (serial.name[1:] + ".txt"))
    if "Total Score: 130/130" not in grade:
        raise RuntimeError(f"Missing full score in {output}")
    print("official grade: 130/130")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--logs", type=Path, required=True)
    parser.add_argument("--ram", type=int, default=128)
    parser.add_argument("--direct", action="store_true")
    parser.add_argument("cases", nargs="+", choices=[*CASES, "grade"])
    args = parser.parse_args()
    args.logs.mkdir(parents=True, exist_ok=False)
    for case in args.cases:
        with tempfile.TemporaryDirectory(prefix="ucore-lab5-") as temp:
            work = Path(temp) / "code"
            shutil.copytree(CODE, work, ignore=shutil.ignore_patterns("obj", "bin", "__pycache__", ".*.log"))
            if case == "grade":
                run_grade(work, args.logs, args.direct)
            else:
                run_case(work, args.logs, case, args.ram, args.direct)


if __name__ == "__main__":
    main()
