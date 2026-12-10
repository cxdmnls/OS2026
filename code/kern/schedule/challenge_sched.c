#include <assert.h>
#include <default_sched.h>
#include <proc.h>

// lab6 challenge1 2413603
static void
queue_init(struct run_queue *rq)
{
    list_init(&rq->run_list);
    rq->proc_num = 0;
}

static void
enqueue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(proc->rq == NULL && list_empty(&proc->run_link));
    list_add_before(&rq->run_list, &proc->run_link);
    proc->rq = rq;
    rq->proc_num++;
}

static void
dequeue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(proc->rq == rq && !list_empty(&proc->run_link));
    list_del_init(&proc->run_link);
    proc->rq = NULL;
    rq->proc_num--;
}

static struct proc_struct *
fifo_pick_next(struct run_queue *rq)
{
    return list_empty(&rq->run_list) ? NULL :
           le2proc(list_next(&rq->run_list), run_link);
}

static struct proc_struct *
sjf_pick_next(struct run_queue *rq)
{
    struct proc_struct *shortest = NULL;
    for (list_entry_t *link = list_next(&rq->run_list);
         link != &rq->run_list; link = list_next(link)) {
        struct proc_struct *proc = le2proc(link, run_link);
        // In SJF mode the existing priority setter supplies the burst estimate.
        if (shortest == NULL || proc->lab6_priority < shortest->lab6_priority) {
            shortest = proc;
        }
    }
    return shortest;
}

static void
nonpreemptive_tick(struct run_queue *rq, struct proc_struct *proc)
{
    // Dispatch occurs when the running process yields, blocks, or exits.
}

struct sched_class fifo_sched_class = {
    .name = "FIFO_scheduler",
    .init = queue_init,
    .enqueue = enqueue,
    .dequeue = dequeue,
    .pick_next = fifo_pick_next,
    .proc_tick = nonpreemptive_tick,
};

struct sched_class sjf_sched_class = {
    .name = "SJF_scheduler",
    .init = queue_init,
    .enqueue = enqueue,
    .dequeue = dequeue,
    .pick_next = sjf_pick_next,
    .proc_tick = nonpreemptive_tick,
};
