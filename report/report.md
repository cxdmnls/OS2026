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
| 2413603-常侯鑫 | 前置迁入、系统调用入口与分发、exit/wait/yield/kill；参与 COW 写入安全检查与 Dirty COW 分析 |
| 2411834-张岩 | 用户程序加载与首次运行、预加载思考题、双重 GDB 调试；参与 COW 用户测试 |
| 2413404-邓耀飞 | 用户进程复制、COW 核心实现与状态转换、最终集成 |

报告记录各模块的实现、结构化需求、调试过程和实际运行结果。最终集成补齐了地址空间复制、COW、用户 ELF 加载与启动链路。

## 一、实验目的

实现用户程序加载与运行、用户态系统调用、进程复制及退出等待闭环，并扩展写时复制机制，理解 ecall/sret 的模拟器执行路径。

## 二、实验环境

| 成员 | AI 编程工具 | 底层模型 | 备注 |
|------|------------|---------|------|
| 2413603-常侯鑫 | Codex | GPT-6.1 Sol | 前置迁入、系统调用与进程生命周期 |
| 2411834-张岩 | Codex | DeepSeek V4 Flash | 用户程序加载、首次进入用户态、双重 GDB 与演示 |
| 2413404-邓耀飞 | Codex | GPT-6 | 用户进程复制与 COW、最终集成 |

集成环境为 WSL Ubuntu、GNU Make、`riscv64-unknown-elf-gcc 14.2.0`、QEMU 4.1.1 和 OpenSBI v0.4。

## 三、实验整体逻辑分析

依次准备内存和 Trap 基础、系统调用与进程生命周期、用户 ELF 加载与首次进入用户态、用户地址空间复制，再实现并验证 COW。系统调用入口依赖统一 Trap 现场，用户程序执行依赖页表、栈和返回特权级正确配置。

## 四、实验内容与实现

### 前置代码迁入

**负责人：** 2413603-常侯鑫

#### 模块功能描述

First-Fit 来自 origin/lab2；page_init、普通页映射、线程调度与切换基础来自 origin/lab4，其中包含前序实验的 Trap 处理。原实现保留成员学号。

Lab5 的 free_area 需要外部可见，按头文件改为导出定义。PCB 新增退出码、等待状态和亲属指针统一初始化。内核线程创建使用 set_links 登记父子关系，并保留 wakeup_proc 对 wait_state 的处理。后续补全 copy_mm 后，用户 fork 会复制 VMA 并以 COW 方式共享可写物理页。

RESTORE_ALL 配合 Lab5 提供的 SAVE_ALL：根据保存的 SPP 判断返回特权级，返回 U 模式前将内核栈顶写入 sscratch，返回 S 模式时清零 sscratch；恢复 sstatus、sepc 和通用寄存器，最后恢复 sp，再由 sret 返回。保留 Lab5 的 forkrets、Trap 分发及返回用户态时的退出/调度检查。

#### 最终提示词

实际迁入任务及约束见 [prompt.md](prompt.md) 的“前置代码迁入”。

#### 实现迭代过程

第一次目标编译发现 Lab2 的静态 `free_area` 与 Lab5 的 extern 声明冲突，调整为外部定义后通过。最终集成补入 initproc 启动用户测试程序的入口后，原先的 `init_main()` 未定义问题消失。

### 功能模块一：系统调用入口与分发

**负责人：** 2413603-常侯鑫

#### 模块功能描述

`kern/trap/trap.c` 中的 `exception_handler()` 识别用户态 `ecall`，将 `sepc` 前移一条 32 位指令并转交 `syscall()`。`kern/syscall/syscall.c` 按 `a0` 中的系统调用号分发，读取 `a1` 至 `a5` 参数，并将结果写回 trapframe 的 `a0`。已接入 `exit`、`fork`、`wait`、`exec`、`yield`、`kill`、`getpid`、`putc` 和 `pgdir` 九个接口。用户态指针在内核复制或写回前经过 VMA 范围和权限检查。

系统调用入口与进程生命周期模块先于用户加载和 COW 模块完成。最终集成后，fork 通过 `copy_mm()` 创建子地址空间，exec 通过 `do_execve()` 装载 ELF，因此这两个分发接口均有可运行实现。

#### 进程生命周期处理

- `do_exit()` 切换回内核页表，释放最后一个引用对应的用户地址空间，将进程标记为僵尸并记录退出码，唤醒等待中的父进程；孤儿子进程转交给 init。内核栈和 PCB 留给父进程 `do_wait()` 回收。
- `do_wait()` 支持指定 PID 或等待任意子进程。发现僵尸子进程时安全写回退出码、解除进程树和哈希关系并释放栈与 PCB；若仍有未退出子进程，则原子地登记等待状态并调度休眠。
- `do_yield()` 设置重调度标记。
- `do_kill()` 设置目标的退出标记，并唤醒处于可中断等待状态的目标；实际退出在其 Trap 返回路径执行。

#### 最终提示词

实现需求、接口约束及可观察行为记录于 [prompt.md](prompt.md) 的“系统调用与进程生命周期”。

#### 实现迭代过程

主要边界包括非法系统调用号、用户指针权限检查、页表在 exec 参数使用期间被替换、等待与退出间的丢失唤醒、僵尸资源回收时机及 kill 睡眠进程。实现中让 `do_wait()` 在关闭本核中断的临界区内检查子进程并设置睡眠状态，退出后由父进程回收仍然必须保留的内核栈和 PCB；exec 参数先复制到内核内存，避免旧地址空间释放后再访问用户指针。

#### 当前验证状态

三个阶段对象通过课程 RISC-V 工具链编译。前置阶段曾用临时副本测试系统调用和进程控制。最终分支补齐 ELF 装载、`print_pgdir()`、fork/COW 与用户测试启动后，直接在 QEMU 中运行用户程序及进程测试。

### 功能模块二：ELF 加载与首次进入用户态

**负责人：** 2411834-张岩，最终集成时补齐缺失实现。

`do_execve()` 在独立的新 `mm_struct` 中建立 Sv39 页表，校验 ELF 文件头、program header 和段边界，按 `PT_LOAD` 映射虚拟区间，分配物理页、复制文件内容并清零 BSS。随后建立带 guard 页的用户栈。新映像完整准备成功后才切换 satp、释放旧地址空间，并构造 Trap frame，经 `forkrets -> __trapret -> sret` 进入 ELF 入口。装载失败会销毁新建的地址空间并保留原映像。

initproc 保持为内核守护线程。它为课程用户程序创建工作线程，工作线程执行 `execve` 后成为对应用户程序，退出后由 initproc 等待回收。这让测试程序可以正常退出，同时 initproc 继续收养孤儿进程。

用户 ELF 在构建时作为二进制数据链接进内核镜像，启动时随内核镜像进入内存。执行 `execve` 时，加载器才把 ELF 的各段映射到进程的用户地址空间。实验以嵌入映像提供可执行文件，常见操作系统则从文件系统读取可执行文件，并可在访问具体页面时按需加载。

### 功能模块三：用户进程复制与 COW

**负责人：** 2413404-邓耀飞。

#### copy_mm、dup_mmap 与 copy_range

`copy_mm()` 对 `CLONE_VM` 线程增加共享 mm 的引用计数。普通 fork 创建新 mm 和根页表，调用 `dup_mmap()` 复制 VMA，再由 `copy_range(..., share=true)` 为已有映射建立子进程 PTE。只读页共享原物理页，可写页清除 `PTE_W` 并设置软件位 `PTE_COW`，父子以只读权限映射同一物理页。修改父 PTE 后刷新对应 TLB。遍历时跳过没有有效映射的地址。

`PTE_COW` 使用 `PTE_SOFT` 中的一个软件保留位。它在页表项中记录“原本可写，当前因共享而只读”的状态。它不会授予硬件写权限，因此首次写入会触发 store page fault。

#### 写时复制缺页处理

Trap handler 将用户态 store page fault 交给 `do_pgfault()`。处理函数检查地址所在 VMA 的写权限、栈保护页和 PTE 标志，再根据物理页引用数更新映射。处理成功后保留 `epc`，让 CPU 重试原写指令。

- 引用数大于 1 时分配新物理页并复制 4 KiB 内容，用新的可写 PTE 替换当前进程映射。`page_insert()` 增加新页引用并减少旧页引用。
- 引用数为 1 时直接清除 COW 标记、恢复写权限并刷新 TLB，不再复制页面。
- 地址无效、VMA 不可写或故障不符合 COW 条件时返回错误，用户进程按异常退出路径结束。

| 原状态 | 事件 | 结果 |
|---|---|---|
| 私有可写页 | fork | 父子共享物理页，两个 PTE 都进入 COW 状态 |
| 共享 COW 页 | 某个进程写入且引用数大于 1 | 写入进程得到私有可写副本，其余映射继续使用旧页 |
| COW 页只剩一个引用 | 最后一个持有者写入 | 原页恢复可写，物理页号保持原值 |
| 真正只读页 | fork 或尝试写入 | fork 可共享，写入仍按权限错误处理 |

`copy_to_user()` 逐页检查用户映射，先处理 COW，再写入解析得到的物理页。这个检查也用于 `waitpid()` 写回退出码。修改 PTE、维护物理页引用和刷新 TLB 属于同一次状态更新。当前验证环境为单核 QEMU。

Dirty COW 涉及写权限检查与写时复制状态在并发操作中失去一致性。这里通过检查 VMA 权限、当前 PTE 和 COW 标志约束写入，并由同一缺页处理函数处理用户写故障和内核写回。实验验证覆盖单核上的父子写隔离和内核写回，多核并发下的页表同步和引用生命周期需要另行验证。

#### COW 用户测试

新增 `code/user/cowtest.c`，分别修改初始化数据、BSS 和栈变量。子进程验证自己的写入成功，父进程验证原值保持原样。父进程也检查 `waitpid()` 写回的退出码，并在子进程退出后再次写入，覆盖只剩一个映射时继续写入的行为。

## 五、测试与验证

2026-12-01 在 WSL Ubuntu、`riscv64-unknown-elf-gcc 14.2.0`、QEMU 4.1.1 和 OpenSBI v0.4 环境执行：

```bash
cd /mnt/d/Desktop/CODE/os/OS2026/code
export PATH=/opt/qemu-4.1.1/bin:$PATH
make clean
make -j2
timeout 25s qemu-system-riscv64 -machine virt -nographic -bios default \
  -device loader,file=bin/ucore.img,addr=0x80200000 \
  -monitor none -no-reboot -serial file:/tmp/lab5-qemu.txt
```

全量内核和用户程序编译链接成功。QEMU 完成物理内存、页表与 VMM 自检，initproc 启动全部选定的用户程序。串口输出包含：

```text
hello pass.
cowtest pass.
forktest pass.
yield pass.
badarg pass.
waitpid 76 ok.
exit pass.
pgdir pass.
testbss may pass.
Lab5 user and COW tests completed.
```

`cowtest` 验证 data、BSS 和栈页面的父子隔离，以及子进程退出后父进程单引用页面恢复写权限。`forktest` 验证 32 个子进程创建与等待；`forktree` 验证进程树；`waitkill` 验证等待、杀死睡眠进程与父进程；`badarg` 验证非法 PID 和用户指针；`faultread`、`faultreadkernel` 检查用户越界访问会终止对应进程。所有测试由 initproc 收尾后仍继续运行时钟，没有内核 panic。

课程 `make grade` 当前不能运行。Makefile 引用了分支中不存在的 `code/tools/inject.py` 和 `code/tools/grade.sh`，实际执行在测试注入前报 `No such file or directory`。因此本次记录 QEMU 用户态集成结果，不填写课程评分分数。QEMU 串口完整输出保存在被 `.gitignore` 忽略的本地文件 `report/logs/lab5-final-qemu.txt`。

## 六、实验总结与收获

### 对操作系统的理解

用户态程序需要独立的地址空间语义、受控系统调用和用户/内核栈切换，不能直接沿用纯内核线程假设。更完整的文件系统加载、多核同步等内容不属于当前迁入阶段的实现。

### AI 协作开发的经验

跨实验复用需要核对数据结构、符号导出及特权级变化，逐函数迁入并编译检查可以及时发现接口差异。
