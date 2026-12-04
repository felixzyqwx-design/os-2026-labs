# Lab 5 补充验证

命令在 `code/` 目录运行。脚本为每个用例创建独立副本，输出目录须为新目录。

```bash
python3 tools/tests/run_lab5.py --logs /tmp/lab5-extra-1 exit core-edges cow-pages cowcheck execprobe forktree waitkill
python3 tools/tests/run_lab5.py --ram 64 --logs /tmp/lab5-extra-64 cow-pages cowcheck
python3 tools/tests/run_lab5.py --ram 256 --logs /tmp/lab5-extra-256 cow-pages cowcheck
python3 tools/tests/run_lab5.py --logs /tmp/lab5-grade-1 grade
python3 tools/tests/debug_syscall.py --logs /tmp/lab5-gdb-1
```

- `cow-pages` 在副本中注入内核断言，验证父子物理页、引用数、部分克隆失败回滚、写保护、内核写回、单引用优化和释放。它也运行 S 态 16/32 位异常、RV64 DIVW 和大块堆分配探针。
- `cow-pages` 还在隔离的测试地址空间里撤销子进程 VMA 的写权限，保留页表上的 COW 标记。`cow_resolve` 和 `copy_to_user` 都必须拒绝，父子页表项、页引用数、共享内容与空闲页数必须保持。恢复权限后，同一测试继续验证合法写入的分离行为。
- `core-edges` 在副本中检查 PCB 初值、PCB 与内核栈分配失败、真实进程切换的寄存器、重复终止、异常 ELF 及装载中途内存耗尽。
- `cowcheck` 运行实际用户进程，检查多代 fork、父子写入隔离、退出码写回以及原只读代码页拒绝写入。用 `--direct` 可以比较直接复制行为，`cow-pages` 的物理共享断言在该模式下预期失败。
- `execprobe` 检查无效指针、成功替换、截断 ELF 和错误标识。 `forktree` 与 `waitkill` 分别检查进程树和终止可中断的等待。
- `forktest` 补测要求 32 行子进程消息都完整出现，并检查所有进程回收后的内存余额。
- `grade` 保留评分判据和逐个用例的输出。除零用例显式执行 RV64 `DIVW`，避免 C 除零的未定义行为影响编译结果。`cow-pages` 另有一条独立的 `DIVW` 断言。
- 双 GDB 默认使用本机 `~/oslab-tools/qemu-8.2.2/build/qemu-system-riscv64`，也可用 `--qemu` 指定同版带符号程序。脚本保留宿主与客体命令、两端输出和串口日志。
