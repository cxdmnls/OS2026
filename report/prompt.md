# Lab6 提示词记录

## 常侯鑫 · 前置代码迁入

[PROMPT]

从提供的 Lab6 初始框架建立独立 lab6 分支。参考已完成的 Lab2 至 Lab5，补回前置依赖，保留 Lab6 调度器接口和测试。

[RELY]

小组 Lab5 分支包含 First-Fit、Trap、页表和进程管理实现。Lab6 框架提供调度类、运行队列、优先级系统调用和测试。

[GUARANTEE]

保留原实验标记和成员学号。PCB 调度字段、时钟节拍、RR 和 Stride 由各模块负责人实现。

[SPECIFICATION]

- 前置条件　导入 Lab6 框架。
- 后置条件　恢复物理内存、虚拟内存、进程生命周期、上下文切换、Trap 和系统调用。调度循环使用现有调度类接口。
- 验证　运行构建，区分目标文件编译、内核链接和运行结果。

## 常侯鑫 · 调度器框架更新

以下按实际实现任务和采用的规格整理。

[PROMPT]

在已迁入前序实验的 Lab6 框架上完成常侯鑫负责的功能模块一。对照指导书更新 alloc_proc 和 interrupt_handler，写出调度框架六项分析和从时钟中断到调度的流程图。

[RELY]

proc_struct 已定义 rq、run_link、time_slice、lab6_run_pool、lab6_stride、lab6_priority。可使用 list_init、skew_heap_init 及 sched_class_proc_tick。现有 trap 在返回用户态前检查 need_resched。

[GUARANTEE]

保留旧 PCB 初始化及其他中断分支。保留 lab6 注释并写入学号 2413603。保持已有调度类接口。

[SPECIFICATION]

- 前置条件　前序实验依赖与通用运行队列接口已接入。
- PCB 初始化　rq 为空，run_link 初始化为空链，斜堆节点初始化，time_slice 和 lab6_stride 为 0，lab6_priority 为 1。
- 定时器　每次节拍重设下一次事件、递增 ticks，并在 current 有效时调用 sched_class_proc_tick。周期诊断输出独立处理。
- 报告　说明调度类接口、运行队列、框架函数、初始化、调度流程及算法切换。记录实际验证结果。

## 常侯鑫 · Challenge 1

以下按实际实现决策和验证条件整理。

[PROMPT]

在现有 sched_class 框架上加入 FIFO 和非抢占 SJF，用同一组长短作业测量等待时间和周转时间。提供混合入队和短作业优先入队两组测试，并解释实测差异及适用范围。

[RELY]

已有 run_queue、run_link、rq、proc_num 及链表接口。测试可使用 fork、waitpid、gettime_msec 和 lab6_setpriority。空队列时由通用框架选择 idle。

[GUARANTEE]

新增策略通过现有接口注册，默认构建仍接入 RR。队列状态同步更新，同预计时长按先到顺序选择。测试结果来自实际 QEMU 输出。

[SPECIFICATION]

- FIFO 取队首。SJF 从可运行任务中选预计 CPU burst 最短者。两者运行期间不因时间片到期触发抢占。
- SJF 通过已有优先级接口传入正的时长估计，fork 在子进程入队前复制该估计。用构建宏显式选择 FIFO 或 SJF。
- 混合批次按 120、30、60 ms 创建，顺序批次按 30、60、120 ms 创建。记录每个作业首次执行和完成时间，汇总等待与周转。
- 分别构建并运行，核对执行顺序以及 schedbench 和 init 内存自检的通过输出。

## 张岩 · Round Robin

[PROMPT]

在现有 RISC-V uCore Lab6 工程中实现张岩负责的 Round Robin 调度类。只修改 `kern/schedule/default_sched.c` 的 `//lab6 function2 YOUR CODE` 位置，完成 `RR_init`、`RR_enqueue`、`RR_dequeue`、`RR_pick_next`、`RR_proc_tick`，定义名为 `RR_scheduler` 的 `default_sched_class`，并把标记写为 `//lab6 function2 2411834`。

[RELY]

`struct sched_class` 固定五个接口。`struct run_queue` 提供 `run_list`、`proc_num`、`max_time_slice` 和 `lab6_run_pool`；`struct proc_struct` 提供 `rq`、`run_link`、`time_slice`、`need_resched`。通用框架负责在唤醒时入队、在调度时选择并出队，并排除 `idleproc`。

[GUARANTEE]

不修改其他调度策略和 PCB 布局。所有队列操作必须同步 `run_link`、`proc->rq` 和 `rq->proc_num`。空队列返回 `NULL`；重复入队和错误出队用断言拒绝；时间片无效时在入队阶段重置；时间片归零时设置 `need_resched`。

[SPECIFICATION]

- `RR_enqueue` 加入队尾；`RR_pick_next` 返回队首；`RR_dequeue` 将被选进程从就绪队列移除并执行 `list_del_init`。
- 两个进程依次入队时先选第一个；第一个进程重新入队后，下一次必须选择第二个。
- 时间片从 1 递减到 0 后，`need_resched` 必须为 1。
- QEMU 启动应显示 `sched class: RR_scheduler`，用户进程和 init 内存自检正常。
- RR 下 `priority.c` 的五个子进程份额应近似相等；本实验实测为 `1 1 1 1 1`。

## 张岩 · Challenge 2

[PROMPT]

在 uCore Lab6 调度框架下实现单 CPU、教学用途的简化 CFS，放入新的 `kern/schedule/cfs_sched.c`，不要修改 Stride、FIFO 或 SJF 的实现。定义 `cfs_sched_class`，完成五个调度接口，并通过 `CFS_SCHED` 编译开关选择。

[RELY]

PCB 没有专用 CFS 字段，可以在该挑战类中复用 `lab6_stride` 作为虚拟运行时间、`lab6_priority` 作为权重、`lab6_run_pool` 作为最小堆节点。现有 `skew_heap_*` 接口提供插入和删除。

[GUARANTEE]

优先级 0 归一化为 1。每个 tick 的虚拟时间增量为 `CFS_VRUNTIME_SCALE / weight`。只有当 `lab6_stride == 0` 的首次运行任务才对齐到 `min_vruntime`；已运行任务重新入队时保留虚拟时间。`min_vruntime` 只根据就绪队列最小节点单调推进。入队、出队必须同步堆根、`proc->rq` 和 `proc_num`。

[SPECIFICATION]

- 空斜堆返回 `NULL`，否则选择虚拟时间最小的任务。
- 两个不同权重任务运行相同 tick 后，低权重任务的虚拟时间增量应更大。
- 五任务 1000 tick 模拟的实际 tick 数与理论权重份额误差不超过 50。
- `priority.c` 在 CFS 下应呈现随优先级增长且接近 1:2:3:4:5 的份额。
- 默认构建仍为 RR，只有 `-DCFS_SCHED` 时选择 `cfs_sched_class`。

## 邓耀飞 · Stride Scheduling

[PROMPT]

在 uCore Lab6 的 `kern/schedule/default_sched_stride.c` 中使用最小斜堆实现 Stride 调度算法。完成比较函数 `proc_stride_comp_f` 和 `stride_init`、`stride_enqueue`、`stride_dequeue`、`stride_pick_next`、`stride_proc_tick` 五个调度接口，定义 `stride_sched_class`，并在 `sched_init()` 中通过 `LAB6_SCHED_STRIDE` 编译开关选择该调度类。

[RELY]

`alloc_proc()` 已初始化 PCB 中的 `lab6_run_pool`、`lab6_stride` 和 `lab6_priority`。`libs/skew_heap.h` 提供斜堆的插入和删除操作，可用 `le2proc()` 从节点取得进程。`schedule()` 在 `pick_next` 返回后立即调用 `dequeue`，时钟中断通过 `sched_class_proc_tick()` 将节拍交给当前调度类。

[GUARANTEE]

每次选择 stride 最小的进程，仅将其 `lab6_stride` 增加 `BIG_STRIDE / lab6_priority`。优先级为 0 时按 1 计算，步长最小为 1。取 `BIG_STRIDE = 0x7FFFFFFF`，比较时先做 32 位无符号减法，再将差值转为 `int32_t`，按符号返回 -1、0 或 1。入队和出队时同步更新堆根、`proc->rq` 和 `proc_num`。保留默认 RR 和已有扩展调度类。

[SPECIFICATION]

- 初始化及最后一个进程出队后，堆根为 `NULL`，`proc_num` 为 0，`stride_pick_next` 返回 `NULL`。
- 两个进程的 stride 均为 0、优先级分别为 1 和 2 时，各获选一次后的 stride 应分别为 `BIG_STRIDE` 和 `BIG_STRIDE / 2`。
- 在跨度小于 2³¹ 时，`0xFFFFFFFE` 应先于回绕后的 `0x00000002`。相同 stride 可任选其一。
- 有效剩余时间片继续使用，否则补到 5。时间片从 1 变为 0 时置 `need_resched`，重复 tick 不下溢。
- 启用 `-DLAB6_SCHED_STRIDE` 后，QEMU 应显示 `sched class: stride_scheduler`。运行 `priority.c`，观察窗口足够长时，五个子进程的累计计数之比应接近 1:2:3:4:5。
