# Lab5 Prompt 记录

## 常侯鑫：前置代码迁入

以下是实际迁入任务的结构化整理。

[PROMPT]

将提供的 Lab5 框架整理到独立 lab5 分支，参考 GitHub 对应 Lab2、Lab3、Lab4 分支补齐前置代码，使物理内存、页映射、内核线程调度及 Trap 基础可供后续用户进程模块使用。当前阶段仅迁入和适配基础，不实现新的系统调用、用户程序加载、用户地址空间复制或 COW。

[RELY]

- Lab2 已完成 First-Fit，Lab4 已整合物理内存初始化、普通页映射和内核线程切换。
- Lab5 的分配器自检对应 First-Fit，default_pmm.h 将 free_area 声明为外部变量。
- Lab5 提供进程树 set_links/remove_links、新增 PCB 字段及支持用户栈切换的 SAVE_ALL。
- 返回用户态时 sscratch 应保存可用的内核栈顶；在内核态运行时 sscratch 为零。

[GUARANTEE]

按函数迁入，保留原作者实验标记和学号，保留 Lab5 新接口、自检、用户程序及评分文件。新增实验功能的 YOUR CODE 标记暂时保留，后续由对应负责人完成。

[SPECIFICATION]

Pre-Condition：工作区干净，读取远程对应分支，保护已完成的实验成果。
Post-Condition：独立 lab5 分支采用 code/ 与 report/ 布局，基础目标文件能够编译。
Case 1：First-Fit 实现匹配 Lab5 自检及 free_area 导出要求。
Case 2：迁入 page_init、page_insert、page_remove，保留 Lab5 已提供的批量解除映射和页表回收接口。
Case 3：迁入内核线程基础，新增 PCB 字段初始化，登记使用 Lab5 进程树接口，保留唤醒时清除 wait_state 的逻辑。
Case 4：Trap 恢复按 SPP 设置 sscratch，最后恢复 sp，保留 Lab5 的 SAVE_ALL、forkrets 和用户态返回检查。
Requirements：不以目标编译成功代替完整运行或评分；不提交或推送。

## 常侯鑫：系统调用与进程生命周期

以下记录本阶段实际实现要求与边界。

[PROMPT]

在 Lab5 现有 Trap、PCB、进程树及用户内存检查接口上实现系统调用入口与分发，并完成 `do_exit()`、`do_wait()`、`do_yield()`、`do_kill()`。按 RISC-V ABI 从 `a0` 读取系统调用号、从 `a1` 至 `a5` 读取参数，结果放回保存现场的 `a0`。用户 `ecall` 返回后跳过 4 字节指令。覆盖 Lab5 已定义的系统调用号，非法或未实现的编号返回 `-E_INVAL`。

退出时拒绝 idle/init 进程退出；切换至内核页表后释放最后引用的用户地址空间，保存退出码并将进程置为 zombie，唤醒等待其退出的父进程，将子进程转交 init，保留当前内核栈和 PCB 供父进程回收。等待支持指定 PID 与 PID 0（任意子进程），验证可选退出码指针；发现 zombie 时复制退出码、解除哈希和父子链表关系并释放其内核栈及 PCB；仍有目标子进程时登记 `WT_CHILD` 并休眠，不存在目标子进程时返回错误。yield 请求重新调度。kill 验证目标 PID，拒绝杀死 idle/init、zombie 或已在退出的进程，并设置退出标记、唤醒可中断的睡眠目标。

[RELY]

- `trap()` 进入时将当前 Trap frame 暂存于 `current->tf`；系统调用入口使用项目现有 `syscall()` 接口。
- `proc_struct` 已包含 `exit_code`、`wait_state`、父子关系链表及 `PF_EXITING`；调度器和 `wakeup_proc()` 使用已有进程状态约定。
- `user_mem_check()`、`copy_from_user()`、`copy_to_user()` 用于检查并访问用户空间；退出地址空间前不得继续依赖旧用户指针。
- 当前分工中用户程序加载和地址空间复制由队友实现；不改写其 `do_execve()`、`copy_mm()` 等模块。

[GUARANTEE]

保持 Lab5 系统调用号、函数接口和既有成员标记；只实现本阶段负责的 Trap 系统调用入口/分发及进程退出、等待、让出和终止请求。资源回收顺序必须保证退出进程不在当前页表仍被使用时释放该地址空间，且不释放仍在运行栈上的 PCB/内核栈。

[SPECIFICATION]

Pre-Condition：Lab5 前置迁入已完成，工作分支为 `lab5`，后续用户程序加载与进程复制模块尚未集成。
Post-Condition：三个负责对象文件可编译；阶段测试中的进程创建、系统调用入口/非法编号和进程控制检查通过；不声称整套 Lab5 完成。
Case 1：用户 `ecall` 前进 `epc` 并按系统调用号分发，返回值写回 `a0`。
Case 2：wait 发现僵尸子进程时回收资源；没有子进程时返回错误；有未退出子进程时休眠并在子进程退出后继续检查。
Case 3：kill 对无效 PID 或禁止终止的进程返回错误；对有效目标设置退出标记，并唤醒可中断睡眠目标。
Case 4：yield 设置重调度请求；用户异常退出通过进程退出路径清理。
Requirements：不修改队友负责的 ELF 加载、地址空间复制和 COW 实现；不加入未实际运行的测试或结果；临时验证桩与脚本不得提交；不执行 git commit 或 push。

## 邓耀飞：用户程序加载与双重 GDB

[PROMPT]

检查 Lab5 的用户程序启动链路，从 `init_main()`、`user_main()` 跟到 `load_icode()` 和 `forkrets()`。结合 Makefile 说明内嵌 ELF 何时随内核进入物理内存，以及何时被映射到进程的用户地址空间。用 `hello` 构建测试镜像，在 WSL 的 QEMU 4.1.1 上分别调试 uCore 和 QEMU，记录首次进入 U 态以及 `getpid()` 从 `ecall` 到 `sret` 的现场，整理可复现的演示命令和截图位置。

[RELY]

- Makefile 将用户 ELF 嵌入内核，`obj/__user_hello.out` 和 `bin/kernel` 分别提供用户程序与内核符号。
- `load_icode()` 设置 trapframe 的 `epc`、用户 `sp` 和 `sstatus`，`forkrets()` 通过公共 Trap 返回路径恢复它们。
- WSL 中用 `gdb-multiarch` 连接 QEMU 远程调试端口，用宿主 `gdb` 调试带符号的 QEMU 4.1.1。

[GUARANTEE]

- 启动过程与调试结果以当前分支的源码、反汇编和实际断点输出为准。
- 源码学号标记与小组分工一致，保留前序实验已有的归属标记。

[SPECIFICATION]

Pre-Condition：Lab5 已集成，`make build-hello` 能生成内核镜像与用户 ELF。
Post-Condition：能复现首次进入用户态和 `getpid()` 的完整往返，报告记录两个 GDB 观察到的现象。
Case 1：在装载后核对 ELF 入口、用户栈顶和 `SPP`，跟踪 `sret` 到 `_start`。
Case 2：在用户 `ecall` 前核对 `a0 = SYS_getpid`，在 QEMU 异常处理函数处核对 U 态异常号。
Case 3：在内核分发后核对返回地址和返回值，命中 QEMU 的 `helper_sret()`，确认返回到 `ecall` 后一条指令。

Requirements：使用实际调试输出验证，截图由演示者完成。

## 张岩：普通 fork 与地址空间复制

以下是普通用户进程复制阶段的实现要求与边界。

[PROMPT]

在常侯鑫已完成系统调用入口和进程生命周期的基础上，扩展 `copy_mm()`、`dup_mmap()` 与 `copy_range()`，使非 `CLONE_VM` 的用户 `fork()` 获得独立的内存管理结构和 Sv39 页表根，并复制父进程的全部用户 VMA 与有效页映射。保留 `CLONE_VM` 的 mm 共享语义，保证用户 fork 返回后父子进程能够独立执行、退出和回收。

[RELY]

- `do_fork()` 已依次调用 `alloc_proc()`、`setup_kstack()`、`copy_mm()`、`copy_thread()` 和 `set_links()`。
- 用户地址空间由 `mm_struct`、VMA 链表和 Sv39 页表共同描述；`proc->pgdir` 保存页表根物理地址。
- `setup_pgdir()` 已通过复制内核页表根建立用户地址空间的内核映射。
- `page_insert()` 负责建立映射并维护 `Page.ref`，`exit_mmap()` 与 `exit_range()` 负责释放用户页和页表。

[GUARANTEE]

- `CLONE_VM` 只增加 mm 引用计数并共享页表，不复制 VMA 或物理页。
- 普通用户 fork 创建新的 mm 和页表根，逐项复制 VMA，并通过 `copy_range()` 建立独立映射。
- `copy_range()` 同时保留物理深拷贝和共享映射两种路径，共享路径必须正确维护引用计数。
- `copy_thread()` 保留父进程用户现场并将子进程 `a0` 置零，使子进程从 `fork()` 返回 0。
- 任一复制步骤失败时，只回收本次新创建且尚未登记的页、页表和 mm。

[SPECIFICATION]

Pre-Condition：Lab5 系统调用及 `exit/wait/yield/kill` 已可编译，内核线程创建和上下文切换已通过测试。

Post-Condition：用户进程的普通 `fork()` 能够创建独立地址空间，父子进程上下文分离，`fork/wait` 基本闭环可运行。

Case 1：`CLONE_VM` 路径只共享 mm，页表根不重新分配。
Case 2：非 `CLONE_VM` 路径复制全部 VMA 和有效用户 PTE，父子进程不共享页表根。
Case 3：`alloc_page()`、`setup_pgdir()` 或 `copy_range()` 失败时不泄漏已分配资源。
Case 4：子进程从系统调用返回时得到 0，父进程得到子进程 PID。

Requirements：不改变现有系统调用号和公共函数接口；不覆盖队友已完成的调度与生命周期逻辑；不执行 git commit 或 push。

## 张岩：COW 实现、状态转换与集成验证

以下是在普通 fork 基础上引入写时复制并完成集成验证的阶段要求。

[PROMPT]

将可写的用户页由 fork 时的物理复制改为 COW 共享：父进程和子进程的写权限同时撤销并设置软件 COW 标记。用户或内核代写用户内存触发 store page fault 时，只复制当前进程访问的页，恢复写权限并清除 COW 标记。补齐缺页装载路径、Trap 分发和用户进程启动集成，验证 fork、异常、等待和资源回收之间的状态转换。

[RELY]

- Sv39 PTE 的 `PTE_SOFT` 位可由软件使用，可用于记录 COW 状态。
- `copy_range()` 已可在复制子进程页表时更新父进程原 PTE。
- 用户写故障可由 `CAUSE_STORE_PAGE_FAULT` 与 `tf->tval` 定位。
- `copy_to_user()` 在 S 态代写用户栈时同样可能触发 COW 故障，不能只处理 U 态故障。

[GUARANTEE]

- 父子进程对可写 COW 页均无 `PTE_W`，但保留读、执行和用户权限。
- 任一方首次写入时分配新页、复制旧页内容、建立可写映射并撤销旧页引用。
- 只读代码页直接共享；从未映射的合法 VMA 按零页装载并赋予 VMA 对应权限。
- `PTE_COW` 必须在连续 fork 后继续保留，二次 fork 仍使用 COW。
- 页表切换、exec 替换地址空间以及 zombie 回收不得继续访问已经释放的用户页表。
- 普通深拷贝路径必须继续保留，不能在 COW 集成中删除。

[SPECIFICATION]

Pre-Condition：普通 fork 与地址空间复制已完成，用户程序能够通过系统调用运行。

Post-Condition：用户程序可进入 U 态；父子进程写隔离正确；fork、wait、异常退出与资源回收形成完整闭环。

Case 1：父进程中初始化数据，fork 后子进程修改，父进程数据保持不变。
Case 2：子进程修改栈变量后再次 fork，孙进程看到修改值，但父进程仍保留原值。
Case 3：`waitpid()` 向父进程栈写退出码时触发 COW，内核代写路径能够恢复并返回原调用。
Case 4：`copy_to_user()` 在写回前逐页检查用户 PTE，对 COW 页执行写故障处理，再通过物理页映射写入，避免 S 态直接写只读用户虚拟地址。
Case 5：连续创建 32 个子进程并全部等待回收，最终只剩 idle、init 和用户启动链上的既定进程。
Case 6：非法地址、除零、软件异常和越界写不会留下未回收的 mm、内核栈或 PCB。

Requirements：只在课程提供和队友已合并的接口上扩展；所有测试结论来自实际 QEMU 运行；保留可重复执行的 `user/cowtest.c`；不提交或推送。
