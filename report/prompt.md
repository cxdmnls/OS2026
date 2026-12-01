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

## 张岩：ELF 加载与用户程序启动（集成补全）

[PROMPT]

在现有 Lab5/RISC-V uCore 框架中补齐用户 ELF 装载和首次进入用户态的路径，使系统能从内核线程创建用户地址空间、装入 ELF、建立用户栈并通过 `sret` 进入程序入口。保留现有用户链接脚本、系统调用、进程生命周期和 COW 接口。

[RELY]

- ELF 文件结构由 `libs/elf.h` 定义，loadable segment 的地址、文件偏移、文件长度、内存长度和权限由 program header 提供。
- `mm_create()`、`setup_pgdir()`、`mm_map()`、`pgdir_alloc_page()`、`exit_mmap()`、`put_pgdir()` 管理新地址空间。
- 用户程序从 `UTEXT` 附近链接，用户栈顶为 `USTACKTOP`，预留长度为 `USTACKSIZE`；`VM_STACK` 的低端 guard 页不应映射。
- `struct trapframe` 记录用户入口 `epc`、用户 `sp` 和返回特权级状态；`forkrets()` 与 `__trapret` 已提供首次恢复路径。
- 当前进程内核栈由 `current->kstack` 指向，用户线程启动后仍需保留有效内核栈供 Trap 使用。

[GUARANTEE]

保持 `do_execve(const char *name, size_t len, unsigned char *binary, size_t size)` 接口和现有 ELF 格式，不改变系统调用 ABI、Trap frame 布局或用户链接脚本。

[SPECIFICATION]

Pre-Condition：当前进程具有有效内核栈；输入二进制在内核可读，长度覆盖 ELF header 和 program header 表。
Post-Condition：成功时建立独立页表和 VMA，复制各 load segment 文件内容、清零 BSS、建立用户栈，并从 ELF entry 返回 U 模式；失败时释放新地址空间且保留当前映像。
Case 1：只加载 `ELF_PT_LOAD` 段，检查文件范围、内存长度、地址溢出和用户地址范围。
Case 2：栈区保留首个 guard 页，其余页面映射为用户可读写。
Case 3：提交新映像后切换 satp 并刷新 TLB，释放旧 mm 的最后引用，构造用户 trapframe 并经 `forkrets()` 返回。
Requirements：不让用户态直接访问内核映像或内核栈；不在新映像装载失败时破坏旧地址空间；以实际 QEMU 运行记录装载和首次执行结果。

## 邓耀飞：用户进程复制与 COW

[PROMPT]

实现 Lab5 用户进程地址空间复制和写时复制。完成 `copy_mm()`、`dup_mmap()`、`copy_range()`、`do_pgfault()` 及 Trap 中用户 store page fault 的 COW 分发，并加入能验证父子写隔离的用户测试。保持 Lab5 的进程树、用户 ELF、syscall 和页表接口。

[RELY]

- `struct mm_struct` 用 `mm_count` 记录共享地址空间引用，`mmap_list` 保存有序 VMA；`proc_struct.pgdir` 保存页表根物理地址，`mm->pgdir` 保存内核虚拟地址。
- `CLONE_VM` 表示线程共享同一 mm。普通 fork 创建新 mm、页表根和 VMA，再复制有效页映射。
- `page_insert()` 维护 Page 引用计数并刷新目标 TLB；`exit_mmap()` 撤销用户页映射并回收空页表，调用前 mm 引用数必须为零。
- `PTE_SOFT` 是 PTE 中保留给软件使用的位；`PTE_W` 表示硬件可写；`CAUSE_STORE_PAGE_FAULT` 标识写缺页；`VM_WRITE` 表示 VMA 允许写。
- `trapframe.tval` 保存导致 page fault 的地址，`trap_in_kernel(tf)` 可区分来自 U 模式或 S 模式的故障。
- `user_mem_check()` 验证 VMA 范围和用户读写权限，`page2kva()` 可在内核中访问物理页内容。

[GUARANTEE]

实现并保持 `copy_range(pde_t *to, pde_t *from, uintptr_t start, uintptr_t end, bool share)`、`dup_mmap(struct mm_struct *to, struct mm_struct *from)`、`copy_mm(uint32_t clone_flags, struct proc_struct *proc)` 和 `do_pgfault(struct mm_struct *mm, uint32_t error_code, uintptr_t addr)` 的既有接口。COW 标记使用 PTE 软件保留位，不改变硬件 PPN 与权限字段。

[SPECIFICATION]

Pre-Condition：源页表、VMA 和页引用计数一致；普通 fork 的目标 mm 尚未对外可见；page fault 处理运行于对应进程上下文。
Post-Condition：普通 fork 得到独立 mm 和 VMA，初始共享可写物理页并标记 COW；首次写入后父子数据隔离；共享 mm 的线程只增加 mm 引用。
Case 1：只读映射在父子间共享，不增加写权限。
Case 2：可写映射在父子 PTE 中清除 `PTE_W` 并设置 COW 标记，页引用计数增加，父进程旧 TLB 项失效。
Case 3：COW store fault 且旧物理页引用数大于 1 时，分配页面、复制 4 KiB 内容并替换当前映射。
Case 4：COW 页引用数为 1 时，原地清除 COW 标记、恢复写权限并刷新 TLB，不复制页面。
Case 5：缺页地址不在可写 VMA、PTE 无效或非 COW 时返回错误，用户进程沿异常退出路径处理。
Case 6：分配或映射失败时回收本次新页面和目标地址空间已建立的映射，父进程已有数据和引用保持一致。
Requirements：验证初始化数据、BSS、栈变量的父子写隔离；验证子进程退出后单引用页面可以直接恢复写权限；记录完整构建和 QEMU 用户程序输出，不把缺失的评分脚本描述成评分通过。
