#include <proc.h>
#include <kmonitor.h>
#include <kmalloc.h>
#include <string.h>
#include <sync.h>
#include <pmm.h>
#include <error.h>
#include <sched.h>
#include <elf.h>
#include <vmm.h>
#include <trap.h>
#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include <unistd.h>
#include <riscv.h>

/* ------------- process/thread mechanism design&implementation -------------
(an simplified Linux process/thread mechanism )
introduction:
  ucore implements a simple process/thread mechanism. process contains the independent memory sapce, at least one threads
for execution, the kernel data(for management), processor state (for context switch), files(in lab6), etc. ucore needs to
manage all these details efficiently. In ucore, a thread is just a special kind of process(share process's memory).
------------------------------
process state       :     meaning               -- reason
    PROC_UNINIT     :   uninitialized           -- alloc_proc
    PROC_SLEEPING   :   sleeping                -- try_free_pages, do_wait, do_sleep
    PROC_RUNNABLE   :   runnable(maybe running) -- proc_init, wakeup_proc,
    PROC_ZOMBIE     :   almost dead             -- do_exit

-----------------------------
process state changing:

  alloc_proc                                 RUNNING
      +                                   +--<----<--+
      +                                   + proc_run +
      V                                   +-->---->--+
PROC_UNINIT -- proc_init/wakeup_proc --> PROC_RUNNABLE -- try_free_pages/do_wait/do_sleep --> PROC_SLEEPING --
                                           A      +                                                           +
                                           |      +--- do_exit --> PROC_ZOMBIE                                +
                                           +                                                                  +
                                           -----------------------wakeup_proc----------------------------------
-----------------------------
process relations
parent:           proc->parent  (proc is children)
children:         proc->cptr    (proc is parent)
older sibling:    proc->optr    (proc is younger sibling)
younger sibling:  proc->yptr    (proc is older sibling)
-----------------------------
related syscall for process:
SYS_exit        : process exit,                           -->do_exit
SYS_fork        : create child process, dup mm            -->do_fork-->wakeup_proc
SYS_wait        : wait process                            -->do_wait
SYS_exec        : after fork, process execute a program   -->load a program and refresh the mm
SYS_clone       : create child thread                     -->do_fork-->wakeup_proc
SYS_yield       : process flag itself need resecheduling, -- proc->need_sched=1, then scheduler will rescheule this process
SYS_sleep       : process sleep                           -->do_sleep
SYS_kill        : kill process                            -->do_kill-->proc->flags |= PF_EXITING
                                                                 -->wakeup_proc-->do_wait-->do_exit
SYS_getpid      : get the process's pid

*/

// the process set's list
list_entry_t proc_list;

#define HASH_SHIFT 10
#define HASH_LIST_SIZE (1 << HASH_SHIFT)
#define pid_hashfn(x) (hash32(x, HASH_SHIFT))

// has list for process set based on pid
static list_entry_t hash_list[HASH_LIST_SIZE];

// idle proc
struct proc_struct *idleproc = NULL;
// init proc
struct proc_struct *initproc = NULL;
// current proc
struct proc_struct *current = NULL;

static int nr_process = 0;

void kernel_thread_entry(void);
void forkrets(struct trapframe *tf);
void switch_to(struct context *from, struct context *to);

// Lab4 prerequisites; Lab5 update markers below remain to be implemented.
static int init_main(void *arg);
static int copy_mm(uint32_t clone_flags, struct proc_struct *proc);
static struct proc_struct *alloc_proc(void);
static void forkret(void);
static int setup_kstack(struct proc_struct *proc);
static void put_kstack(struct proc_struct *proc);
static void hash_proc(struct proc_struct *proc);
static int get_pid(void);
static void set_links(struct proc_struct *proc);
static int setup_pgdir(struct mm_struct *mm);
static void put_pgdir(struct mm_struct *mm);
static void copy_thread(struct proc_struct *proc, uintptr_t esp,
                        struct trapframe *tf);
static int load_icode(unsigned char *binary, size_t size);
static int user_main(void *arg);
//LAB4 alloc_proc 2411834
//lab5 function2 2413603 update alloc_proc
//lab6 function1-1 2413603 update alloc_proc
static struct proc_struct *
alloc_proc(void)
{
    struct proc_struct *proc = kmalloc(sizeof(struct proc_struct));
    if (proc == NULL)
    {
        return NULL;
    }

    proc->state = PROC_UNINIT;
    proc->pid = -1;
    proc->runs = 0;
    proc->kstack = 0;
    proc->need_resched = 0;
    proc->parent = NULL;
    proc->mm = NULL;
    memset(&proc->context, 0, sizeof(proc->context));
    proc->tf = NULL;
    // satp contains a physical page number, not a kernel virtual pointer.
    proc->pgdir = boot_pgdir_pa;
    proc->flags = 0;
    memset(proc->name, 0, sizeof(proc->name));
    list_init(&proc->list_link);
    list_init(&proc->hash_link);
    proc->exit_code = 0;
    proc->wait_state = 0;
    proc->cptr = proc->yptr = proc->optr = NULL;
    proc->rq = NULL;
    list_init(&proc->run_link);
    proc->time_slice = 0;
    skew_heap_init(&proc->lab6_run_pool);
    proc->lab6_stride = 0;
    proc->lab6_priority = 1;
    return proc;
}
//LAB4 copy_mm 2411834
//lab5 function3 2411834 update copy_mm
static int
copy_mm(uint32_t clone_flags, struct proc_struct *proc)
{
    if (clone_flags & CLONE_VM)
    {
        proc->mm = current->mm;
        if (proc->mm != NULL)
        {
            mm_count_inc(proc->mm);
        }
        proc->pgdir = current->pgdir;
        return 0;
    }

    if (current->mm == NULL)
    {
        proc->mm = NULL;
        proc->pgdir = boot_pgdir_pa;
        return 0;
    }

    struct mm_struct *mm = mm_create();
    if (mm == NULL)
    {
        return -E_NO_MEM;
    }
    if (setup_pgdir(mm) != 0)
    {
        mm_destroy(mm);
        return -E_NO_MEM;
    }

    set_mm_count(mm, 1);
    int ret = dup_mmap(mm, current->mm);
    set_mm_count(mm, 0);
    if (ret != 0)
    {
        exit_mmap(mm);
        put_pgdir(mm);
        mm_destroy(mm);
        return ret;
    }

    set_mm_count(mm, 1);
    proc->mm = mm;
    proc->pgdir = PADDR(mm->pgdir);
    return 0;
}
//LAB4 copy_thread 2411834
static void
copy_thread(struct proc_struct *proc, uintptr_t esp, struct trapframe *tf)
{
    proc->tf = (struct trapframe *)(proc->kstack + KSTACKSIZE) - 1;
    *(proc->tf) = *tf;

    // A new thread receives 0 from fork; kernel threads use their kernel stack.
    proc->tf->gpr.a0 = 0;
    proc->tf->gpr.sp = (esp != 0) ? esp : (uintptr_t)proc->tf;

    // switch_to returns to forkret, which restores the prepared trapframe.
    proc->context.ra = (uintptr_t)forkret;
    proc->context.sp = (uintptr_t)proc->tf;
}
//LAB4 kernel_thread 2411834
//lab5 function2 2413603 update kernel_thread
int
kernel_thread(int (*fn)(void *), void *arg, uint32_t clone_flags)
{
    struct trapframe tf;

    memset(&tf, 0, sizeof(tf));
    tf.gpr.s0 = (uintptr_t)fn;
    tf.gpr.s1 = (uintptr_t)arg;
    tf.epc = (uintptr_t)kernel_thread_entry;

    // Return to supervisor mode with a clean interrupt-enable template.
    tf.status = read_csr(sstatus);
    tf.status |= SSTATUS_SPP;
    tf.status |= SSTATUS_SPIE;
    tf.status &= ~SSTATUS_SIE;

    return do_fork(CLONE_VM | clone_flags, 0, &tf);
}
//LAB4 do_fork 2411834
//lab5 function3 2411834 do_fork
int
do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf)
{
    int ret = -E_NO_MEM;
    struct proc_struct *proc;

    if (nr_process >= MAX_PROCESS)
    {
        return -E_NO_FREE_PROC;
    }
    if ((proc = alloc_proc()) == NULL)
    {
        goto fork_out;
    }

    proc->parent = current;
#ifdef LAB6_SCHED_SJF
    // A forked job inherits its parent's burst estimate before becoming runnable.
    proc->lab6_priority = current->lab6_priority;
#endif
    if ((ret = setup_kstack(proc)) != 0)
    {
        goto bad_fork_cleanup_proc;
    }
    if ((ret = copy_mm(clone_flags, proc)) != 0)
    {
        goto bad_fork_cleanup_kstack;
    }
    copy_thread(proc, stack, tf);

    bool intr_flag;
    local_intr_save(intr_flag);
    {
        proc->pid = get_pid();
        hash_proc(proc);
        set_links(proc);
    }
    local_intr_restore(intr_flag);

    wakeup_proc(proc);
    ret = proc->pid;
    goto fork_out;

bad_fork_cleanup_kstack:
    put_kstack(proc);
bad_fork_cleanup_proc:
    kfree(proc);
fork_out:
    return ret;
}
//LAB4 proc_init 2411834
void
proc_init(void)
{
    int i;

    list_init(&proc_list);
    for (i = 0; i < HASH_LIST_SIZE; i++)
    {
        list_init(hash_list + i);
    }

    if ((idleproc = alloc_proc()) == NULL)
    {
        panic("cannot alloc idleproc!\n");
    }

    // idleproc reuses the kernel's existing boot stack and execution context.
    idleproc->pid = 0;
    idleproc->state = PROC_RUNNABLE;
    idleproc->kstack = (uintptr_t)bootstack;
    idleproc->need_resched = 1;
    set_proc_name(idleproc, "idle");
    nr_process++;

    current = idleproc;
    list_add(&proc_list, &idleproc->list_link);

    int pid = kernel_thread(init_main, "Hello world!!", 0);
    if (pid <= 0)
    {
        panic("create init_main failed.\n");
    }

    initproc = find_proc(pid);
    set_proc_name(initproc, "init");
}
//LAB4 cpu_idle 2413404
void
cpu_idle(void) {
    for (;;) {
        if (current->need_resched) {
            schedule();
        }
    }
}
//LAB4 proc_run 2413404
void
proc_run(struct proc_struct *proc) {
    if (proc != current) {
        bool intr_flag;
        local_intr_save(intr_flag);
        struct proc_struct *prev = current;
        current = proc;
        /* pgdir is a physical address; Sv39 MODE occupies bits 63:60. */
        write_csr(satp, ((uintptr_t)SATP_MODE_SV39 << 60) |
                       (proc->pgdir >> RISCV_PGSHIFT));
        flush_tlb();
        switch_to(&prev->context, &proc->context);
        /* Resumes on this thread's own stack when it is scheduled again. */
        local_intr_restore(intr_flag);
    }
}

// set_proc_name - set the name of proc
char *
set_proc_name(struct proc_struct *proc, const char *name)
{
    memset(proc->name, 0, sizeof(proc->name));
    return memcpy(proc->name, name, PROC_NAME_LEN);
}

// get_proc_name - get the name of proc
char *
get_proc_name(struct proc_struct *proc)
{
    static char name[PROC_NAME_LEN + 1];
    memset(name, 0, sizeof(name));
    return memcpy(name, proc->name, PROC_NAME_LEN);
}

// set_links - set the relation links of process
static void
set_links(struct proc_struct *proc)
{
    list_add(&proc_list, &(proc->list_link));
    proc->yptr = NULL;
    if ((proc->optr = proc->parent->cptr) != NULL)
    {
        proc->optr->yptr = proc;
    }
    proc->parent->cptr = proc;
    nr_process++;
}

// remove_links - clean the relation links of process
static void
remove_links(struct proc_struct *proc)
{
    list_del(&(proc->list_link));
    if (proc->optr != NULL)
    {
        proc->optr->yptr = proc->yptr;
    }
    if (proc->yptr != NULL)
    {
        proc->yptr->optr = proc->optr;
    }
    else
    {
        proc->parent->cptr = proc->optr;
    }
    nr_process--;
}

// get_pid - alloc a unique pid for process
static int
get_pid(void)
{
    static_assert(MAX_PID > MAX_PROCESS);
    struct proc_struct *proc;
    list_entry_t *list = &proc_list, *le;
    static int next_safe = MAX_PID, last_pid = MAX_PID;
    if (++last_pid >= MAX_PID)
    {
        last_pid = 1;
        goto inside;
    }
    if (last_pid >= next_safe)
    {
    inside:
        next_safe = MAX_PID;
    repeat:
        le = list;
        while ((le = list_next(le)) != list)
        {
            proc = le2proc(le, list_link);
            if (proc->pid == last_pid)
            {
                if (++last_pid >= next_safe)
                {
                    if (last_pid >= MAX_PID)
                    {
                        last_pid = 1;
                    }
                    next_safe = MAX_PID;
                    goto repeat;
                }
            }
            else if (proc->pid > last_pid && next_safe > proc->pid)
            {
                next_safe = proc->pid;
            }
        }
    }
    return last_pid;
}






// forkret -- the first kernel entry point of a new thread/process
// NOTE: the addr of forkret is setted in copy_thread function
//       after switch_to, the current proc will execute here.
static void
forkret(void)
{
    forkrets(current->tf);
}

// hash_proc - add proc into proc hash_list
static void
hash_proc(struct proc_struct *proc)
{
    list_add(hash_list + pid_hashfn(proc->pid), &(proc->hash_link));
}

// unhash_proc - delete proc from proc hash_list
static void
unhash_proc(struct proc_struct *proc)
{
    list_del(&(proc->hash_link));
}

// find_proc - find proc frome proc hash_list according to pid
struct proc_struct *
find_proc(int pid)
{
    if (0 < pid && pid < MAX_PID)
    {
        list_entry_t *list = hash_list + pid_hashfn(pid), *le = list;
        while ((le = list_next(le)) != list)
        {
            struct proc_struct *proc = le2proc(le, hash_link);
            if (proc->pid == pid)
            {
                return proc;
            }
        }
    }
    return NULL;
}

// setup_kstack - alloc pages with size KSTACKPAGE as process kernel stack
static int
setup_kstack(struct proc_struct *proc)
{
    struct Page *page = alloc_pages(KSTACKPAGE);
    if (page != NULL)
    {
        proc->kstack = (uintptr_t)page2kva(page);
        return 0;
    }
    return -E_NO_MEM;
}

// put_kstack - free the memory space of process kernel stack
static void
put_kstack(struct proc_struct *proc)
{
    free_pages(kva2page((void *)(proc->kstack)), KSTACKPAGE);
}

// setup_pgdir - alloc one page as PDT
static int
setup_pgdir(struct mm_struct *mm)
{
    struct Page *page;
    if ((page = alloc_page()) == NULL)
    {
        return -E_NO_MEM;
    }
    pde_t *pgdir = page2kva(page);
    memcpy(pgdir, boot_pgdir_va, PGSIZE);

    mm->pgdir = pgdir;
    return 0;
}

// put_pgdir - free the memory space of PDT
static void
put_pgdir(struct mm_struct *mm)
{
    free_page(kva2page(mm->pgdir));
}

//lab5 function2 2413404 load_icode
static int
load_icode(unsigned char *binary, size_t size)
{
    if (binary == NULL || size < sizeof(struct elfhdr))
    {
        return -E_INVAL;
    }

    struct elfhdr *elf = (struct elfhdr *)binary;
    if (elf->e_magic != ELF_MAGIC || elf->e_machine != 243 ||
        elf->e_phentsize != sizeof(struct proghdr) ||
        elf->e_phoff > size ||
        elf->e_phnum > (size - elf->e_phoff) / sizeof(struct proghdr))
    {
        return -E_INVAL;
    }
    if (elf->e_entry < USERBASE || elf->e_entry >= USERTOP)
    {
        return -E_INVAL;
    }

    struct mm_struct *mm = mm_create();
    if (mm == NULL)
    {
        return -E_NO_MEM;
    }
    if (setup_pgdir(mm) != 0)
    {
        mm_destroy(mm);
        return -E_NO_MEM;
    }

    int ret = -E_INVAL;
    struct proghdr *ph = (struct proghdr *)(binary + elf->e_phoff);
    for (uint32_t i = 0; i < elf->e_phnum; i++, ph++)
    {
        if (ph->p_type != ELF_PT_LOAD || ph->p_memsz == 0)
        {
            continue;
        }
        if (ph->p_filesz > ph->p_memsz || ph->p_offset > size ||
            ph->p_filesz > size - ph->p_offset ||
            ph->p_va < USERBASE || ph->p_memsz > USERTOP - ph->p_va)
        {
            ret = -E_INVAL_ELF;
            goto failed;
        }

        uint32_t vm_flags = 0;
        uint32_t perm = PTE_U;
        if (ph->p_flags & ELF_PF_R)
        {
            vm_flags |= VM_READ;
            perm |= PTE_R;
        }
        if (ph->p_flags & ELF_PF_W)
        {
            vm_flags |= VM_WRITE;
            perm |= PTE_R | PTE_W;
        }
        if (ph->p_flags & ELF_PF_X)
        {
            vm_flags |= VM_EXEC;
            perm |= PTE_X;
        }
        if (vm_flags == 0)
        {
            vm_flags = VM_READ;
            perm |= PTE_R;
        }

        uintptr_t start = ROUNDDOWN(ph->p_va, PGSIZE);
        uintptr_t end = ROUNDUP(ph->p_va + ph->p_memsz, PGSIZE);
        if (end < ph->p_va || !USER_ACCESS(start, end) ||
            mm_map(mm, start, end - start, vm_flags, NULL) != 0)
        {
            ret = -E_INVAL_ELF;
            goto failed;
        }

        for (uintptr_t va = start; va < end; va += PGSIZE)
        {
            struct Page *page = pgdir_alloc_page(mm->pgdir, va, perm);
            if (page == NULL)
            {
                ret = -E_NO_MEM;
                goto failed;
            }
            memset(page2kva(page), 0, PGSIZE);

            uintptr_t segment_addr = ph->p_va;
            if (segment_addr < va)
            {
                segment_addr = va;
            }
            size_t segment_offset = segment_addr - ph->p_va;
            if (segment_offset < ph->p_filesz)
            {
                size_t page_offset = segment_addr - va;
                size_t copy_len = PGSIZE - page_offset;
                if (copy_len > ph->p_filesz - segment_offset)
                {
                    copy_len = ph->p_filesz - segment_offset;
                }
                memcpy((char *)page2kva(page) + page_offset,
                       binary + ph->p_offset + segment_offset, copy_len);
            }
        }
    }

    uintptr_t stack_start = USTACKTOP - USTACKSIZE;
    if (mm_map(mm, stack_start, USTACKSIZE,
               VM_READ | VM_WRITE | VM_STACK, NULL) != 0 ||
        pgdir_alloc_page(mm->pgdir, USTACKTOP - PGSIZE,
                         PTE_U | PTE_R | PTE_W) == NULL)
    {
        ret = -E_NO_MEM;
        goto failed;
    }

    current->mm = mm;
    current->pgdir = PADDR(mm->pgdir);
    set_mm_count(mm, 1);
    write_csr(satp, ((uintptr_t)SATP_MODE_SV39 << 60) |
                   (current->pgdir >> RISCV_PGSHIFT));
    flush_tlb();

    struct trapframe *tf = current->tf;
    memset(tf, 0, sizeof(struct trapframe));
    tf->epc = elf->e_entry;
    tf->status = read_csr(sstatus);
    tf->status &= ~(SSTATUS_SPP | SSTATUS_SIE);
    tf->status |= SSTATUS_SPIE;
    tf->gpr.sp = USTACKTOP;
    return 0;

failed:
    exit_mmap(mm);
    put_pgdir(mm);
    mm_destroy(mm);
    return ret;
}

//lab5 function2 2413404 do_execve
int
do_execve(const char *name, size_t len, unsigned char *binary, size_t size)
{
    if (name == NULL || binary == NULL || len == 0 ||
        len > PROC_NAME_LEN)
    {
        return -E_INVAL;
    }

    struct mm_struct *old_mm = current->mm;
    int ret = load_icode(binary, size);
    if (ret != 0)
    {
        return ret;
    }

    set_proc_name(current, name);
    if (old_mm != NULL && mm_count_dec(old_mm) == 0)
    {
        exit_mmap(old_mm);
        put_pgdir(old_mm);
        mm_destroy(old_mm);
    }
    return 0;
}


//lab5 function4 2413603
int do_exit(int error_code)
{
    if (current == idleproc || current == initproc) {
        panic("idle or init process cannot exit");
    }

    bool intr_flag;
    local_intr_save(intr_flag);
    struct mm_struct *mm = current->mm;
    // Never reclaim an address space while satp still points into it.
    write_csr(satp, ((uintptr_t)SATP_MODE_SV39 << 60) |
                   (boot_pgdir_pa >> RISCV_PGSHIFT));
    flush_tlb();
    current->pgdir = boot_pgdir_pa;
    current->mm = NULL;
    if (mm != NULL && mm_count_dec(mm) == 0) {
        exit_mmap(mm);
        put_pgdir(mm);
        mm_destroy(mm);
    }

    current->exit_code = error_code;
    current->state = PROC_ZOMBIE;
    current->wait_state = 0;
    struct proc_struct *parent = current->parent;
    if (parent != NULL && parent->state == PROC_SLEEPING &&
        parent->wait_state == WT_CHILD) {
        wakeup_proc(parent);
    }

    // Reparent children without removing them from the global process list.
    while (current->cptr != NULL) {
        struct proc_struct *child = current->cptr;
        current->cptr = child->optr;
        if (current->cptr != NULL) {
            current->cptr->yptr = NULL;
        }
        child->parent = initproc;
        child->yptr = NULL;
        child->optr = initproc->cptr;
        if (initproc->cptr != NULL) {
            initproc->cptr->yptr = child;
        }
        initproc->cptr = child;
        if (child->state == PROC_ZOMBIE && initproc->state == PROC_SLEEPING &&
            (initproc->wait_state & WT_CHILD)) {
            wakeup_proc(initproc);
        }
    }
    // The parent's do_wait reclaims our stack and PCB after switching away.
    schedule();
    local_intr_restore(intr_flag);
    panic("zombie process resumed");
}

//lab5 function2 2413603 do_wait
int do_wait(int pid, int *code_store)
{
    if (pid < 0) {
        return -E_BAD_PROC;
    }
    if (code_store != NULL &&
        !user_mem_check(current->mm, (uintptr_t)code_store, sizeof(int), 1)) {
        return -E_INVAL;
    }

    for (;;) {
        bool intr_flag;
        local_intr_save(intr_flag);
        if (current->flags & PF_EXITING) {
            local_intr_restore(intr_flag);
            return do_exit(-E_KILLED);
        }
        bool has_child = 0;
        struct proc_struct *child = current->cptr;
        for (; child != NULL; child = child->optr) {
            if (pid != 0 && child->pid != pid) {
                continue;
            }
            has_child = 1;
            if (child->state != PROC_ZOMBIE) {
                continue;
            }
            int code = child->exit_code;
            if (code_store != NULL &&
                !copy_to_user(current->mm, code_store, &code, sizeof(code))) {
                local_intr_restore(intr_flag);
                return -E_INVAL;
            }
            unhash_proc(child);
            remove_links(child);
            put_kstack(child);
            kfree(child);
            local_intr_restore(intr_flag);
            return 0;
        }
        if (!has_child) {
            local_intr_restore(intr_flag);
            return -E_BAD_PROC;
        }
        // Check and sleep under the same interrupt guard to avoid lost wakeups.
        current->state = PROC_SLEEPING;
        current->wait_state = WT_CHILD;
        schedule();
        local_intr_restore(intr_flag);
    }
}

//lab5 function4 2413603 do_yield
int do_yield(void)
{
    current->need_resched = 1;
    return 0;
}

//lab5 function4 2413603 do_kill
int do_kill(int pid)
{
    bool intr_flag;
    local_intr_save(intr_flag);
    struct proc_struct *proc = find_proc(pid);
    int ret = -E_INVAL;
    if (proc != NULL && proc != idleproc && proc != initproc &&
        proc->state != PROC_ZOMBIE && !(proc->flags & PF_EXITING)) {
        proc->flags |= PF_EXITING;
        if (proc->state == PROC_SLEEPING && (proc->wait_state & WT_INTERRUPTED)) {
            wakeup_proc(proc);
        }
        ret = 0;
    }
    local_intr_restore(intr_flag);
    return ret;
}


#define __KERNEL_EXECVE(name, binary, size) ({           \
    cprintf("kernel_execve: pid = %d, name = \"%s\".\n", \
            current->pid, name);                         \
    kernel_execve(name, binary, (size_t)(size));         \
})

#define KERNEL_EXECVE(x) ({                                    \
    extern unsigned char _binary_obj___user_##x##_out_start[], \
        _binary_obj___user_##x##_out_size[];                   \
    __KERNEL_EXECVE(#x, _binary_obj___user_##x##_out_start,    \
                    _binary_obj___user_##x##_out_size);        \
})

#define __KERNEL_EXECVE2(x, xstart, xsize) ({   \
    extern unsigned char xstart[], xsize[];     \
    __KERNEL_EXECVE(#x, xstart, (size_t)xsize); \
})

#define KERNEL_EXECVE2(x, xstart, xsize) __KERNEL_EXECVE2(x, xstart, xsize)


//lab5 function2 2413404 kernel_execve
int
kernel_execve(const char *name, unsigned char *binary, size_t size)
{
    if (name == NULL)
    {
        return -E_INVAL;
    }
    int ret = do_execve(name, strlen(name), binary, size);
    if (ret == 0)
    {
        // The trapframe now describes the user entry point. Leave the kernel
        // thread through the normal trap-restore path.
        forkrets(current->tf);
    }
    return ret;
}

//lab5 function2 2413404 user_main
static int
user_main(void *arg)
{
    int ret;
#ifdef TEST
    ret = KERNEL_EXECVE2(TEST, TESTSTART, TESTSIZE);
#else
    ret = KERNEL_EXECVE(hello);
#endif
    panic("user_main: execve failed %d\n", ret);
}

//lab5 function2 2413404 init_main
static int
init_main(void *arg)
{
    cprintf("this initproc, pid = %d, name = \"%s\"\n",
            current->pid, get_proc_name(current));
    cprintf("To U: \"%s\".\n", (const char *)arg);

    int pid = kernel_thread(user_main, arg, 0);
    if (pid <= 0)
    {
        panic("create user_main failed.\n");
    }

    for (;;)
    {
        int ret = do_wait(0, NULL);
        if (ret == -E_BAD_PROC)
        {
            break;
        }
        if (ret != 0)
        {
            panic("init wait failed: %d\n", ret);
        }
    }

    cprintf("all user-mode processes have quit.\n");
    assert(initproc->cptr == NULL);
    assert(initproc->yptr == NULL && initproc->optr == NULL);
    assert(nr_process == 2);
    assert(list_next(&proc_list) == &initproc->list_link);
    assert(list_prev(&proc_list) == &idleproc->list_link);
    cprintf("init check memory pass.\n");
#ifdef DEBUG_GRADE
    // Lab6 priority runs beyond 100 ticks. Stop only after init has reaped all children.
    cprintf("End of Test.\n");
    kmonitor(NULL);
#endif
    cprintf("To U: \"en.., Bye, Bye. :)\"\n");
    for (;;)
    {
        schedule();
    }
}

// For lab6, set the process's priority (bigger value will get more CPU time)
void lab6_set_priority(uint32_t priority)
{
    cprintf("set priority to %d\n", priority);
    if (priority == 0)
        current->lab6_priority = 1;
    else
        current->lab6_priority = priority;
}
