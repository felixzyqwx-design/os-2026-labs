#include <default_pmm.h>

int lab5_probe_switch(void);

static int edge_child(void *flag)
{
    *(volatile int *)flag = 1;
    return 23;
}

static void check_fork_failures(void)
{
    assert(current->mm == NULL && current->cptr == NULL);
    size_t pages = nr_free_pages(), bytes = kallocated();
    int count = nr_process;
    struct trapframe frame = {0};
    bool intr_flag;
    local_intr_save(intr_flag);
    free_area_t saved = free_area;
    list_init(&free_area.free_list);
    free_area.nr_free = 0;

    /* Exhaust existing small-block capacity without hiding any live objects. */
    void **held = NULL;
    void **block;
    while ((block = kmalloc(sizeof(struct proc_struct))) != NULL)
    {
        *block = held;
        held = block;
    }
    assert(held != NULL && alloc_proc() == NULL);
    assert(do_fork(0, 0, &frame) == -E_NO_MEM);
    assert(nr_process == count && current->cptr == NULL);
    while (held != NULL)
    {
        void **next = *held;
        kfree(held);
        held = next;
    }

    struct proc_struct *probe = alloc_proc();
    assert(probe != NULL && probe->pid == -1 && probe->state == PROC_UNINIT);
    assert(probe->mm == NULL && probe->pgdir == boot_pgdir_pa && probe->tf == NULL);
    assert(probe->cptr == NULL && probe->yptr == NULL && probe->optr == NULL);
    assert(probe->wait_state == 0 && probe->exit_code == 0 && probe->flags == 0);
    kfree(probe);
    assert(nr_free_pages() == 0 && do_fork(0, 0, &frame) == -E_NO_MEM);
    assert(nr_process == count && current->cptr == NULL && kallocated() == bytes);
    free_area = saved;
    local_intr_restore(intr_flag);
    assert(nr_free_pages() == pages);
    cprintf("edge PCB initialization, exhausted PCB/stack allocation and fork rollback pass.\n");
}

static void check_switch_and_kill(void)
{
    volatile int ran = 0;
    int pid = kernel_thread(edge_child, (void *)&ran, 0);
    assert(pid > 0 && ran == 0);
    assert(do_kill(pid) == 0 && do_kill(pid) == -E_KILLED);
    assert(find_proc(pid)->flags & PF_EXITING);
    assert(lab5_probe_switch() == 0 && ran == 1);
    assert(find_proc(pid)->state == PROC_ZOMBIE);
    assert(do_wait(pid, NULL) == 0 && find_proc(pid) == NULL);
    cprintf("edge duplicate kill, scheduler stack and s0-s11 preservation pass.\n");
}

struct edge_elf {
    struct elfhdr header;
    struct proghdr segment;
    uint32_t instruction;
};

static void check_elf_failures(void)
{
    struct edge_elf image = {
        .header = {
            .e_magic = ELF_MAGIC, .e_elf = {2, 1, 1}, .e_type = 2, .e_machine = 243,
            .e_version = 1, .e_entry = 0x00800000, .e_phoff = sizeof(struct elfhdr),
            .e_ehsize = sizeof(struct elfhdr), .e_phentsize = sizeof(struct proghdr), .e_phnum = 1,
        },
        .segment = {
            .p_type = ELF_PT_LOAD, .p_flags = ELF_PF_R | ELF_PF_X,
            .p_offset = sizeof(struct elfhdr) + sizeof(struct proghdr), .p_va = 0x00800000,
            .p_filesz = sizeof(uint32_t), .p_memsz = PGSIZE,
        },
        .instruction = 0x00000013,
    };
    size_t pages = nr_free_pages(), bytes = kallocated();
    uint64_t satp = read_csr(satp);
    struct trapframe *tf = current->tf;
    struct edge_elf malformed = image;
    malformed.header.e_phoff = (uint64_t)-1;
    assert(load_icode((unsigned char *)&malformed, sizeof(malformed)) == -E_INVAL_ELF);
    malformed = image;
    malformed.segment.p_filesz = PGSIZE + 1;
    assert(load_icode((unsigned char *)&malformed, sizeof(malformed)) == -E_INVAL_ELF);
    malformed = image;
    malformed.segment.p_va = USTACKTOP - USTACKSIZE - 1;
    assert(load_icode((unsigned char *)&malformed, sizeof(malformed)) == -E_INVAL_ELF);
    malformed = image;
    malformed.header.e_entry += sizeof(image.instruction);
    assert(load_icode((unsigned char *)&malformed, sizeof(malformed)) == -E_INVAL_ELF);
    assert(nr_free_pages() == pages && kallocated() == bytes);

    /* Root + one mapped code page and its two tables fit. Stack setup then fails. */
    struct Page *pool = alloc_pages(5);
    assert(pool != NULL);
    bool intr_flag;
    local_intr_save(intr_flag);
    free_area_t saved = free_area;
    list_init(&free_area.free_list);
    free_area.nr_free = 0;
    free_pages(pool, 5);
    assert(load_icode((unsigned char *)&image, sizeof(image)) == -E_NO_MEM);
    assert(nr_free_pages() == 5 && alloc_pages(5) == pool);
    free_area = saved;
    local_intr_restore(intr_flag);
    free_pages(pool, 5);
    assert(nr_free_pages() == pages && kallocated() == bytes);
    assert(current->tf == tf && read_csr(satp) == satp && current->mm == NULL);
    cprintf("edge malformed ELF and mid-load allocation rollback pass.\n");
}
