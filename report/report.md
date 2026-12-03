# 操作系统实验报告

## 实验基本信息

| 项目 | 内容 |
|------|------|
| **实验名称** | Lab5：用户程序 |
| **小组成员** | 2413603-常侯鑫、2411834-张岩、2413404-邓耀飞 |
| **完成日期** | 2026-12-01 |

### 小组分工

| 成员 | 负责的练习/模块 |
|------|----------------|
| 2413603-常侯鑫 | 前置迁入、系统调用入口与分发、exit/wait/yield/kill；COW 写入安全检查与 Dirty COW 分析 |
| 2411834-张岩 | 普通 fork 与地址空间复制；COW 核心实现、状态转换与集成验证 |
| 2413404-邓耀飞 | 用户程序加载与首次进入 U 态、双重 GDB 调试、截图与演示准备 |

各成员负责对应模块的实现说明、实际提示词、问题分析和验证记录。

## 一、实验目的

实现用户程序加载与运行、用户态系统调用、进程复制及退出等待闭环，并扩展写时复制机制，理解 ecall/sret 的模拟器执行路径。

## 二、实验环境

| 成员 | AI 编程工具 | 底层模型 | 备注 |
|------|------------|---------|------|
| 2413603-常侯鑫 | Codex | GPT-6.1 Sol | 前置迁入、系统调用与进程生命周期 |
| 2411834-张岩 | Codex | DeepSeek V4 Flash | fork、地址空间复制、COW 与集成验证 |
| 2413404-邓耀飞 | Codex | GPT-6 | 用户程序加载、首次进入 U 态与双重 GDB |

实现与验证使用 WSL GNU/Linux、GNU Make、`riscv64-unknown-elf-gcc` 和 QEMU 4.1.1。用户程序测试通过 `make build-<程序名>` 构造对应测试镜像，再启动 QEMU 检查串口输出。

## 三、实验整体逻辑分析

### 2.1 本章节的逻辑主线

Lab5 让用户程序在各自的地址空间中执行。进程通过 `ecall` 进入内核请求服务，再通过 `sret` 返回用户态。进程结束后，父进程负责回收退出状态和剩余资源。

### 2.2 功能的逐步实现

先迁入内存管理和 Trap 基础，为系统调用提供现场保存与恢复。接着加载第一个用户 ELF，建立页表、用户栈和返回现场。用户程序能运行后，再验证 fork、退出和等待的完整流程。COW 在此基础上把复制物理页的时机推迟到第一次写入。

## 四、实验内容与实现

### 前置代码迁入

**负责人：** 2413603-常侯鑫

#### 模块功能描述

First-Fit 来自 origin/lab2；page_init、普通页映射、线程调度与切换基础来自 origin/lab4，其中包含前序实验的 Trap 处理。原实现保留成员学号。

Lab5 的 free_area 需要外部可见，按头文件改为导出定义。PCB 新增退出码、等待状态和亲属指针统一初始化。内核线程创建使用 set_links 登记父子关系，唤醒时由 wakeup_proc 清理等待状态。

RESTORE_ALL 配合 Lab5 提供的 SAVE_ALL：根据保存的 SPP 判断返回特权级，返回 U 模式前将内核栈顶写入 sscratch，返回 S 模式时清零 sscratch；恢复 sstatus、sepc 和通用寄存器，最后恢复 sp，再由 sret 返回。保留 Lab5 的 forkrets、Trap 分发及返回用户态时的退出/调度检查。

#### 最终提示词

实际迁入任务及约束见 [prompt.md](prompt.md) 的“前置代码迁入”。

#### 实现迭代过程

迁入时，Lab2 的静态 `free_area` 与 Lab5 的 extern 声明冲突。改为外部定义后，物理页分配器通过编译和启动自检。

### 功能模块一：系统调用入口与分发

**负责人：** 2413603-常侯鑫

#### 模块功能描述

`kern/trap/trap.c` 中的 `exception_handler()` 识别用户态 `ecall`，将 `sepc` 前移一条 32 位指令并转交 `syscall()`。`kern/syscall/syscall.c` 按 `a0` 中的系统调用号分发，读取 `a1` 至 `a5` 参数，并将结果写回 trapframe 的 `a0`。已接入 `exit`、`fork`、`wait`、`exec`、`yield`、`kill`、`getpid`、`putc` 和 `pgdir` 九个接口。用户态指针在内核复制或写回前经过 VMA 范围和权限检查。

系统调用分发与进程生命周期先于 fork 和 ELF 装载完成；后续模块已接入完整用户态执行链路，整体测试见下文。

#### 最终提示词

Trap 入口、调用号分发与返回值约定见 [prompt.md](prompt.md) 的“系统调用与进程生命周期”。

### 功能模块二：加载并运行第一个用户进程

**负责人：** 2413404-邓耀飞（原分工），张岩完成主分支集成

#### 模块功能描述

`proc_init()` 创建 idle 和 init。`init_main()` 创建执行 `user_main()` 的内核线程，并等待用户进程退出。`user_main()` 默认选择 `hello`，指定测试目标时选择相应的用户 ELF，再通过 `kernel_execve()` 进入 `do_execve()`。

`load_icode()` 校验 ELF 文件头和段边界，在新页表中建立 `PT_LOAD` 段的映射，按段标志设置权限，复制文件内容并将 BSS 清零。它为用户栈建立 VMA，预先映射栈顶一页。装载成功后切换到新页表，清除 trapframe 的 `SPP`，将 `epc` 指向 ELF 入口，将 `sp` 指向用户栈顶。`kernel_execve()` 通过 `forkrets()` 恢复现场，最终由 `sret` 进入用户态。`hello` 输出自己的 PID 后退出，init 将其回收。

#### 思考题：用户程序何时预加载到内存

构建阶段，Makefile 先把用户程序链接成 ELF，再用 `--format=binary` 把这些 ELF 嵌入内核镜像，同时生成表示起始地址和大小的符号。QEMU 启动时把内核镜像放入内存，用户 ELF 的原始字节随镜像一起到达内存。之后执行 `kernel_execve()` 时，`load_icode()` 才按 ELF 段将内容装入进程的用户虚拟地址空间。

常用操作系统通常在 `exec` 时通过文件系统打开可执行文件，并可在进程访问相应虚拟页时按需读入。Lab5 把 ELF 嵌入内核镜像，使用户进程能够在尚未依赖文件系统的阶段运行。

#### 最终提示词

ELF 装载、用户态返回现场与双重 GDB 的调试要求见 [prompt.md](prompt.md) 的“邓耀飞：用户程序加载与双重 GDB”。

#### 双重 GDB 调试

使用 QEMU 4.1.1 运行 `hello` 镜像。宿主 GDB 启动 QEMU 并断在模拟器的 RISC-V 指令处理函数，客户机 GDB 通过 QEMU 的远程调试端口加载 `bin/kernel` 和用户 ELF 的符号，观察 uCore 与 `hello` 的执行现场。

ELF 装载完成后，trapframe 的 `epc` 为 `0x800020`，用户 `sp` 为 `0x80000000`，`SPP` 为 0。内核恢复现场后执行 `sret`，接下来在用户 ELF 入口 `_start` 停住，验证首次进入 U 态。

![恢复用户栈和入口地址后执行 sret，首次到达用户入口 _start](images/09-gdb-first-user.png)

随后跟踪 `hello` 调用 `getpid()`。客户机 GDB 在 `ecall` 前观察到 `a0 = 18`。继续执行后，宿主 GDB 命中 QEMU 的 `helper_raise_exception()`，此时异常号为 8，`env->priv = 0`。QEMU 将异常交给 S 态处理，uCore 把保存的 `epc` 从 `0x8000a2` 加 4，再在 `syscall()` 中分发请求。

![用户 getpid 执行 ecall，宿主 GDB 命中 QEMU 的异常处理函数](images/10-gdb-ecall.png)

返回前，客户机 GDB 在 `__trapret` 的 `sret` 指令处观察到 `sepc = 0x8000a6`、`a0 = 2`。恢复执行后，宿主 GDB 命中 `helper_sret()`，其 `env->priv` 为 1。QEMU 根据 `SPP` 恢复 U 态，并将执行位置设为 `sepc`。客户机 GDB 随后在 `0x8000a6` 停住，`a0` 仍为 `hello` 的 PID 2。

![QEMU 执行 sret，返回到 ecall 下一条指令并保留 getpid 返回值](images/11-gdb-sret.png)

QEMU 的 TCG 翻译阶段在 `target/riscv/insn_trans/trans_privileged.inc.c` 中识别 `ecall` 和 `sret`。`trans_ecall()` 生成异常处理路径，`trans_sret()` 生成对 `helper_sret()` 的调用。运行翻译后的代码时，宿主 GDB 才会命中上述处理函数。

### 功能模块三：普通 fork 与地址空间复制

**负责人：** 2411834-张岩

#### 模块功能描述

普通用户 `fork()` 通过 `do_fork(0, current->tf->gpr.sp, current->tf)` 进入 `copy_mm()`。当未设置 `CLONE_VM` 且当前进程拥有用户 mm 时，`copy_mm()` 新建 `mm_struct`，建立新的 Sv39 页表根，逐项复制 VMA，并把子进程页表根物理地址写入 `proc->pgdir`。设置 `CLONE_VM` 时只增加原 mm 的引用计数并共享页表，保持内核线程和线程式创建的原有语义。

`dup_mmap()` 在父进程 mm 锁内遍历 VMA，为新 mm 创建同范围、同权限的 VMA，再调用 `copy_range()` 复制有效映射。`copy_range()` 保留两条路径：

- `share == false`：分配新物理页并复制整页内容，属于普通物理深拷贝。
- `share == true`：映射同一物理页并增加引用计数，用于后续 COW 集成。

`copy_thread()` 把父进程 trapframe 复制到子进程内核栈顶，将子进程 `a0` 清零，并把首次调度入口设为 `forkret`。因此子进程能够从父进程相同的用户 PC 返回，但系统调用返回值是 0。

#### 最终提示词

普通复制阶段的需求、依赖、保证和验收条件见 [prompt.md](prompt.md) 的“张岩：普通 fork 与地址空间复制”。

#### 错误清理与地址空间状态

新 mm 只在全部 VMA 和映射建立完成后挂到子进程。中途失败时，`exit_mmap()` 释放已复制的页和页表，再释放页表根和 mm；内核栈与 PCB 由 `do_fork()` 的回滚标签分别释放。`CLONE_VM` 路径不额外分配 mm 或页表根，避免共享路径产生伪释放。

### 功能模块四：进程退出、等待、让出与终止

**负责人：** 2413603-常侯鑫

#### 模块功能描述

- `do_exit()` 切换回内核页表，释放最后一个引用对应的用户地址空间，将进程标记为僵尸并记录退出码，唤醒等待中的父进程；孤儿子进程转交给 init。内核栈和 PCB 留给父进程 `do_wait()` 回收。
- `do_wait()` 支持指定 PID 或等待任意子进程。发现僵尸子进程时安全写回退出码、解除进程树和哈希关系并释放栈与 PCB；若仍有未退出子进程，则原子地登记等待状态并调度休眠。
- `do_yield()` 设置重调度标记。
- `do_kill()` 设置目标的退出标记，并唤醒处于可中断等待状态的目标；实际退出在其 Trap 返回路径执行。

#### 最终提示词

实现需求、接口约束及可观察行为记录于 [prompt.md](prompt.md) 的“系统调用与进程生命周期”。

#### 实现迭代过程

主要边界包括非法系统调用号、用户指针权限检查、页表在 exec 参数使用期间被替换、等待与退出间的丢失唤醒、僵尸资源回收时机及 kill 睡眠进程。实现中让 `do_wait()` 在关闭本核中断的临界区内检查子进程并设置睡眠状态，退出后由父进程回收仍然必须保留的内核栈和 PCB；exec 参数先复制到内核内存，避免旧地址空间释放后再访问用户指针。

#### 测试结果

课程评分中的 `Process Create`、`Syscall` 和 `Process Control` 自检通过。`exit` 验证退出码与进程回收，`yield` 验证主动让出 CPU，`spin` 验证终止运行中的子进程。

### Challenge：COW、状态转换与集成验证

**负责人：** 2411834-张岩

#### COW 页表协议

在 Sv39 PTE 的软件保留位中定义 `PTE_COW`。fork 时对原本可写且属于用户空间的页同时修改父子 PTE：

- 清除父、子 PTE 的 `PTE_W`。
- 在父、子 PTE 上设置 `PTE_COW`。
- 保留 `PTE_R`、`PTE_X`、`PTE_U` 以及访问位和脏位。
- 增加物理页引用计数，父子 mm 使用各自页表但指向同一物理页。

只读代码页没有写权限，不需要复制，fork 后继续共享。若一页此前已经是 COW 页，再次 fork 时继续传播 `PTE_COW`，不会错误恢复写权限。

#### 写故障处理

`trap.c` 将 load/store page fault 交给 `do_pgfault()`。若故障地址所在的 PTE 有效且带 `PTE_COW`，并且对应 VMA 允许写，则：

1. 分配一个新物理页。
2. 从旧共享页复制整页数据。
3. 用 VMA 的读写执行权限重新建立当前进程映射。
4. 通过 `page_insert()` 撤销旧页引用，引用计数减到 0 时回收旧页。
5. 刷新对应虚拟地址的 TLB，重新执行触发故障的写指令。

若页尚未建立映射，则根据 VMA 权限分配零页。非法地址、只读 VMA 写入或不属于任何 VMA 的缺页返回失败，由用户异常路径终止当前进程。`copy_to_user()` 逐页检查用户 PTE，遇到 COW 页时显式调用 `do_pgfault()` 建立本进程的可写页，再通过物理页内核映射写入数据。这样覆盖 `waitpid()` 写回退出码时的 COW 场景，也避免内核直接向只读用户虚拟地址执行 `memcpy()`。

#### Dirty COW 与内核写回分析

**负责人：** 2413603-常侯鑫

Dirty COW（CVE-2016-5195）是 Linux 写时复制处理中的并发竞态。写入私有映射时，内核必须确认目标是当前进程有权修改的副本。如果权限检查、COW 处理与实际写入没有针对同一个有效映射，映射状态就可能在操作之间发生变化，写入可能落到应受保护的共享页，破坏写隔离。防护要求将权限检查与实际写入的目标页绑定，并在并发修改映射时使用同步和页引用保护。

在 Lab5 中，`do_wait()` 通过 `copy_to_user()` 写回子进程的退出码。该函数先用 `user_mem_check()` 检查整个目标区间的 VMA 写权限，再逐页检查 `PTE_V` 和 `PTE_U`。遇到 `PTE_COW` 时，它调用 `do_pgfault()`。当前实现分配新页、复制原页内容，并通过 `page_insert()` 更新当前进程的映射、维护页引用和刷新 TLB。`copy_to_user()` 确认页表项具有 `PTE_W` 后，按更新后的映射取得物理页，再通过内核映射写入。这样，退出码写回使用父进程自己的可写页，其他进程仍可读取原共享页的数据。

`cowtest` 在单核 QEMU 环境中验证了父子进程的写隔离、再次 fork 后的 COW 行为和 `waitpid()` 的退出码写回。多核环境还需要同步页表与 VMA 更新，并保证目标页从权限检查到写入期间有效。本实验验证的是 uCore 的正常 COW 路径，尚无 Dirty COW 并发模拟结果。

#### 状态转换与资源回收

- fork 前：父进程拥有独立 mm，页为可写状态。
- fork 后：父子进程各自拥有 mm 和页表根，可写页变为只读共享 COW 页。
- 首次写入后：写方获得私有可写页，非写方保持原页。
- 子进程退出后：`do_exit()` 先切回内核页表，再释放最后一个 mm 引用对应的用户页，进程进入 `PROC_ZOMBIE`。
- 父进程 wait 后：退出码复制给父进程，zombie 的 PCB、哈希链表、进程树关系和内核栈被释放。
- init 完成回收后：挂起子进程全部移除；`initproc` 不再持有子进程指针，`nr_process` 回到 idle 与 init 两个核心进程。

| 当前页状态 | 事件 | 结果 |
|---|---|---|
| 私有可写 | fork | 父子页表项都清除 `PTE_W`、设置 `PTE_COW`，共享同一物理页 |
| 共享 COW | 再次 fork | 新进程继承 COW 映射，原页引用增加 |
| COW（含只剩一个引用的情况） | 用户写入或内核写回 | 当前实现复制一页，写入方获得私有可写映射，旧页引用减一 |
| 只读且无 COW 标记 | 尝试写入 | 权限检查失败 |

#### 最终提示词

COW 阶段的需求、依赖、保证和验收条件见 [prompt.md](prompt.md) 的“张岩：COW 实现、状态转换与集成验证”。

#### 集成中发现并修正的问题

- `copy_range()` 初次实现时权限掩码遗漏 `PTE_W`，导致 fork 后页变为只读却没有设置 COW；第一次子进程写入被当作非法保护错误。修正后权限掩码保留写位，再由共享逻辑撤销写权限并设置 COW。
- `kmalloc.c` 调用 `kva2page()` 时使用整数参数，触发 RISC-V 64 位工具链的整数到指针转换错误；显式转为 `void *` 后通过。
- `kernel_execve()` 完成 ELF 装载后仍需通过 `forkrets(current->tf)` 离开内核线程并返回新用户现场，不能把普通函数返回当作 exec 成功。
- init 回收结束断言最初错误地假设进程链表中只有 init；实际空闲进程也在全局链表内。改为验证 init 位于表头、idle 位于表尾、`nr_process == 2`，从而同时检查进程树和全局链表无泄漏。

## 五、测试与验证

2026-12-01 在 `code/` 目录执行以下命令，编译镜像并启动默认用户程序。

```bash
make clean
make -j2
make qemu
```

内核和全部用户程序成功生成。除 `testbss.c` 故意越界写产生的编译期数组边界警告外，没有未定义符号或链接错误。

启动后内存及页表自检通过，`hello` 输出 `hello pass.`，init 输出 `init check memory pass.`。以下三张图按编译、启动和用户程序输出的顺序排列。

![编译内核和用户程序](images/01-build.png)

![链接内核、生成镜像并启动 QEMU](images/02-qemu-boot.png)

![hello 运行及 init 回收结果](images/03-qemu-hello.png)

用户程序通过 Makefile 的测试目标构造，COW 测试使用以下命令。

```bash
make build-cowtest
make qemu
```

集成测试覆盖以下程序：

| 测试 | 验证内容 | 实际结果 |
|------|----------|----------|
| `badsegment` | 用户异常终止及 init 回收 | 用户 panic 后完成回收，输出 `init check memory pass.` |
| `divzero` | 除零语义与异常路径 | 程序运行完成并完成 init 回收 |
| `softint` | RISC-V 下无软件中断时的退出路径 | 输出 `all user-mode processes have quit.` |
| `faultread` / `faultreadkernel` | 非法用户地址和内核地址访问 | 当前进程退出，无内核崩溃 |
| `hello` | ELF 装载、用户栈、首次 U 态和 `ecall` | 输出 `hello pass.` |
| `testbss` | 4 MiB BSS 清零、读写及越界保护 | 输出 `testbss may pass.`，随后非法写仅终止用户进程 |
| `pgdir` | 用户页表输出路径 | 输出 `pgdir pass.` |
| `yield` | 主动让出 CPU 和现场恢复 | 输出 `yield pass.` |
| `badarg` | `waitpid` 非法 PID/退出码指针 | 输出 `badarg pass.` |
| `exit` | fork、退出码、wait 和僵尸回收 | 输出 `waitpid 3 ok.` 与 `exit pass.` |
| `spin` | 杀死运行中的子进程 | 输出 `spin may pass.` |
| `forktest` | 连续创建并等待 32 个子进程 | 输出子进程 31 至 0、`forktest pass.` |
| `cowtest` | 全局/栈数据隔离及二次 fork | 输出 `cowtest pass.` |

`cowtest` 合并了张岩的二次 fork 检查与邓耀飞的初始化数据、BSS 和栈变量隔离检查。父进程和子进程通过 `waitpid()` 接收不同退出码，覆盖内核向 COW 用户页写回。子进程退出后，父进程再次写入，验证这些页面仍可正常写入。用 `make build-cowtest` 构建并运行 `make qemu` 后，串口输出 `cowtest pass.` 和 `init check memory pass.`。

以下三张图按 COW 测试的构建、启动和运行结果排列。

![构建 cowtest 测试镜像](images/06-cow-build.png)

![启动 cowtest 镜像并执行内核自检](images/07-cow-boot.png)

![cowtest 和 init 回收均通过](images/08-cow-result.png)

默认启动和 COW 测试均观察到以下 init 输出。

```text
all user-mode processes have quit.
init check memory pass.
```

在操作系统课程环境（QEMU 4.1.1、OpenSBI v0.4、SiFive GCC 10.2、GDB 10.1）执行 `make grade`，13 个用例及其附带的自检均通过，得分为 **130/130**。测试程序结束后 init 会继续调度，评分脚本将断点设在 init 完成进程回收和自检的位置，从该处收集完整串口输出。以下两张图是同一次评分的连续输出。

![课程评分开始和前半部分用例](images/04-grade-start.png)

![课程评分剩余用例与总分 130/130](images/05-grade-result.png)

## 六、实验总结与收获

### 对操作系统的理解

用户态程序需要独立的地址空间、受控系统调用和用户栈与内核栈之间的切换。本实验用内嵌 ELF 启动用户进程，文件系统加载、文件映射的按需分页和多核页表同步仍是进一步学习的内容。

进程复制不能只复制 VMA 结构：页表根、PTE 权限、物理页引用计数和 TLB 必须保持一致，否则会出现父子进程互相覆盖、重复释放或写入旧映射。COW 将“隔离”和“共享”拆成两个状态，只有在写故障发生时才付出物理页复制成本；正确处理父进程和子进程两侧的 PTE、以及 S 态代写用户内存，是保证语义和回收安全的关键。

### AI 协作开发的经验

跨实验复用需要核对数据结构、符号导出及特权级变化，逐函数迁入并编译检查可以及时发现接口差异。

涉及页表与资源所有权的改动不能只看编译结果。应同时验证正常 fork、连续 fork、内核代写用户栈、异常退出和 wait 回收，并检查进程树数量与页表引用关系。保留普通深拷贝路径也有助于区分 COW 故障与基础地址空间复制错误。
