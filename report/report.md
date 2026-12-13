# 操作系统实验报告

## 实验基本信息

| 项目 | 内容 |
|---|---|
| **实验名称** | Lab6 进程调度 |
| **小组成员** | 2413603-常侯鑫、2411834-张岩、2413404-邓耀飞 |
| **完成日期** | 2026 年 12 月 13 日 |

### 小组分工

| 成员 | 代码分工 | 报告与验证分工 |
|---|---|---|
| 2413603-常侯鑫 | 前置迁入、模块一、Challenge 1 | 调度框架六项分析、流程图、FIFO 与 SJF 的定量对比 |
| 2411834-张岩 | 模块二 RR、Challenge 2 | RR 实现与分析、拓展思考、CFS 设计及验证 |
| 2413404-邓耀飞 | 模块三 Stride | Stride 实现与证明、QEMU 演示和最终评分汇总 |

## 一、实验目的

理解 uCore 如何通过调度类管理运行队列，掌握时钟节拍、时间片和上下文切换之间的关系。实现 RR 与 Stride，观察时间片轮转和按优先级分配 CPU 的差异。比较 FIFO 和非抢占 SJF 对等待时间和周转时间的影响。

## 二、实验环境

常侯鑫的调度基础和 Challenge 1 在 WSL Ubuntu 24.04、SiFive GCC-Metal 10.2.0、QEMU 4.1.1 下构建和验证。

| 成员 | AI 编程工具 | 底层模型 | 备注 |
|---|---|---|---|
| 2413603-常侯鑫 | Codex | 本次模型版本待确认 | 前置迁入、调度框架、FIFO 与 SJF |
| 2411834-张岩 | Codex | GPT-5 | RR、CFS、Prompt 与验证记录 |
| 2413404-邓耀飞 | Codex | GPT-6 | Stride、QEMU 演示与整组评分 |

## 三、实验整体逻辑分析

### 2.1 本章节的逻辑主线

调度框架负责管理可运行进程以及何时切换，调度策略通过统一接口决定进程排列、选择和时间片处理。等待、退出、主动让出 CPU 和时钟中断都可以让调度器重新选择进程。

### 2.2 功能的逐步实现

先复用前序实验的内存管理、Trap 和进程生命周期，再初始化 PCB 的调度字段并接通时钟节拍。接着用 RR 验证入队、时间片递减和轮转，用 Stride 验证不同优先级下的 CPU 分配。扩展练习沿同样的接口接入其他调度策略。

## 四、实验内容与实现

### 前置代码迁入

**负责人**　2413603-常侯鑫

沿用已集成的 Lab5 代码，补回 Lab2 First-Fit 和物理页初始化、Lab3 Trap 入口、Lab4 页表操作和上下文切换、Lab5 ELF 装载、进程退出和回收、系统调用及 COW。保留原实验和作者标记，保留 Lab6 的取时间与设置优先级系统调用。前置构建发现迁入的缺页处理需要在头文件补声明，也需要为 COW 补页表标志。补齐后对象文件编译完成，默认镜像的链接需要模块二提供调度类。 [前置提示词](prompt.md#常侯鑫--前置代码迁入)

### 功能模块一 · 调度框架准备、更新和理解

**负责人**　2413603-常侯鑫

#### 模块功能描述

- `alloc_proc()` 保留旧 PCB 初始化，新增 `rq = NULL`、空的 `run_link`、`time_slice = 0`、经 `skew_heap_init()` 初始化的堆节点、`lab6_stride = 0` 和 `lab6_priority = 1`。可运行状态由后续的创建和唤醒逻辑决定。时间片由调度类入队时分配，默认优先级 1 也为步长计算提供了正数。 [alloc_proc](../code/kern/process/proc.c)
- `interrupt_handler()` 在每次 `IRQ_S_TIMER` 中重新设置下一次时钟、增加 `ticks`，并在 `current` 有效时调用 `sched_class_proc_tick(current)`。周期打印继续单独处理。普通进程由当前调度类消费节拍，idle 由框架直接设置重调度标志。 [中断处理](../code/kern/trap/trap.c) · [调度接口](../code/kern/schedule/sched.c)

#### 任务三 · 调度框架六项分析

1. **调度类接口。** `init` 在启动时初始化队列，`enqueue` 在普通进程被唤醒或仍可运行的当前进程需要重新参与调度时调用，`pick_next` 选择下一进程，`dequeue` 将选中的进程从就绪队列移出，`proc_tick` 在时钟节拍到来时处理运行中的进程。函数指针让策略共享同一套调度调用流程。
2. **运行队列。** 本组 Lab5 的调度器直接遍历全局 `proc_list`，没有独立的 `struct run_queue`。Lab6 用专门的就绪队列管理可运行进程，`run_list` 支持 RR 的队尾入队和队首选择，`lab6_run_pool` 支持 Stride 的斜堆查最小值，`proc_num` 和 `max_time_slice` 记录队列规模和时间片上限。两种容器由各自的策略使用。
3. **框架函数变化。** `sched_init()` 绑定策略和队列。相比 Lab5，`wakeup_proc()` 除了改变状态和清除等待原因，还把符合条件的进程交给策略入队。`schedule()` 将仍可运行的当前进程重入队，通过策略选出并移除下一进程，空队列时回到 idle。
4. **启动初始化。** `kern_init()` 在 `vmm_init()` 以后、`proc_init()` 以前调用 `sched_init()`。它初始化计时器链表，设置当前调度类和全局运行队列，并调用策略的 `init`。默认策略由 `default_sched_class` 提供，后续创建 init 时调度队列已经可用。
5. **调度流程。** 时钟节拍驱动 RR 和 Stride 消耗时间片。用完时设置 `need_resched`，用户态 Trap 返回前消费该请求。进程也可能从 `do_wait()`、`do_exit()` 等路径直接调度。
6. **策略切换。** 新策略提供五项接口和一个 `struct sched_class` 实例，加入内核构建，再在 `sched_init()` 选择相应实例。队列规则与时间片逻辑通过回调生效。Challenge 1 通过构建宏选择策略。 [启动](../code/kern/init/init.c) · [调度结构](../code/kern/schedule/sched.h) · [调度实现](../code/kern/schedule/sched.c)

```mermaid
flowchart TD
    A["时钟中断 IRQ_S_TIMER"] --> B["重设下一次时钟，ticks 加一"]
    B --> C["sched_class_proc_tick(current)"]
    C --> D["RR 或 Stride 的 proc_tick 更新时间片"]
    D --> E{"返回用户态前 need_resched 为 1？"}
    E -- 否 --> F["恢复现场，sret"]
    E -- 是 --> G["schedule 清除 need_resched"]
    X["wait 或 exit 主动调度"] --> G
    G --> H["若当前进程仍可运行且非 idle，enqueue"]
    H --> I["pick_next"]
    I --> J{"就绪队列有进程？"}
    J -- 有 --> K["dequeue 选中进程"]
    J -- 无 --> L["选择 idle"]
    K --> M["目标与 current 不同时 proc_run"]
    L --> M
```

#### 最终提示词

见 [模块一提示词和规格](prompt.md#常侯鑫--调度器框架更新)。

#### 实现迭代过程

实现时对照 `proc_struct` 和调度器队列接口，明确 PCB 分配与唤醒入队的先后顺序。旧时钟逻辑每 100 tick 才设置一次调度标志，Lab6 将每次 tick 都交给调度类，周期打印只保留观测用途。两种 Challenge 镜像均以这一框架启动，RR 和 Stride 的时间片验收由对应模块补充。

### 功能模块二 · Round Robin

**负责人**　2411834-张岩

#### 模块功能描述

RR 实现在 [default_sched.c](../code/kern/schedule/default_sched.c)，保留 `//lab6 function2 2411834` 标记。`RR_init` 初始化空链表和 `proc_num`，并把最大时间片设为 `MAX_TIME_SLICE`；`RR_enqueue` 用 `list_add_before` 把进程加入队尾，在 `time_slice <= 0` 或超过上限时重置，并同步 `proc->rq` 和 `proc_num`；`RR_dequeue` 用 `list_del_init` 移除进程、清空所属队列并减少计数；`RR_pick_next` 选择队首，空队列返回 `NULL`；`RR_proc_tick` 在每个 tick 递减时间片，归零时设置 `need_resched`。最后通过 `default_sched_class` 注册五个接口。

入队前断言 `run_link` 为空，可阻止重复入队；出队断言 `proc->rq == rq` 且链接有效，避免删除错误队列。框架不把 `idleproc` 放入 RR 队列。因此，`run_link`、`proc->rq` 和 `rq->proc_num` 在入队、出队和空队列场景中保持一致。

Lab5 的 `schedule()` 直接遍历 `proc_list` 寻找可运行进程；Lab6 则先重新入队仍可运行的当前进程，再通过 `pick_next` 和 `dequeue` 调用当前策略。若继续使用 Lab5 的选择方式，RR 的时间片、队尾轮转和后续 Stride 调度类都不会参与调度，策略与框架也无法解耦。

#### 最终提示词

在 [prompt.md](prompt.md) 的 RR 章节放入实际使用的完整提示词及规格。

#### 实现迭代过程

首次注入测试既检查 `RR_scheduler` 的五个回调，也验证两个进程的队尾轮转：第一个进程出队后重新入队，下一次 `pick_next` 必须返回第二个进程。构建时还检查了时间片从 1 递减到 0 后 `need_resched` 的变化。RR 默认启动与 `priority.c` 对照均正常，优先级 1 到 5 的五个 CPU 密集子进程最终归一化份额为 `1 1 1 1 1`，说明 RR 在该测试中不按优先级偏置。

![RR priority 实测](images/rr-priority.png)

串口日志见 [rr-priority.log](logs/rr-priority.log)。RR 的优点是实现简单、饥饿风险低且响应时间有上界；缺点是不能区分优先级，时间片过大降低交互响应，过小则增加中断和上下文切换开销。如果要支持优先级，需要定义优先级到时间片的映射、默认优先级和运行中改优先级规则；当前实现只有单个静态运行队列，不支持多核、每 CPU 队列和负载均衡。

### 功能模块三 · Stride Scheduling

**负责人**　2413404-邓耀飞

#### 模块功能描述

[default_sched_stride.c](../code/kern/schedule/default_sched_stride.c) 用最小斜堆保存可运行进程。`stride_init` 清空堆根和计数，设置 5 tick 时间片。`stride_enqueue` 插入 PCB 内嵌的 `lab6_run_pool` 节点，保留合法剩余时间片，耗尽或越界才重置。`stride_dequeue` 删除节点并清空链接。两者同时更新堆根、`proc->rq` 和 `proc_num`。

`stride_pick_next` 在空堆返回 `NULL`，否则用 `le2proc` 从堆根得到进程，只给它加一次步长。优先级 0 按 1 计算，若整数除法得到 0 则步长取 1。框架随即移除堆根，合并两个子堆，下一次入队才按新值排序。`stride_proc_tick` 只递减正时间片，归零时设置 `need_resched`。五个回调注册到 `stride_sched_class`，由 [sched_init()](../code/kern/schedule/sched.c) 按编译开关选择。

**为什么最大差值不超过最大步长？** 假设固定的一组进程从相同的 stride 开始且持续就绪。用未回绕的理论值分析，设当前最小值为 m，最大步长为 P。初始跨度为 0。若所有值都在 [m, m + P] 内，一次调度只把最小值增加至多 P，其余值不变。新最小值不会降低，新最大值至多为 m + P，归纳得跨度始终不超过 P。中途加入或长期睡眠后带着旧值返回的进程可能打破此前提。

**BIG_STRIDE 如何取值？** 32 位环形计数要求比较距离严格小于 2³¹，故取 `0x7FFFFFFF`，权重为 1 时也满足上界。比较器先做无符号减法再转为 `int32_t`。例如 `0xFFFFFFFE - 2` 解释为 -4，回绕前的进程排在前面。`skew_heap_merge` 判断的是 `comp(a, b) == -1`，因此还需把 -4 转为 -1。

**为什么长期份额近似正比于优先级？** 设进程 i 的权重为 wᵢ，步长为 pᵢ，获选 nᵢ 次后累计增加 nᵢpᵢ。由差值上界，任意两项累计增量之差有界，运行越久，相对误差越小。因此获选次数之比趋近步长的反比。当 pᵢ ≈ BIG_STRIDE / wᵢ，且各进程基本用完整个等长时间片时，CPU 份额约为 wᵢ / Σwⱼ。频繁阻塞、整数截断和极大权重下的最小步长限制都会影响该近似。

#### 最终提示词

见 [prompt.md](prompt.md#邓耀飞--stride-scheduling)。提示词明确了 Stride 的调度规则与验证目标，并列出了斜堆操作、stride 回绕比较、步长计算和时间片边界的验收条件。

#### 实现迭代过程

先对照斜堆源码检查比较器返回值，再沿 `schedule()` 核对选取、步长更新和删除的顺序。注入测试验证了最小值选择、步长增加、时间片耗尽与清空队列。回绕与零权重按上述代码路径核对。短窗口的计数随权重递增，但取整后有重复值，因此又在临时副本中延长观察时间，结果见第五节。

### Challenge 1 · FIFO 与非抢占 SJF

**负责人**　2413603-常侯鑫

`challenge_sched.c` 中的两种策略共用链表初始化、队尾入队和出队。入队和出队同步维护 `run_link`、`rq`、`proc_num`。FIFO 取队首，选择开销为 O(1)。SJF 线性扫描预计运行时间，选择开销为 O(n)，同长度保留先到者。两种策略都通过阻塞、退出或主动让出触发切换。SJF 模式复用优先级设置接口携带正的预计 CPU burst，子进程在 fork 中于入队前继承该估计。其他模式沿用默认优先级语义。 [调度策略](../code/kern/schedule/challenge_sched.c) · [测量程序](../code/user/schedbench.c)

测试使用三个都在本批首次调度前就绪的 CPU 作业。等待时间按统一批次起点到首次运行计，周转时间按批次起点到完成计。每个作业的 CPU burst 由测试程序指定并用内核 tick 计时，数据用于比较该受控负载。

| 负载及策略 | 实际执行顺序（ms） | 总等待（ms） | 平均等待（ms） | 总周转（ms） | 平均周转（ms） |
|---|---|---:|---:|---:|---:|
| 混合批次 FIFO | 120 → 30 → 60 | 270 | 90 | 480 | 160 |
| 混合批次 SJF | 30 → 60 → 120 | 120 | 40 | 330 | 110 |
| 短作业先入队 FIFO | 30 → 60 → 120 | 120 | 40 | 330 | 110 |
| 短作业先入队 SJF | 30 → 60 → 120 | 120 | 40 | 330 | 110 |

混合批次中，SJF 让短作业先完成，将平均等待缩短 50 ms。相同的 CPU 工作量下，两种策略的最后完成时刻都是约 210 ms。FIFO 适合强调到达顺序且无需时长估计的场景，长作业可能阻塞整批短作业。SJF 适合 CPU burst 可估计的批处理。持续不断到达的短作业可能使长作业等待很久。

测试最初使用系统自带 QEMU 8.2.2，串口停在固件输出。改用课程 QEMU 4.1.1 后，两种镜像均完成测量并通过 init 内存自检。提示词见 [Challenge 1](prompt.md#常侯鑫--challenge-1)。

### Challenge 2 · CFS

**负责人**　2411834-张岩

简化 CFS 位于独立的 [cfs_sched.c](../code/kern/schedule/cfs_sched.c)，标记为 `//lab6 Challenge 2 2411834`。由于 PCB 没有专用 CFS 字段，挑战类复用 `lab6_stride` 作为虚拟运行时间、`lab6_priority` 作为权重、`lab6_run_pool` 作为最小堆节点。每个 CPU tick 增加 `CFS_VRUNTIME_SCALE / weight`，调度时选择虚拟时间最小的任务；权重 0 归一化为 1。新任务仅在第一次运行、`lab6_stride == 0` 时对齐到 `min_vruntime`，已运行任务重新入队时保留其虚拟时间，避免优先级差异被追平。

CFS 只通过 `-DCFS_SCHED` 接入 `sched_init()`，默认构建以及 FIFO/SJF 构建的条件分支保持不变。第一次运行曾得到 `1 2 1 2 2`，原因是 `min_vruntime` 被当前任务持续推进，旧任务重新入队时被错误对齐。修复后，约 2 秒窗口内的优先级 1 到 5 份额为 `1 2 3 4 6`，与目标 1:2:3:4:5 接近；最高优先级的小幅超调来自离散时间片、子进程启动时间差和短观察窗口。该实现保留 CFS 的核心思想，但与 Linux 的红黑树、nice 权重表、调度周期、抢占阈值、调度组和 SMP 负载均衡仍有明显差异。

![CFS priority 实测](images/cfs-priority.png)

串口日志见 [cfs-priority.log](logs/cfs-priority.log)。

## 五、测试与验证

### 常侯鑫 · 模块一与 Challenge 1

在课程工具链环境中，从 `code/` 分别构建和运行。第二次将 `LAB6_SCHED_FIFO` 替换成 `LAB6_SCHED_SJF`，并重新清理构建。

```bash
make clean
make -j4 DEFS="-DLAB6_SCHED_FIFO -DTEST=schedbench -DTESTSTART=_binary_obj___user_schedbench_out_start -DTESTSIZE=_binary_obj___user_schedbench_out_size"
make qemu
```

两种镜像的串口均输出 `schedbench pass.` 和 `init check memory pass.`。混合批次的关键输出为 FIFO 的 `total wait 270, total turnaround 480 (ms)` 和 SJF 的 `total wait 120, total turnaround 330 (ms)`。

### RR、Stride 与整组评分

**负责人**　2413404-邓耀飞

#### QEMU 演示

本机使用 WSL、RISC-V GCC 14.2.0、QEMU 4.1.1 和 GDB Multiarch。在 `code/` 下执行以下命令。GCC 14 对原有 `kmalloc.c` 的整数转指针报错，此处仅将该诊断降为警告。切换策略前清理旧对象，使用环境变量传入 `DEFS`，让 `build-priority` 追加用户程序符号。

```bash
export PATH=/opt/qemu-4.1.1/bin:$PATH
export DEFS=-Wno-error=int-conversion
make clean
DEFS="$DEFS -DLAB6_SCHED_STRIDE" make -j6 build-priority
make qemu
```

先确认 `sched class: stride_scheduler` 和 `kernel_execve` 中的 `priority`，再看父进程通过 `waitpid` 回收的计数。出现 `init check memory pass.` 后可按 Ctrl+A 再按 X 退出。采集日志时用 `timeout` 在自检后停止 QEMU。

| 优先级 | PID | 理论份额 | 原版 2 秒 acc | 延长至 10 秒 acc | 10 秒实测份额 |
|---|---|---:|---:|---:|---:|
| 1 | 3 | 6.67% | 348000 | 1652000 | 7.11% |
| 2 | 4 | 13.33% | 656000 | 3144000 | 13.54% |
| 3 | 5 | 20.00% | 756000 | 4572000 | 19.69% |
| 4 | 6 | 26.67% | 1168000 | 6168000 | 26.56% |
| 5 | 7 | 33.33% | 1412000 | 7684000 | 33.09% |

[RR 对照](logs/rr-priority.log) 为 `1 1 1 1 1`。[原版 Stride](logs/stride-final.log) 为 `1 2 2 3 4`。五个子进程运行相同循环，acc 占总计数的比例可估计 CPU 份额。程序每 4000 次检查一次全局时间，子进程启动与退出时刻不同，且归一化时以第一个进程为分母再取整，短窗口会放大偏差。串口中父子打印有交错，表中按 PID 读取 acc。

仅在临时副本把 [priority.c](../code/user/priority.c) 的 `MAX_TIME` 从 2000 改为 10000 后重新构建，[长窗口](logs/stride-long.log) 得到 `1 2 3 4 5`。原版程序和评分用例保持不变。

![QEMU 两次串口日志摘录](images/stride-priority.png)

#### 整组评分

评分使用 `DEBUG_GRADE`。首次接通调试器后得分 30/60，串口显示旧的 `print_ticks()` 在第 100 tick 触发 `EOT`，此时用户程序尚未完成。将评分结束点移到 `init_main()` 回收全部子进程并通过自检之后，进入 `kmonitor(NULL)` 供脚本在 `readline` 停下。正常构建继续原调度循环。未改动评分脚本及注入断言。

本机用临时命令适配脚本需要的 GDB 名称和 RV64 架构。沿用上面的 PATH 和 DEFS，在同一 WSL 终端运行。

```bash
tools_dir=$(mktemp -d)
cat > "$tools_dir/riscv64-unknown-elf-gdb" <<'EOF'
#!/bin/sh
exec gdb-multiarch -iex 'set architecture riscv:rv64' "$@"
EOF
chmod +x "$tools_dir/riscv64-unknown-elf-gdb"
export PATH="$tools_dir:$PATH"
make grade GRADE_TMP="$tools_dir/rr"
DEFS="$DEFS -DLAB6_SCHED_STRIDE" make grade GRADE_TMP="$tools_dir/stride"
```

[默认 RR](logs/grade.log) 和 [Stride](logs/stride-grade.log) 均为 **60/60**。两次均通过 RR 接口 10 分、Stride 接口 10 分、priority 运行与回收 30 分、启动自检 10 分。评分脚本检查运行结果和关键输出，份额比例另由上表验证。

![两次 make grade 日志](images/grade.png)

## 六、实验总结与收获

### 对操作系统的理解

| 实验知识点 | 对应的 OS 原理 |
|---|---|
| 调度类函数指针和运行队列 | 调度策略通过同一套机制管理就绪进程，可独立替换选择规则。 |
| `proc_tick` 和 `need_resched` | 时钟驱动抢占，调度发生在允许进行上下文切换的路径。 |
| FIFO 与 SJF 指标比较 | 等待和周转反映选取顺序带来的体验差异，固定总工作量下的最后完成时间可能相同。 |
| `proc_run` 和上下文切换 | 进程换出时保存内核上下文，下次调度继续执行原内核路径。 |

多核运行队列、负载均衡、CPU 亲和性和真实工作负载的 CPU burst 估计是本实验未覆盖的 OS 原理。

### AI 协作开发的经验

先约定回调和状态不变量，再验证代码。对 SJF 尤其要明确“预计工作量必须在入队时可见”，否则各作业尚未得到 CPU 时，调度器只看到相同的默认值，测试无法体现最短作业优先。
