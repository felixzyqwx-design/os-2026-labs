"""Trace a single user ecall with guest GDB and a separate host QEMU GDB."""

import argparse
import os
from pathlib import Path
import re
import shutil
import signal
import subprocess
import tempfile
import time

from run_lab5 import CODE, record


def instruction(work, elf, name, function=None):
    command = ["riscv64-unknown-elf-objdump"]
    command += [f"--disassemble={function}"] if function else ["-d"]
    disassembly = subprocess.check_output([*command, elf], cwd=work, text=True)
    pattern = rf"^\s*([0-9a-f]+):\s+[0-9a-f]+\s+{name}\s*$"
    addresses = re.findall(pattern, disassembly, re.MULTILINE)
    if len(addresses) != 1:
        raise RuntimeError(f"Expected one {name} in {elf}, found {addresses}")
    return int(addresses[0], 16)


def entry_address(work, elf):
    header = subprocess.check_output(["riscv64-unknown-elf-readelf", "-h", elf], cwd=work, text=True)
    return int(re.search(r"Entry point address:\s*(0x[0-9a-f]+)", header)[1], 16)


def host_commands(qemu_socket, ecall, sret):
    return rf"""
set pagination off
set confirm off
set debuginfod enabled off
set disable-randomization off
set breakpoint pending off
set args -machine virt -accel tcg,thread=single -m 128M -smp 1 -nographic -monitor none -serial file:serial.txt -bios default -kernel bin/ucore.img -gdb unix:{qemu_socket},server=on,wait=off -S
break trans_ecall if ctx->base.pc_next == {ecall:#x}
commands
silent
printf "HOST_TRANSLATE_ECALL guest_pc=%#lx\n", ctx->base.pc_next
frame
disable 1
continue
end
break trans_sret if ctx->base.pc_next == {sret:#x}
commands
silent
printf "HOST_TRANSLATE_SRET guest_pc=%#lx\n", ctx->base.pc_next
frame
disable 2
continue
end
break riscv_cpu_do_interrupt if cs->exception_index == 8 && ((RISCVCPU *)cs)->env.pc == {ecall:#x}
commands
silent
printf "HOST_ECALL_BEGIN priv=%lu cause=%d pc=%#lx\n", ((RISCVCPU *)cs)->env.priv, cs->exception_index, ((RISCVCPU *)cs)->env.pc
frame
disable 3
continue
end
break target/riscv/cpu_helper.c:1787 if env->scause == 8 && env->sepc == {ecall:#x}
commands
silent
printf "HOST_ECALL_ROUTE to=S sepc=%#lx scause=%lu pc=%#lx\n", env->sepc, env->scause, env->pc
frame
disable 4
continue
end
break helper_sret if env->sepc == {ecall + 4:#x}
commands
silent
printf "HOST_SRET_BEGIN priv=%lu sepc=%#lx spp=%lu spie=%lu\n", env->priv, env->sepc, (env->mstatus >> 8) & 1, (env->mstatus >> 5) & 1
frame
disable 5
continue
end
break target/riscv/op_helper.c:316 if env->sepc == {ecall + 4:#x}
commands
silent
printf "HOST_SRET_END priv=%lu retpc=%#lx\n", env->priv, retpc
frame
disable 6
continue
end
run
"""


def guest_commands(qemu_socket, ecall, sret, user_entry):
    return rf"""
set pagination off
set confirm off
set remotetimeout 15
file bin/kernel
add-symbol-file obj/__user_exit.out
target remote {qemu_socket}
thbreak *{sret:#x} if $sepc == {user_entry:#x}
continue
printf "GUEST_FIRST_SRET sepc=%#lx sp=%#lx spp=%lu satp=%#lx sscratch=%#lx\n", $sepc, $sp, ($sstatus >> 8) & 1, $satp, $sscratch
thbreak *{user_entry:#x}
continue
printf "GUEST_FIRST_ENTRY pc=%#lx sp=%#lx\n", $pc, $sp
thbreak *{ecall:#x}
continue
x/i $pc
printf "GUEST_ECALL pc=%#lx nr=%lu arg1=%lu sp=%#lx\n", $pc, $a0, $a1, $sp
thbreak *__alltraps
continue
printf "GUEST_ENTRY pc=%#lx scause=%lu sepc=%#lx sstatus=%#lx\n", $pc, $scause, $sepc, $sstatus
thbreak *exception_handler
continue
set $frame = (struct trapframe *)$a0
printf "GUEST_FRAME ksp=%#lx usp=%#lx cause=%lu epc=%#lx\n", $sp, $frame->gpr.sp, $frame->cause, $frame->epc
thbreak *{sret:#x}
continue
x/i $pc
printf "GUEST_SRET pc=%#lx sepc=%#lx sstatus=%#lx sscratch=%#lx\n", $pc, $sepc, $sstatus, $sscratch
thbreak *{ecall + 4:#x}
continue
printf "GUEST_RESUME pc=%#lx return=%ld sp=%#lx\n", $pc, $a0, $sp
detach
"""


def wait_socket(socket, host):
    deadline = time.monotonic() + 20
    while time.monotonic() < deadline:
        if host.poll() is not None:
            raise RuntimeError("Host GDB exited before QEMU created the guest socket")
        if socket.exists():
            return
        time.sleep(0.05)
    raise RuntimeError("QEMU guest socket did not appear")


def run(work, logs, qemu):
    record(["make", "-j4"], work, logs / "build.txt", 60)
    ecall = instruction(work, "obj/__user_exit.out", "ecall")
    sret = instruction(work, "bin/kernel", "sret", "__trapret")
    user_entry = entry_address(work, "obj/__user_exit.out")
    socket = work.parent / "guest.sock"
    host_script = logs / "host.gdb"
    guest_script = logs / "guest.gdb"
    host_script.write_text(host_commands(socket, ecall, sret))
    guest_script.write_text(guest_commands(socket, ecall, sret, user_entry))
    host_log = logs / "host.txt"
    guest_log = logs / "guest.txt"

    with host_log.open("wb") as output:
        host = subprocess.Popen(
            ["gdb", "-nx", "-batch", "-x", str(host_script), str(qemu)],
            cwd=work, stdout=output, stderr=subprocess.STDOUT, start_new_session=True,
        )
        try:
            wait_socket(socket, host)
            guest_output = record(
                ["gdb-multiarch", "-nx", "-batch", "-x", str(guest_script)],
                work, guest_log, 60,
            )
            if host.wait(timeout=30) != 0:
                raise RuntimeError(f"Host GDB failed, see {host_log}")
        finally:
            if host.poll() is None:
                os.killpg(host.pid, signal.SIGKILL)
                host.wait()
            serial = work / "serial.txt"
            if serial.is_file():
                shutil.copyfile(serial, logs / "serial.txt")

    expected_guest = (
        f"GUEST_FIRST_SRET sepc={user_entry:#x} sp=0x80000000 spp=0 satp=0x8",
        f"GUEST_FIRST_ENTRY pc={user_entry:#x} sp=0x80000000",
        f"GUEST_ECALL pc={ecall:#x} nr=30 arg1=73", "GUEST_FRAME",
        f"cause=8 epc={ecall:#x}", f"GUEST_SRET pc={sret:#x} sepc={ecall + 4:#x}",
        f"GUEST_RESUME pc={ecall + 4:#x} return=0",
    )
    expected_host = (
        f"HOST_TRANSLATE_ECALL guest_pc={ecall:#x}", f"HOST_TRANSLATE_SRET guest_pc={sret:#x}",
        f"HOST_ECALL_BEGIN priv=0 cause=8 pc={ecall:#x}",
        f"HOST_ECALL_ROUTE to=S sepc={ecall:#x} scause=8",
        f"HOST_SRET_BEGIN priv=1 sepc={ecall + 4:#x} spp=0 spie=1",
        f"HOST_SRET_END priv=0 retpc={ecall + 4:#x}",
    )
    host_output = host_log.read_text(errors="replace")
    missing = [item for item in expected_guest if item not in guest_output]
    missing += [item for item in expected_host if item not in host_output]
    if not re.search(rf"^GUEST_ENTRY pc=0xffffffff[0-9a-f]+ scause=8 sepc={ecall:#x} ", guest_output, re.M):
        missing.append("guest entry with kernel PC and saved user ecall PC")
    if missing:
        raise RuntimeError(f"Missing observations: {missing}")
    for output in (guest_output, host_output):
        print("\n".join(line for line in output.splitlines() if line.startswith(("GUEST_", "HOST_"))))
    print("dual GDB ecall/sret: PASS")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--logs", type=Path, required=True)
    parser.add_argument("--qemu", type=Path, default=Path.home() / "oslab-tools/qemu-8.2.2/build/qemu-system-riscv64")
    args = parser.parse_args()
    logs = args.logs.resolve()
    logs.mkdir(parents=True, exist_ok=False)
    with tempfile.TemporaryDirectory(prefix="lab5-gdb-") as tmp:
        work = Path(tmp) / "code"
        shutil.copytree(CODE, work, ignore=shutil.ignore_patterns("obj", "bin", "__pycache__"))
        run(work, logs, args.qemu.resolve())


if __name__ == "__main__":
    main()
