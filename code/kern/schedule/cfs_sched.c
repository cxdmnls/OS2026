#include <defs.h>
#include <list.h>
#include <proc.h>
#include <assert.h>
#include <default_sched.h>

/*
 * Lab6 Challenge 2: a single-CPU, simplified CFS scheduler.
 *
 * uCore does not reserve PCB fields for CFS, so this optional scheduler reuses
 * lab6_stride as the virtual runtime and lab6_run_pool as the RB-tree stand-in.
 * The skew heap is ordered by virtual runtime instead of Stride pass value.
 * lab6_priority is treated as the task weight.  A larger weight therefore makes
 * virtual time advance more slowly and gives the task a larger CPU share.
 */
#define CFS_VRUNTIME_SCALE (1U << 20)
#define CFS_TIME_SLICE 2
#define CFS_HEAP_TO_PROC(le) \
    to_struct((le), struct proc_struct, lab6_run_pool)

static uint32_t cfs_min_vruntime;

static uint32_t
cfs_weight(struct proc_struct *proc)
{
    return proc->lab6_priority == 0 ? 1 : proc->lab6_priority;
}

static int
cfs_compare(void *a, void *b)
{
    struct proc_struct *p1 = CFS_HEAP_TO_PROC(a);
    struct proc_struct *p2 = CFS_HEAP_TO_PROC(b);

    return p1->lab6_stride < p2->lab6_stride ? -1 : 1;
}

static void
cfs_update_min_vruntime(struct run_queue *rq)
{
    if (rq->lab6_run_pool != NULL)
    {
        struct proc_struct *next = CFS_HEAP_TO_PROC(rq->lab6_run_pool);
        if (next->lab6_stride > cfs_min_vruntime)
        {
            cfs_min_vruntime = next->lab6_stride;
        }
    }
}

static void
cfs_init(struct run_queue *rq)
{
    list_init(&(rq->run_list));
    rq->proc_num = 0;
    rq->max_time_slice = CFS_TIME_SLICE;
    rq->lab6_run_pool = NULL;
    cfs_min_vruntime = 0;
}

static void
cfs_enqueue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(proc != NULL);
    assert(proc->rq == NULL);

    if (proc->lab6_priority == 0)
    {
        proc->lab6_priority = 1;
    }
    /*
     * Only a task that has never run starts at min_vruntime.  Re-clamping an
     * existing task here would erase the virtual-time debt/credit that makes
     * weighted fair sharing work.
     */
    if (proc->lab6_stride == 0)
    {
        proc->lab6_stride = cfs_min_vruntime;
    }
    if (proc->time_slice <= 0 || proc->time_slice > rq->max_time_slice)
    {
        proc->time_slice = rq->max_time_slice;
    }

    rq->lab6_run_pool = skew_heap_insert(rq->lab6_run_pool,
                                         &(proc->lab6_run_pool),
                                         cfs_compare);
    proc->rq = rq;
    rq->proc_num++;
    cfs_update_min_vruntime(rq);
}

static void
cfs_dequeue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(proc != NULL);
    assert(proc->rq == rq);
    assert(rq->lab6_run_pool != NULL);
    assert(rq->proc_num > 0);

    rq->lab6_run_pool = skew_heap_remove(rq->lab6_run_pool,
                                         &(proc->lab6_run_pool),
                                         cfs_compare);
    skew_heap_init(&(proc->lab6_run_pool));
    proc->rq = NULL;
    rq->proc_num--;
    cfs_update_min_vruntime(rq);
}

static struct proc_struct *
cfs_pick_next(struct run_queue *rq)
{
    if (rq->lab6_run_pool == NULL)
    {
        return NULL;
    }
    return CFS_HEAP_TO_PROC(rq->lab6_run_pool);
}

static void
cfs_proc_tick(struct run_queue *rq, struct proc_struct *proc)
{
    (void)rq;
    assert(proc != NULL);

    uint32_t delta = CFS_VRUNTIME_SCALE / cfs_weight(proc);
    if (delta == 0)
    {
        delta = 1;
    }
    proc->lab6_stride += delta;

    if (proc->time_slice > 0)
    {
        proc->time_slice--;
    }
    if (proc->time_slice == 0)
    {
        proc->need_resched = 1;
    }
}

//lab6 Challenge 2 2411834
struct sched_class cfs_sched_class = {
    .name = "CFS_scheduler",
    .init = cfs_init,
    .enqueue = cfs_enqueue,
    .dequeue = cfs_dequeue,
    .pick_next = cfs_pick_next,
    .proc_tick = cfs_proc_tick,
};
