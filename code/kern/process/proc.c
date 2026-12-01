#include <proc.h>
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
#include <console.h>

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
static int user_program(void *arg);
static int copy_mm(uint32_t clone_flags, struct proc_struct *proc);
static struct proc_struct *alloc_proc(void);
static void forkret(void);
static int setup_kstack(struct proc_struct *proc);
static void put_kstack(struct proc_struct *proc);
static void hash_proc(struct proc_struct *proc);
static int get_pid(void);
static void set_links(struct proc_struct *proc);
//LAB4 alloc_proc 2411834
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
    return proc;
}
//LAB4 copy_mm 2411834
static int
copy_mm(uint32_t clone_flags, struct proc_struct *proc);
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

//lab5 function2 YOUR CODE update alloc_proc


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

//lab5 function2 YOUR CODE update kernel_thread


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

    set_page_ref(page, 1);
    mm->pgdir = pgdir;
    return 0;
}

// put_pgdir - free the memory space of PDT
static void
put_pgdir(struct mm_struct *mm)
{
    free_page(kva2page(mm->pgdir));
}

//lab5 function3 2413404
static int
copy_mm(uint32_t clone_flags, struct proc_struct *proc)
{
    if (current->mm == NULL)
    {
        proc->mm = NULL;
        proc->pgdir = boot_pgdir_pa;
        return 0;
    }

    if (clone_flags & CLONE_VM)
    {
        proc->mm = current->mm;
        proc->pgdir = current->pgdir;
        mm_count_inc(proc->mm);
        return 0;
    }

    struct mm_struct *mm = mm_create();
    if (mm == NULL)
    {
        return -E_NO_MEM;
    }
    int ret = setup_pgdir(mm);
    if (ret != 0)
    {
        mm_destroy(mm);
        return ret;
    }

    proc->mm = mm;
    proc->pgdir = PADDR(mm->pgdir);
    if ((ret = dup_mmap(mm, current->mm)) != 0)
    {
        exit_mmap(mm);
        put_pgdir(mm);
        mm_destroy(mm);
        proc->mm = NULL;
        proc->pgdir = boot_pgdir_pa;
        return ret;
    }
    set_mm_count(mm, 1);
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

//lab5 function2 do_wait 2413603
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

int do_yield(void)
{
    current->need_resched = 1;
    return 0;
}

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


// Load an ELF image into a new address space without modifying the caller.
static int
load_icode(const char *name, const unsigned char *binary, size_t size,
           struct mm_struct **mm_store, uintptr_t *entry_store)
{
    if (size < sizeof(struct elfhdr))
    {
        return -E_INVAL_ELF;
    }
    const struct elfhdr *elf = (const struct elfhdr *)binary;
    if (elf->e_magic != ELF_MAGIC || elf->e_phentsize < sizeof(struct proghdr) ||
        elf->e_phoff > size ||
        (size_t)elf->e_phnum > (size - elf->e_phoff) / elf->e_phentsize)
    {
        return -E_INVAL_ELF;
    }

    struct mm_struct *mm = mm_create();
    if (mm == NULL)
    {
        return -E_NO_MEM;
    }
    int ret = setup_pgdir(mm);
    if (ret != 0)
    {
        mm_destroy(mm);
        return ret;
    }

    const unsigned char *phbase = binary + elf->e_phoff;
    for (uint16_t i = 0; i < elf->e_phnum; i++)
    {
        const struct proghdr *ph =
            (const struct proghdr *)(phbase + (size_t)i * elf->e_phentsize);
        if (ph->p_type != ELF_PT_LOAD || ph->p_memsz == 0)
        {
            continue;
        }
        if (ph->p_memsz < ph->p_filesz || ph->p_offset > size ||
            ph->p_filesz > size - ph->p_offset || ph->p_va >= USERTOP ||
            ph->p_memsz > USERTOP - ph->p_va)
        {
            ret = -E_INVAL_ELF;
            goto bad_mm;
        }

        uintptr_t seg_start = ROUNDDOWN(ph->p_va, PGSIZE);
        uintptr_t seg_end = ROUNDUP(ph->p_va + ph->p_memsz, PGSIZE);
        if (!USER_ACCESS(seg_start, seg_end) || seg_end > USTACKTOP - USTACKSIZE)
        {
            ret = -E_INVAL_ELF;
            goto bad_mm;
        }
        list_entry_t *head = &mm->mmap_list;
        for (list_entry_t *le = list_next(head); le != head; le = list_next(le))
        {
            struct vma_struct *vma = le2vma(le, list_link);
            if (seg_start < vma->vm_end && vma->vm_start < seg_end)
            {
                ret = -E_INVAL_ELF;
                goto bad_mm;
            }
        }

        uint32_t vm_flags = 0;
        uint32_t perm = PTE_U | PTE_R;
        if (ph->p_flags & ELF_PF_W)
        {
            vm_flags |= VM_WRITE;
            perm |= PTE_W;
        }
        if (ph->p_flags & ELF_PF_X)
        {
            vm_flags |= VM_EXEC;
            perm |= PTE_X;
        }
        vm_flags |= VM_READ;
        if ((ret = mm_map(mm, seg_start, seg_end - seg_start,
                          vm_flags, NULL)) != 0)
        {
            goto bad_mm;
        }

        for (uintptr_t la = seg_start; la < seg_end; la += PGSIZE)
        {
            pte_t *ptep = get_pte(mm->pgdir, la, 0);
            if (ptep == NULL || !(*ptep & PTE_V))
            {
                struct Page *page = pgdir_alloc_page(mm->pgdir, la, perm);
                if (page == NULL)
                {
                    ret = -E_NO_MEM;
                    goto bad_mm;
                }
                memset(page2kva(page), 0, PGSIZE);
            }
        }

        uintptr_t file_addr = ph->p_va;
        size_t file_left = ph->p_filesz;
        size_t file_offset = ph->p_offset;
        while (file_left != 0)
        {
            struct Page *page = get_page(mm->pgdir, file_addr, NULL);
            assert(page != NULL);
            size_t chunk = PGSIZE - PGOFF(file_addr);
            if (chunk > file_left)
            {
                chunk = file_left;
            }
            memcpy((char *)page2kva(page) + PGOFF(file_addr),
                   binary + file_offset, chunk);
            file_addr += chunk;
            file_offset += chunk;
            file_left -= chunk;
        }

        uintptr_t bss_addr = ph->p_va + ph->p_filesz;
        uintptr_t bss_end = ph->p_va + ph->p_memsz;
        while (bss_addr < bss_end)
        {
            struct Page *page = get_page(mm->pgdir, bss_addr, NULL);
            assert(page != NULL);
            size_t chunk = PGSIZE - PGOFF(bss_addr);
            if (chunk > bss_end - bss_addr)
            {
                chunk = bss_end - bss_addr;
            }
            memset((char *)page2kva(page) + PGOFF(bss_addr), 0, chunk);
            bss_addr += chunk;
        }
    }

    struct vma_struct *entry_vma = find_vma(mm, elf->e_entry);
    if (entry_vma == NULL || !(entry_vma->vm_flags & VM_EXEC))
    {
        ret = -E_INVAL_ELF;
        goto bad_mm;
    }

    uintptr_t stack_start = USTACKTOP - USTACKSIZE;
    if ((ret = mm_map(mm, stack_start, USTACKSIZE,
                      VM_READ | VM_WRITE | VM_STACK, NULL)) != 0)
    {
        goto bad_mm;
    }
    // Leave the first stack page unmapped as the stack-growth guard page.
    for (uintptr_t la = stack_start + PGSIZE; la < USTACKTOP; la += PGSIZE)
    {
        struct Page *page = pgdir_alloc_page(mm->pgdir, la,
                                             PTE_U | PTE_R | PTE_W);
        if (page == NULL)
        {
            ret = -E_NO_MEM;
            goto bad_mm;
        }
        memset(page2kva(page), 0, PGSIZE);
    }

    set_mm_count(mm, 1);
    *mm_store = mm;
    *entry_store = elf->e_entry;
    cprintf("loaded user ELF %s at 0x%08lx\n", name, elf->e_entry);
    return 0;

bad_mm:
    exit_mmap(mm);
    put_pgdir(mm);
    mm_destroy(mm);
    return ret;
}

int
do_execve(const char *name, size_t len, unsigned char *binary, size_t size)
{
    if (current == NULL || name == NULL || len == 0 ||
        len > PROC_NAME_LEN || binary == NULL)
    {
        return -E_INVAL;
    }

    struct mm_struct *new_mm = NULL;
    uintptr_t entry;
    int ret = load_icode(name, binary, size, &new_mm, &entry);
    if (ret != 0)
    {
        return ret;
    }

    struct mm_struct *old_mm = current->mm;
    current->mm = new_mm;
    current->pgdir = PADDR(new_mm->pgdir);
    write_csr(satp, ((uintptr_t)SATP_MODE_SV39 << 60) |
                   (current->pgdir >> RISCV_PGSHIFT));
    flush_tlb();

    if (old_mm != NULL && mm_count_dec(old_mm) == 0)
    {
        exit_mmap(old_mm);
        put_pgdir(old_mm);
        mm_destroy(old_mm);
    }

    bool return_via_trap = current->tf != NULL && !trap_in_kernel(current->tf);
    struct trapframe *tf = return_via_trap ? current->tf :
        (struct trapframe *)(current->kstack + KSTACKSIZE) - 1;
    memset(tf, 0, sizeof(*tf));
    tf->epc = entry;
    tf->gpr.sp = USTACKTOP;
    tf->status = (read_csr(sstatus) | SSTATUS_SPIE) &
                 ~(SSTATUS_SPP | SSTATUS_SIE);
    current->tf = tf;
    set_proc_name(current, name);
    if (return_via_trap)
    {
        return 0;
    }
    forkrets(tf);
    panic("execve returned to kernel");
}

static int
kernel_execve(const char *name, const unsigned char *binary, size_t size)
{
    return do_execve(name, strlen(name), (unsigned char *)binary, size);
}

static int
user_program(void *arg)
{
    const char *name = arg;
#define EXEC_USER(name_) if (strcmp(name, #name_) == 0) KERNEL_EXECVE(name_)
    EXEC_USER(hello);
    EXEC_USER(cowtest);
    EXEC_USER(forktest);
    EXEC_USER(forktree);
    EXEC_USER(yield);
    EXEC_USER(waitkill);
    EXEC_USER(badarg);
    EXEC_USER(exit);
    EXEC_USER(pgdir);
    EXEC_USER(testbss);
    EXEC_USER(faultread);
    EXEC_USER(faultreadkernel);
    EXEC_USER(divzero);
    EXEC_USER(softint);
#undef EXEC_USER
    cprintf("unknown user test: %s\n", name);
    return -E_INVAL;
}

static int
init_main(void *arg)
{
    (void)arg;
    static const char *const programs[] = {
        "hello", "cowtest", "forktest", "forktree", "yield",
        "waitkill", "badarg", "exit", "pgdir", "testbss",
        "faultread", "faultreadkernel", "divzero", "softint",
    };

    cprintf("this initproc, pid = %d, name = \"%s\"\n",
            current->pid, get_proc_name(current));
    for (size_t i = 0; i < sizeof(programs) / sizeof(programs[0]); i++)
    {
        int pid = kernel_thread(user_program, (void *)programs[i], 0);
        if (pid <= 0 || do_wait(pid, NULL) != 0)
        {
            panic("user program %s failed\n", programs[i]);
        }
    }
    // Reap grandchildren reparented to init by completed test processes.
    while (do_wait(0, NULL) == 0)
    {
    }
    cprintf("Lab5 user and COW tests completed.\n");
    for (;;)
    {
        current->need_resched = 1;
        schedule();
    }
}



