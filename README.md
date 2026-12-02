# Lab 5 用户程序

邹瑛琦（2412744）、丁子昂（2411130）

- [实验报告](report/report.md)
- [实现与测试提示词](report/prompt.md)
- [补充测试与双 GDB](code/tools/tests/README.md)

在已安装 RISC-V GCC、QEMU、GDB、GNU Make 和 Python 3 的 Linux 环境中运行：

```bash
cd code
make qemu
make grade
```

默认用户程序为 `exit`。普通 fork 默认使用写时复制（COW）。评分会在独立临时目录中运行。
