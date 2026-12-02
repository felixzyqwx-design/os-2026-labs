#include <default_pmm.h>
#include <defs.h>
#include <error.h>
#include <kmalloc.h>
#include <memlayout.h>
#include <mmu.h>
#include <pmm.h>
#include <sbi.h>
#include <dtb.h>
#include <stdio.h>
#include <string.h>
#include <sync.h>
#include <vmm.h>
#include <riscv.h>
#include <proc.h>

// virtual address of physical page array
struct Page *pages;
// amount of physical memory (in pages)
size_t npage = 0;
// The kernel image is mapped at VA=KERNBASE and PA=info.base
uint_t va_pa_offset;
// memory starts at 0x80000000 in RISC-V
const size_t nbase = DRAM_BASE / PGSIZE;

// virtual address of boot-time page directory
pde_t *boot_pgdir_va = NULL;
// physical address of boot-time page directory
uintptr_t boot_pgdir_pa;

// physical memory management
const struct pmm_manager *pmm_manager;

static void check_alloc_page(void);
static void check_pgdir(void);
static void check_boot_pgdir(void);

// init_pmm_manager - initialize a pmm_manager instance
static void init_pmm_manager(void)
{
    pmm_manager = &default_pmm_manager;
    cprintf("memory management: %s\n", pmm_manager->name);
    pmm_manager->init();
}

// init_memmap - call pmm->init_memmap to build Page struct for free memory
static void init_memmap(struct Page *base, size_t n)
{
    pmm_manager->init_memmap(base, n);
}

// alloc_pages - call pmm->alloc_pages to allocate a continuous n*PAGESIZE
// memory
struct Page *alloc_pages(size_t n)
{
    struct Page *page = NULL;
    bool intr_flag;
    local_intr_save(intr_flag);
    {
        page = pmm_manager->alloc_pages(n);
    }
    local_intr_restore(intr_flag);
    return page;
}

// free_pages - call pmm->free_pages to free a continuous n*PAGESIZE memory
void free_pages(struct Page *base, size_t n)
{
    bool intr_flag;
    local_intr_save(intr_flag);
    {
        pmm_manager->free_pages(base, n);
    }
    local_intr_restore(intr_flag);
}

// nr_free_pages - call pmm->nr_free_pages to get the size (nr*PAGESIZE)
// of current free memory
size_t nr_free_pages(void)
{
    size_t ret;
    bool intr_flag;
    local_intr_save(intr_flag);
    {
        ret = pmm_manager->nr_free_pages();
    }
    local_intr_restore(intr_flag);
    return ret;
}

//lab2 请补充你在lab2中的代码
// Only the DRAM after OpenSBI, the kernel, and the Page array may be freed.
static void page_init(void) {
    extern char end[];
    uint64_t mem_base = get_memory_base(), mem_size = get_memory_size();
    if (mem_base != DRAM_BASE || mem_size == 0 ||
        mem_size > (uint64_t)-1 - mem_base) {
        panic("invalid physical memory reported by DTB");
    }

    uint64_t mem_end = mem_base + mem_size;
    if (mem_end > (KERNTOP - PHYSICAL_MEMORY_OFFSET)) {
        mem_end = (KERNTOP - PHYSICAL_MEMORY_OFFSET);
    }
    if (mem_end <= (KERNBASE - PHYSICAL_MEMORY_OFFSET)) {
        panic("no usable kernel memory");
    }

    va_pa_offset = PHYSICAL_MEMORY_OFFSET;
    npage = PPN(mem_end);
    pages = (struct Page *)ROUNDUP((uintptr_t)end, PGSIZE);
    size_t page_count = npage - nbase;
    uintptr_t descriptor_end = PADDR(pages + page_count);
    if (descriptor_end > mem_end || PADDR(end) >= mem_end) {
        panic("kernel and Page descriptors exceed physical memory");
    }

    for (size_t i = 0; i < page_count; i ++) {
        pages[i].flags = 0;
        SetPageReserved(&pages[i]);
        pages[i].property = 0;
        set_page_ref(&pages[i], 0);
    }

    uintptr_t free_begin = ROUNDUP(descriptor_end, PGSIZE);
    uintptr_t free_end = ROUNDDOWN(mem_end, PGSIZE);
    cprintf("physical memory map: [0x%016lx, 0x%016lx), free: [0x%016lx, 0x%016lx)\n",
            mem_base, mem_end, free_begin, free_end);
    if (free_begin < free_end) {
        init_memmap(pa2page(free_begin), (free_end - free_begin) / PGSIZE);
    }
}



static void enable_paging(void)
{
    write_csr(satp, 0x8000000000000000 | (boot_pgdir_pa >> RISCV_PGSHIFT));
}

// boot_map_segment - setup&enable the paging mechanism
// parameters
//  la:   linear address of this memory need to map (after x86 segment map)
//  size: memory size
//  pa:   physical address of this memory
//  perm: permission of this memory
static void boot_map_segment(pde_t *pgdir, uintptr_t la, size_t size,
                             uintptr_t pa, uint32_t perm)
{
    assert(PGOFF(la) == PGOFF(pa));
    size_t n = ROUNDUP(size + PGOFF(la), PGSIZE) / PGSIZE;
    la = ROUNDDOWN(la, PGSIZE);
    pa = ROUNDDOWN(pa, PGSIZE);
    for (; n > 0; n--, la += PGSIZE, pa += PGSIZE)
    {
        pte_t *ptep = get_pte(pgdir, la, 1);
        assert(ptep != NULL);
        *ptep = pte_create(pa >> PGSHIFT, PTE_V | perm);
    }
}

// boot_alloc_page - allocate one page using pmm->alloc_pages(1)
// return value: the kernel virtual address of this allocated page
// note: this function is used to get the memory for PDT(Page Directory
// Table)&PT(Page Table)
static void *boot_alloc_page(void)
{
    struct Page *p = alloc_page();
    if (p == NULL)
    {
        panic("boot_alloc_page failed.\n");
    }
    return page2kva(p);
}

// pmm_init - setup a pmm to manage physical memory, build PDT&PT to setup
// paging mechanism
//         - check the correctness of pmm & paging mechanism, print PDT&PT
void pmm_init(void)
{
    // We need to alloc/free the physical memory (granularity is 4KB or other
    // size).
    // So a framework of physical memory manager (struct pmm_manager)is defined
    // in pmm.h
    // First we should init a physical memory manager(pmm) based on the
    // framework.
    // Then pmm can alloc/free the physical memory.
    // Now the first_fit/best_fit/worst_fit/buddy_system pmm are available.
    init_pmm_manager();

    // detect physical memory space, reserve already used memory,
    // then use pmm->init_memmap to create free page list
    page_init();

    // use pmm->check to verify the correctness of the alloc/free function in a
    // pmm
    check_alloc_page();
    // create boot_pgdir, an initial page directory(Page Directory Table, PDT)
    /* Build a fresh root: never descend through the bootstrap 1 GiB leaf. */
    boot_pgdir_va = boot_alloc_page();
    memset(boot_pgdir_va, 0, PGSIZE);
    boot_pgdir_pa = PADDR(boot_pgdir_va);

    check_pgdir();

    static_assert(KERNBASE % PTSIZE == 0 && KERNTOP % PTSIZE == 0);

    extern char etext[], erodata[];
    uintptr_t text_end = (uintptr_t)etext;
    uintptr_t ro_end = (uintptr_t)erodata;
    uintptr_t memory_end = (uintptr_t)KADDR(npage * PGSIZE - 1) + 1;
    boot_map_segment(boot_pgdir_va, KERNBASE, text_end - KERNBASE,
                     (KERNBASE - PHYSICAL_MEMORY_OFFSET), PTE_R | PTE_X);
    boot_map_segment(boot_pgdir_va, text_end, ro_end - text_end,
                     PADDR(text_end), PTE_R);
    boot_map_segment(boot_pgdir_va, ro_end, memory_end - ro_end,
                     PADDR(ro_end), PTE_R | PTE_W);
    enable_paging();
    flush_tlb();

    // now the basic virtual memory map(see memalyout.h) is established.
    // check the correctness of the basic virtual memory map.
    check_boot_pgdir();

    kmalloc_init();
}

// get_pte - get pte and return the kernel virtual address of this pte for la
//        - if the PT contians this pte didn't exist, alloc a page for PT
// parameter:
//  pgdir:  the kernel virtual base address of PDT
//  la:     the linear address need to map
//  create: a logical value to decide if alloc a page for PT
// return vaule: the kernel virtual address of this pte
pte_t *get_pte(pde_t *pgdir, uintptr_t la, bool create)
{
    pde_t *pdep1 = &pgdir[PDX1(la)];
    struct Page *new_middle = NULL;
    bool changed = 0;
    if (!(*pdep1 & PTE_V))
    {
        struct Page *page;
        if (!create || (page = alloc_page()) == NULL)
        {
            return NULL;
        }
        set_page_ref(page, 1);
        uintptr_t pa = page2pa(page);
        memset(KADDR(pa), 0, PGSIZE);
        *pdep1 = pte_create(page2ppn(page), PTE_V);
        new_middle = page;
        changed = 1;
    }
    /* A huge-page leaf is not a pointer to another page table. */
    if (*pdep1 & (PTE_R | PTE_W | PTE_X))
    {
        return NULL;
    }
    pde_t *pdep0 = &((pte_t *)KADDR(PDE_ADDR(*pdep1)))[PDX0(la)];
    if (!(*pdep0 & PTE_V))
    {
        struct Page *page;
        if (!create || (page = alloc_page()) == NULL)
        {
            if (new_middle != NULL)
            {
                *pdep1 = 0;
                free_page(new_middle);
                flush_tlb();
            }
            return NULL;
        }
        set_page_ref(page, 1);
        uintptr_t pa = page2pa(page);
        memset(KADDR(pa), 0, PGSIZE);
        *pdep0 = pte_create(page2ppn(page), PTE_V);
        changed = 1;
    }
    if (*pdep0 & (PTE_R | PTE_W | PTE_X))
    {
        return NULL;
    }
    if (changed)
    {
        flush_tlb();
    }
    return &((pte_t *)KADDR(PDE_ADDR(*pdep0)))[PTX(la)];
}

// get_page - get related Page struct for linear address la using PDT pgdir
struct Page *get_page(pde_t *pgdir, uintptr_t la, pte_t **ptep_store)
{
    pte_t *ptep = get_pte(pgdir, la, 0);
    if (ptep_store != NULL)
    {
        *ptep_store = ptep;
    }
    if (ptep != NULL && *ptep & PTE_V)
    {
        return pte2page(*ptep);
    }
    return NULL;
}

// page_remove_pte - free an Page sturct which is related linear address la
//                - and clean(invalidate) pte which is related linear address la
// note: PT is changed, so the TLB need to be invalidate
static void page_remove_pte(pde_t *pgdir, uintptr_t la, pte_t *ptep)
{
    if (*ptep & PTE_V)
    {
        struct Page *page = pte2page(*ptep);
        *ptep = 0;
        tlb_invalidate(pgdir, la);
        if (page_ref_dec(page) == 0)
        {
            free_page(page);
        }
    }
}

void unmap_range(pde_t *pgdir, uintptr_t start, uintptr_t end)
{
    assert(start % PGSIZE == 0 && end % PGSIZE == 0);
    assert(USER_ACCESS(start, end));

    do
    {
        pte_t *ptep = get_pte(pgdir, start, 0);
        if (ptep == NULL)
        {
            start = ROUNDDOWN(start + PTSIZE, PTSIZE);
            continue;
        }
        if (*ptep != 0)
        {
            page_remove_pte(pgdir, start, ptep);
        }
        start += PGSIZE;
    } while (start != 0 && start < end);
}

void exit_range(pde_t *pgdir, uintptr_t start, uintptr_t end)
{
    assert(start % PGSIZE == 0 && end % PGSIZE == 0 && USER_ACCESS(start, end));
    for (uintptr_t va = ROUNDDOWN(start, PTSIZE); va < end; va += PTSIZE)
    {
        pde_t *root = &pgdir[PDX1(va)];
        if (!(*root & PTE_V))
            continue;
        pde_t *middle = page2kva(pde2page(*root));
        pde_t *slot = &middle[PDX0(va)];
        if (*slot & PTE_V)
        {
            pte_t *leaves = page2kva(pde2page(*slot));
            size_t i = 0;
            while (i < NPTEENTRY && leaves[i] == 0)
                i++;
            if (i == NPTEENTRY)
            {
                struct Page *page = pde2page(*slot);
                *slot = 0;
                flush_tlb();
                free_page(page);
            }
        }
        size_t i = 0;
        while (i < NPDEENTRY && middle[i] == 0)
            i++;
        if (i == NPDEENTRY)
        {
            struct Page *page = pde2page(*root);
            *root = 0;
            flush_tlb();
            free_page(page);
        }
    }
}

//lab5 function3 2412744
int copy_range(pde_t *to, pde_t *from, uintptr_t start, uintptr_t end, bool share)
{
    assert(start % PGSIZE == 0 && end % PGSIZE == 0 && USER_ACCESS(start, end));
    for (uintptr_t va = start; va < end;)
    {
        pte_t *source = get_pte(from, va, 0);
        if (source == NULL)
        {
            va = ROUNDDOWN(va, PTSIZE) + PTSIZE;
            continue;
        }
        if (*source & PTE_V)
        {
            struct Page *page = pte2page(*source);
            struct Page *target = share ? page : alloc_page();
            if (target == NULL)
                return -E_NO_MEM;
            if (!share)
                memcpy(page2kva(target), page2kva(page), PGSIZE);
            pte_t perm = *source & (PTE_USER | PTE_COW);
            if (share && (perm & PTE_W))
                perm = (perm & ~PTE_W) | PTE_COW;
            int ret = page_insert(to, target, va, perm);
            if (ret != 0)
            {
                if (!share)
                    free_page(target);
                return ret;
            }
        }
        va += PGSIZE;
    }
    return 0;
}

void cow_protect_range(pde_t *pgdir, uintptr_t start, uintptr_t end)
{
    for (uintptr_t va = start; va < end;)
    {
        pte_t *pte = get_pte(pgdir, va, 0);
        if (pte == NULL)
        {
            va = ROUNDDOWN(va, PTSIZE) + PTSIZE;
            continue;
        }
        if ((*pte & (PTE_V | PTE_W)) == (PTE_V | PTE_W))
            *pte = (*pte & ~PTE_W) | PTE_COW;
        va += PGSIZE;
    }
}

//lab4 请补充你在lab4中的代码
void page_remove(pde_t *pgdir, uintptr_t la)
{
    pte_t *ptep = get_pte(pgdir, la, 0);
    if (ptep != NULL)
    {
        page_remove_pte(pgdir, la, ptep);
    }
}

int page_insert(pde_t *pgdir, struct Page *page, uintptr_t la, uint32_t perm)
{
    pte_t *ptep = get_pte(pgdir, la, 1);
    if (ptep == NULL)
    {
        return -E_NO_MEM;
    }
    /* Acquire the new reference before removing a possibly identical page. */
    page_ref_inc(page);
    if (*ptep & PTE_V)
    {
        if (pte2page(*ptep) == page)
        {
            page_ref_dec(page);
        }
        else
        {
            page_remove_pte(pgdir, la, ptep);
        }
    }
    *ptep = pte_create(page2ppn(page), perm);
    tlb_invalidate(pgdir, la);
    return 0;
}


// invalidate a TLB entry, but only if the page tables being
// edited are the ones currently in use by the processor.
void tlb_invalidate(pde_t *pgdir, uintptr_t la)
{
    asm volatile("sfence.vma %0" : : "r"(la) : "memory");
}

// pgdir_alloc_page - call alloc_page & page_insert functions to
//                  - allocate a page size memory & setup an addr map
//                  - pa<->la with linear address la and the PDT pgdir
struct Page *pgdir_alloc_page(pde_t *pgdir, uintptr_t la, uint32_t perm)
{
    struct Page *page = alloc_page();
    if (page != NULL)
    {
        if (page_insert(pgdir, page, la, perm) != 0)
        {
            free_page(page);
            return NULL;
        }
        // swap_map_swappable(check_mm_struct, la, page, 0);
        page->pra_vaddr = la;
        assert(page_ref(page) == 1);
        // cprintf("get No. %d  page: pra_vaddr %x, pra_link.prev %x,
        // pra_link_next %x in pgdir_alloc_page\n", (page-pages),
        // page->pra_vaddr,page->pra_page_link.prev,
        // page->pra_page_link.next);
    }

    return page;
}

static void check_alloc_page(void)
{
    pmm_manager->check();
    cprintf("check_alloc_page() succeeded!\n");
}

static void check_pgdir(void)
{
    // assert(npage <= KMEMSIZE / PGSIZE);
    // The memory starts at 2GB in RISC-V
    // so npage is always larger than KMEMSIZE / PGSIZE
    size_t nr_free_store;

    nr_free_store = nr_free_pages();

    assert(npage <= KERNTOP / PGSIZE);
    assert(boot_pgdir_va != NULL && (uint32_t)PGOFF(boot_pgdir_va) == 0);
    assert(get_page(boot_pgdir_va, 0x0, NULL) == NULL);

    struct Page *p1, *p2;
    p1 = alloc_page();
    assert(page_insert(boot_pgdir_va, p1, 0x0, 0) == 0);

    pte_t *ptep;
    assert((ptep = get_pte(boot_pgdir_va, 0x0, 0)) != NULL);
    assert(pte2page(*ptep) == p1);
    assert(page_ref(p1) == 1);

    ptep = (pte_t *)KADDR(PDE_ADDR(boot_pgdir_va[0]));
    ptep = (pte_t *)KADDR(PDE_ADDR(ptep[0])) + 1;
    assert(get_pte(boot_pgdir_va, PGSIZE, 0) == ptep);

    p2 = alloc_page();
    assert(page_insert(boot_pgdir_va, p2, PGSIZE, PTE_U | PTE_W) == 0);
    assert((ptep = get_pte(boot_pgdir_va, PGSIZE, 0)) != NULL);
    assert(*ptep & PTE_U);
    assert(*ptep & PTE_W);
    /* Sv39 requires U/A/D clear in non-leaf entries. */
    assert((boot_pgdir_va[0] & (PTE_U | PTE_A | PTE_D | PTE_R | PTE_W | PTE_X)) == 0);
    assert(page_ref(p2) == 1);

    assert(page_insert(boot_pgdir_va, p1, PGSIZE, 0) == 0);
    assert(page_ref(p1) == 2);
    assert(page_ref(p2) == 0);
    assert((ptep = get_pte(boot_pgdir_va, PGSIZE, 0)) != NULL);
    assert(pte2page(*ptep) == p1);
    assert((*ptep & PTE_U) == 0);

    page_remove(boot_pgdir_va, 0x0);
    assert(page_ref(p1) == 1);
    assert(page_ref(p2) == 0);

    page_remove(boot_pgdir_va, PGSIZE);
    assert(page_ref(p1) == 0);
    assert(page_ref(p2) == 0);

    assert(page_ref(pde2page(boot_pgdir_va[0])) == 1);

    pde_t *pd1 = boot_pgdir_va, *pd0 = page2kva(pde2page(boot_pgdir_va[0]));
    free_page(pde2page(pd0[0]));
    free_page(pde2page(pd1[0]));
    boot_pgdir_va[0] = 0;
    flush_tlb();

    assert(nr_free_store == nr_free_pages());

    cprintf("check_pgdir() succeeded!\n");
}

static void check_boot_pgdir(void)
{
    size_t nr_free_store;
    pte_t *ptep;
    nr_free_store = nr_free_pages();

    for (uintptr_t i = PADDR(KERNBASE); i < npage * PGSIZE; i += PGSIZE)
    {
        assert((ptep = get_pte(boot_pgdir_va, (uintptr_t)KADDR(i), 0)) != NULL);
        assert(PTE_ADDR(*ptep) == i);
    }

    assert(boot_pgdir_va[0] == 0);

    struct Page *p;
    p = alloc_page();
    assert(page_insert(boot_pgdir_va, p, 0x100, PTE_W | PTE_R) == 0);
    assert(page_ref(p) == 1);
    assert(page_insert(boot_pgdir_va, p, 0x100 + PGSIZE, PTE_W | PTE_R) == 0);
    assert(page_ref(p) == 2);

    const char *str = "ucore: Hello world!!";
    strcpy((void *)0x100, str);
    assert(strcmp((void *)0x100, (void *)(0x100 + PGSIZE)) == 0);

    *(char *)(page2kva(p) + 0x100) = '\0';
    assert(strlen((const char *)0x100) == 0);

    pde_t *pd1 = boot_pgdir_va, *pd0 = page2kva(pde2page(boot_pgdir_va[0]));
    free_page(p);
    free_page(pde2page(pd0[0]));
    free_page(pde2page(pd1[0]));
    boot_pgdir_va[0] = 0;
    flush_tlb();

    assert(nr_free_store == nr_free_pages());

    cprintf("check_boot_pgdir() succeeded!\n");
}

void print_pgdir(void)
{
    pde_t *root = current->mm == NULL ? boot_pgdir_va : current->mm->pgdir;
    cprintf("user pgdir for pid %d\n", current->pid);
    for (uintptr_t start = USERBASE; start < USERTOP;)
    {
        pte_t *pte = get_pte(root, start, 0);
        if (pte == NULL)
        {
            start = ROUNDDOWN(start, PTSIZE) + PTSIZE;
            continue;
        }
        if (!(*pte & PTE_V))
        {
            start += PGSIZE;
            continue;
        }
        pte_t flags = *pte & PTE_USER;
        uintptr_t end = start + PGSIZE;
        while (end < USERTOP)
        {
            pte_t *next = get_pte(root, end, 0);
            if (next == NULL || (*next & PTE_USER) != flags)
                break;
            end += PGSIZE;
        }
        cprintf("  %016lx-%016lx %c%c%c%c\n", start, end,
                flags & PTE_U ? 'u' : '-', flags & PTE_R ? 'r' : '-',
                flags & PTE_W ? 'w' : '-', flags & PTE_X ? 'x' : '-');
        start = end;
    }
}
