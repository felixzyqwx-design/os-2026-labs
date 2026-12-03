#include <default_pmm.h>
#include <syscall.h>

static struct mm_struct *test_mm(void)
{
    struct mm_struct *mm = mm_create();
    assert(mm != NULL && setup_pgdir(mm) == 0);
    mm_count_inc(mm);
    return mm;
}

static void check_failed_clone(struct mm_struct *parent, uintptr_t writable,
                               struct Page *original)
{
    struct mm_struct *child = test_mm();
    struct Page *pool = alloc_pages(2);
    assert(pool != NULL);
    bool intr_flag;
    local_intr_save(intr_flag);
    free_area_t saved = free_area;
    list_init(&free_area.free_list);
    free_area.nr_free = 0;
    free_pages(pool, 2);
    assert(dup_mmap(child, parent) == -E_NO_MEM);
    pte_t *pte;
    assert(get_page(parent->pgdir, writable, &pte) == original);
    assert((*pte & PTE_W) && !(*pte & PTE_COW));
    assert(get_page(child->pgdir, writable, NULL) == original && page_ref(original) == 2);
    mm_count_dec(child);
    exit_mmap(child);
    assert(page_ref(original) == 1 && nr_free_pages() == 2 && alloc_pages(2) == pool);
    free_area = saved;
    local_intr_restore(intr_flag);
    free_pages(pool, 2);
    put_pgdir(child);
    mm_destroy(child);
    cprintf("cow partial clone rolled back without changing the parent.\n");
}

static void check_cow_pages(void)
{
    size_t initial_pages = nr_free_pages();
    size_t initial_heap = kallocated();
    struct mm_struct *parent = test_mm();
    struct mm_struct *child = test_mm();
    uintptr_t writable = 0x00800000, readonly = 0x40800000;
    assert(mm_map(parent, writable, PGSIZE, VM_READ | VM_WRITE, NULL) == 0);
    assert(mm_map(parent, readonly, PGSIZE, VM_READ, NULL) == 0);
    struct Page *old = pgdir_alloc_page(parent->pgdir, writable, PTE_U | PTE_R | PTE_W);
    struct Page *fixed = pgdir_alloc_page(parent->pgdir, readonly, PTE_U | PTE_R);
    assert(old != NULL && fixed != NULL);
    *(int *)page2kva(old) = 19;
    *(int *)page2kva(fixed) = 41;

    check_failed_clone(parent, writable, old);
    assert(dup_mmap(child, parent) == 0);
    pte_t *child_pte, *parent_pte;
    assert(get_page(parent->pgdir, writable, &parent_pte) == old);
    assert(get_page(child->pgdir, writable, &child_pte) == old);
    assert(page_ref(old) == 2);
    assert((*parent_pte & (PTE_COW | PTE_W)) == PTE_COW);
    assert((*child_pte & (PTE_COW | PTE_W)) == PTE_COW);
    assert(get_page(child->pgdir, readonly, NULL) == fixed && page_ref(fixed) == 2);
    cprintf("cow pages shared and write-protected.\n");

    int data = 28;
    struct vma_struct *child_vma = find_vma(child, writable);
    assert(child_vma != NULL && (child_vma->vm_flags & VM_WRITE));
    uint32_t saved_flags = child_vma->vm_flags;
    pte_t parent_entry = *parent_pte, child_entry = *child_pte;
    size_t free_before = nr_free_pages();

    /* Revoke permission in this test address space while retaining its COW tag. */
    child_vma->vm_flags &= ~VM_WRITE;
    assert(cow_resolve(child, writable) == -E_FAULT);
    assert(!copy_to_user(child, (void *)writable, &data, sizeof(data)));
    assert(*parent_pte == parent_entry && *child_pte == child_entry);
    assert(page_ref(old) == 2 && *(int *)page2kva(old) == 19);
    assert(nr_free_pages() == free_before);
    child_vma->vm_flags = saved_flags;
    cprintf("cow revoked write permission preserved the shared mapping.\n");

    bool intr_flag;
    local_intr_save(intr_flag);
    free_area_t saved = free_area;
    list_init(&free_area.free_list);
    free_area.nr_free = 0;
    bool wrote = copy_to_user(child, (void *)writable, &data, sizeof(data));
    free_area = saved;
    local_intr_restore(intr_flag);
    assert(!wrote && page_ref(old) == 2 && *(int *)page2kva(old) == 19);
    assert(get_page(child->pgdir, writable, NULL) == old);
    assert(!(*child_pte & PTE_W) && !(*parent_pte & PTE_W));
    cprintf("cow exhausted allocation preserved mappings and contents.\n");

    assert(!copy_to_user(child, (void *)readonly, &data, sizeof(data)));
    assert(*(int *)page2kva(fixed) == 41);
    assert(copy_to_user(child, (void *)writable, &data, sizeof(data)));
    struct Page *private = get_page(child->pgdir, writable, NULL);
    assert(private != NULL && private != old && page_ref(private) == 1);
    assert(*(int *)page2kva(private) == 28 && *(int *)page2kva(old) == 19);
    assert(page_ref(old) == 1 && (*child_pte & PTE_W) && !(*parent_pte & PTE_W));
    size_t before = nr_free_pages();
    assert(copy_to_user(parent, (void *)writable, &data, sizeof(data)));
    assert(*parent_pte & PTE_W);
    assert(get_page(parent->pgdir, writable, NULL) == old && nr_free_pages() == before);
    cprintf("cow split, kernel writeback, read-only protection and sole-owner promotion pass.\n");

    release_mm(child);
    release_mm(parent);
    assert(initial_pages == nr_free_pages() && initial_heap == kallocated());
    cprintf("cow sparse page table reclamation pass.\n");
}

static void check_supervisor_traps(void)
{
    asm volatile(".2byte 0x9002\n.4byte 0x00100073\n.2byte 0x0000\n.4byte 0xffffffff" ::: "memory");
    assert(read_csr(sscratch) == 0);
    cprintf("supervisor 16/32-bit trap returns pass.\n");

    int quotient, numerator = 1, denominator = 0;
    asm volatile("divw %0,%1,%2" : "=r"(quotient) : "r"(numerator), "r"(denominator));
    assert(quotient == -1);
    cprintf("RV64 DIVW division-by-zero result: %d.\n", quotient);

    size_t pages = nr_free_pages(), bytes = kallocated();
    volatile unsigned char *block = kmalloc(8193);
    assert(block != NULL && nr_free_pages() <= pages - 4 && kallocated() >= bytes + 16384);
    block[8192] = 0xa5;
    assert(block[8192] == 0xa5);
    kfree((void *)block);
    assert(nr_free_pages() == pages && kallocated() == bytes);
    cprintf("8193-byte heap allocation and reclamation pass.\n");
}

static int abi_child(void *arg)
{
    return 0;
}

static void check_abi_and_shared_mm(void)
{
    struct trapframe frame = {0};
    struct trapframe *saved = current->tf;
    current->tf = &frame;
    uintptr_t numbers[] = {SYS_clone, SYS_pgdir + 1, (1UL << 32) | SYS_getpid, (uintptr_t)-1};
    for (size_t i = 0; i < sizeof(numbers) / sizeof(numbers[0]); i++)
    {
        frame.gpr.a0 = numbers[i];
        syscall();
        assert((int)frame.gpr.a0 == -E_INVAL);
    }
    frame.gpr.a0 = SYS_getpid;
    syscall();
    assert(frame.gpr.a0 == (uintptr_t)current->pid);
    int pid = kernel_thread(abi_child, NULL, 0);
    assert(pid > 0);
    frame.gpr.a0 = SYS_kill;
    frame.gpr.a1 = (1UL << 32) | pid;
    syscall();
    assert((int)frame.gpr.a0 == -E_INVAL);
    frame.gpr.a0 = SYS_wait;
    frame.gpr.a1 = 1UL << 32;
    syscall();
    assert((int)frame.gpr.a0 == -E_BAD_PROC);
    current->tf = saved;
    assert(do_wait(pid, NULL) == 0);
    cprintf("syscall sparse, wide and out-of-range numbers pass.\n");

    size_t pages = nr_free_pages(), bytes = kallocated();
    struct mm_struct *shared = test_mm();
    struct proc_struct *peer = alloc_proc();
    assert(peer != NULL && current->mm == NULL);
    current->mm = shared;
    current->pgdir = PADDR(shared->pgdir);
    lsatp(current->pgdir);
    flush_tlb();
    assert(copy_mm(CLONE_VM, peer) == 0);
    assert(peer->mm == shared && peer->pgdir == current->pgdir && mm_count(shared) == 2);
    drop_current_mm();
    assert(mm_count(peer->mm) == 1);
    release_mm(peer->mm);
    kfree(peer);
    assert(nr_free_pages() == pages && kallocated() == bytes);
    cprintf("CLONE_VM retains and releases the shared mm by reference.\n");
}
