#include <vmm.h>
#include <sync.h>
#include <string.h>
#include <assert.h>
#include <stdio.h>
#include <error.h>
#include <pmm.h>
#include <riscv.h>
#include <kmalloc.h>

#ifndef LAB5_COW
#define LAB5_COW 1
#endif

/*
  vmm design include two parts: mm_struct (mm) & vma_struct (vma)
  mm is the memory manager for the set of continuous virtual memory
  area which have the same PDT. vma is a continuous virtual memory area.
  There a linear link list for vma & a redblack link list for vma in mm.
---------------
  mm related functions:
   golbal functions
     struct mm_struct * mm_create(void)
     void mm_destroy(struct mm_struct *mm)
     int do_pgfault(struct mm_struct *mm, uint32_t error_code, uintptr_t addr)
--------------
  vma related functions:
   global functions
     struct vma_struct * vma_create (uintptr_t vm_start, uintptr_t vm_end,...)
     void insert_vma_struct(struct mm_struct *mm, struct vma_struct *vma)
     struct vma_struct * find_vma(struct mm_struct *mm, uintptr_t addr)
   local functions
     inline void check_vma_overlap(struct vma_struct *prev, struct vma_struct *next)
---------------
   check correctness functions
     void check_vmm(void);
     void check_vma_struct(void);
     void check_pgfault(void);
*/

static void check_vmm(void);
static void check_vma_struct(void);

// mm_create -  alloc a mm_struct & initialize it.
struct mm_struct *
mm_create(void)
{
    struct mm_struct *mm = kmalloc(sizeof(struct mm_struct));

    if (mm != NULL)
    {
        list_init(&(mm->mmap_list));
        mm->mmap_cache = NULL;
        mm->pgdir = NULL;
        mm->map_count = 0;

        mm->sm_priv = NULL;

        set_mm_count(mm, 0);
        lock_init(&(mm->mm_lock));
    }
    return mm;
}

// vma_create - alloc a vma_struct & initialize it. (addr range: vm_start~vm_end)
struct vma_struct *
vma_create(uintptr_t vm_start, uintptr_t vm_end, uint32_t vm_flags)
{
    struct vma_struct *vma = kmalloc(sizeof(struct vma_struct));

    if (vma != NULL)
    {
        vma->vm_start = vm_start;
        vma->vm_end = vm_end;
        vma->vm_flags = vm_flags;
    }
    return vma;
}

// find_vma - find a vma  (vma->vm_start <= addr <= vma_vm_end)
struct vma_struct *
find_vma(struct mm_struct *mm, uintptr_t addr)
{
    struct vma_struct *vma = NULL;
    if (mm != NULL)
    {
        vma = mm->mmap_cache;
        if (!(vma != NULL && vma->vm_start <= addr && vma->vm_end > addr))
        {
            bool found = 0;
            list_entry_t *list = &(mm->mmap_list), *le = list;
            while ((le = list_next(le)) != list)
            {
                vma = le2vma(le, list_link);
                if (vma->vm_start <= addr && addr < vma->vm_end)
                {
                    found = 1;
                    break;
                }
            }
            if (!found)
            {
                vma = NULL;
            }
        }
        if (vma != NULL)
        {
            mm->mmap_cache = vma;
        }
    }
    return vma;
}

// check_vma_overlap - check if vma1 overlaps vma2 ?
static inline void
check_vma_overlap(struct vma_struct *prev, struct vma_struct *next)
{
    assert(prev->vm_start < prev->vm_end);
    assert(prev->vm_end <= next->vm_start);
    assert(next->vm_start < next->vm_end);
}

// insert_vma_struct -insert vma in mm's list link
void insert_vma_struct(struct mm_struct *mm, struct vma_struct *vma)
{
    assert(vma->vm_start < vma->vm_end);
    list_entry_t *list = &(mm->mmap_list);
    list_entry_t *le_prev = list, *le_next;

    list_entry_t *le = list;
    while ((le = list_next(le)) != list)
    {
        struct vma_struct *mmap_prev = le2vma(le, list_link);
        if (mmap_prev->vm_start > vma->vm_start)
        {
            break;
        }
        le_prev = le;
    }

    le_next = list_next(le_prev);

    /* check overlap */
    if (le_prev != list)
    {
        check_vma_overlap(le2vma(le_prev, list_link), vma);
    }
    if (le_next != list)
    {
        check_vma_overlap(vma, le2vma(le_next, list_link));
    }

    vma->vm_mm = mm;
    list_add_after(le_prev, &(vma->list_link));

    mm->map_count++;
}

// mm_destroy - free mm and mm internal fields
void mm_destroy(struct mm_struct *mm)
{
    assert(mm_count(mm) == 0);

    list_entry_t *list = &(mm->mmap_list), *le;
    while ((le = list_next(list)) != list)
    {
        list_del(le);
        kfree(le2vma(le, list_link)); // kfree vma
    }
    kfree(mm); // kfree mm
    mm = NULL;
}

int mm_map(struct mm_struct *mm, uintptr_t addr, size_t len, uint32_t vm_flags,
           struct vma_struct **vma_store)
{
    assert(mm != NULL);
    if (addr < USERBASE || addr >= USERTOP || len == 0 || len > USERTOP - addr)
        return -E_INVAL;
    uintptr_t start = ROUNDDOWN(addr, PGSIZE), end = ROUNDUP(addr + len, PGSIZE);
    list_entry_t *head = &mm->mmap_list;
    for (list_entry_t *entry = list_next(head); entry != head; entry = list_next(entry))
    {
        struct vma_struct *vma = le2vma(entry, list_link);
        if (vma->vm_start >= end)
            break;
        if (vma->vm_end > start)
            return -E_INVAL;
    }

    struct vma_struct *vma = vma_create(start, end, vm_flags);
    if (vma == NULL)
        return -E_NO_MEM;
    insert_vma_struct(mm, vma);
    if (vma_store != NULL)
        *vma_store = vma;
    return 0;
}

//lab5 function3 2412744
int dup_mmap(struct mm_struct *to, struct mm_struct *from)
{
    list_entry_t *head = &from->mmap_list;
    for (list_entry_t *entry = list_next(head); entry != head; entry = list_next(entry))
    {
        struct vma_struct *original = le2vma(entry, list_link);
        struct vma_struct *copy = vma_create(original->vm_start, original->vm_end, original->vm_flags);
        if (copy == NULL)
            return -E_NO_MEM;
        insert_vma_struct(to, copy);
        int ret = copy_range(to->pgdir, from->pgdir, copy->vm_start, copy->vm_end, LAB5_COW);
        if (ret != 0)
            return ret;
    }
    /* Nothing can fail in the commit pass. A failed clone keeps all parent PTEs intact. */
    if (LAB5_COW)
    {
        for (list_entry_t *entry = list_next(head); entry != head; entry = list_next(entry))
        {
            struct vma_struct *vma = le2vma(entry, list_link);
            cow_protect_range(from->pgdir, vma->vm_start, vma->vm_end);
        }
        flush_tlb();
    }
    return 0;
}

void exit_mmap(struct mm_struct *mm)
{
    assert(mm != NULL && mm_count(mm) == 0);
    pde_t *pgdir = mm->pgdir;
    list_entry_t *list = &(mm->mmap_list), *le = list;
    while ((le = list_next(le)) != list)
    {
        struct vma_struct *vma = le2vma(le, list_link);
        unmap_range(pgdir, vma->vm_start, vma->vm_end);
    }
    while ((le = list_next(le)) != list)
    {
        struct vma_struct *vma = le2vma(le, list_link);
        exit_range(pgdir, vma->vm_start, vma->vm_end);
    }
}

bool copy_from_user(struct mm_struct *mm, void *dst, const void *src, size_t len, bool writable)
{
    if (!user_mem_check(mm, (uintptr_t)src, len, writable))
    {
        return 0;
    }
    memcpy(dst, src, len);
    return 1;
}

int cow_resolve(struct mm_struct *mm, uintptr_t va)
{
    if (mm == NULL || !user_mem_check(mm, va, 1, 1))
        return -E_FAULT;
    va = ROUNDDOWN(va, PGSIZE);
    pte_t *pte = get_pte(mm->pgdir, va, 0);
    if ((*pte & PTE_COW) == 0 || (*pte & PTE_W) != 0)
        return -E_FAULT;

    struct Page *shared = pte2page(*pte);
    struct Page *private = shared;
    if (page_ref(shared) > 1)
    {
        private = alloc_page();
        if (private == NULL)
            return -E_NO_MEM;
        memcpy(page2kva(private), page2kva(shared), PGSIZE);
    }
    /* A valid marked leaf already has a table; replacing it never allocates one. */
    int ret = page_insert(mm->pgdir, private, va, (*pte & PTE_USER) | PTE_W);
    assert(ret == 0);
    return ret;
}

bool copy_to_user(struct mm_struct *mm, void *dst, const void *src, size_t len)
{
    uintptr_t start = (uintptr_t)dst;
    if (!user_mem_check(mm, start, len, 1))
        return 0;
    if (mm == NULL)
    {
        memcpy(dst, src, len);
        return 1;
    }
    uintptr_t end = start + len;
    /* Prepare all pages before making the first byte of the write visible. */
    for (uintptr_t va = start; va < end; va = ROUNDDOWN(va, PGSIZE) + PGSIZE)
    {
        pte_t *pte = get_pte(mm->pgdir, va, 0);
        if ((*pte & PTE_COW) && cow_resolve(mm, va) != 0)
            return 0;
    }
    for (uintptr_t va = start; va < end;)
    {
        struct Page *page = get_page(mm->pgdir, va, NULL);
        size_t count = PGSIZE - PGOFF(va);
        if (count > end - va)
            count = end - va;
        memcpy((unsigned char *)page2kva(page) + PGOFF(va),
               (const unsigned char *)src + (va - start), count);
        va += count;
    }
    return 1;
}

// vmm_init - initialize virtual memory management
//          - now just call check_vmm to check correctness of vmm
void vmm_init(void)
{
    check_vmm();
}

// check_vmm - check correctness of vmm
static void
check_vmm(void)
{
    // size_t nr_free_pages_store = nr_free_pages();

    check_vma_struct();
    // check_pgfault();

    cprintf("check_vmm() succeeded.\n");
}

static void
check_vma_struct(void)
{
    // size_t nr_free_pages_store = nr_free_pages();

    struct mm_struct *mm = mm_create();
    assert(mm != NULL);

    int step1 = 10, step2 = step1 * 10;

    int i;
    for (i = step1; i >= 1; i--)
    {
        struct vma_struct *vma = vma_create(i * 5, i * 5 + 2, 0);
        assert(vma != NULL);
        insert_vma_struct(mm, vma);
    }

    for (i = step1 + 1; i <= step2; i++)
    {
        struct vma_struct *vma = vma_create(i * 5, i * 5 + 2, 0);
        assert(vma != NULL);
        insert_vma_struct(mm, vma);
    }

    list_entry_t *le = list_next(&(mm->mmap_list));

    for (i = 1; i <= step2; i++)
    {
        assert(le != &(mm->mmap_list));
        struct vma_struct *mmap = le2vma(le, list_link);
        assert(mmap->vm_start == i * 5 && mmap->vm_end == i * 5 + 2);
        le = list_next(le);
    }

    for (i = 5; i <= 5 * step2; i += 5)
    {
        struct vma_struct *vma1 = find_vma(mm, i);
        assert(vma1 != NULL);
        struct vma_struct *vma2 = find_vma(mm, i + 1);
        assert(vma2 != NULL);
        struct vma_struct *vma3 = find_vma(mm, i + 2);
        assert(vma3 == NULL);
        struct vma_struct *vma4 = find_vma(mm, i + 3);
        assert(vma4 == NULL);
        struct vma_struct *vma5 = find_vma(mm, i + 4);
        assert(vma5 == NULL);

        assert(vma1->vm_start == i && vma1->vm_end == i + 2);
        assert(vma2->vm_start == i && vma2->vm_end == i + 2);
    }

    for (i = 4; i >= 0; i--)
    {
        struct vma_struct *vma_below_5 = find_vma(mm, i);
        if (vma_below_5 != NULL)
        {
            cprintf("vma_below_5: i %x, start %x, end %x\n", i, vma_below_5->vm_start, vma_below_5->vm_end);
        }
        assert(vma_below_5 == NULL);
    }

    mm_destroy(mm);

    cprintf("check_vma_struct() succeeded!\n");
}
bool user_mem_check(struct mm_struct *mm, uintptr_t addr, size_t len, bool write)
{
    if (len == 0 || len > (uintptr_t)-1 - addr)
        return 0;
    uintptr_t end = addr + len;
    if (mm == NULL)
        return KERN_ACCESS(addr, end);
    if (!USER_ACCESS(addr, end))
        return 0;

    for (uintptr_t cursor = addr; cursor < end;)
    {
        struct vma_struct *vma = find_vma(mm, cursor);
        if (vma == NULL || !(vma->vm_flags & (write ? VM_WRITE : VM_READ)))
            return 0;
        if (write && (vma->vm_flags & VM_STACK) && cursor < vma->vm_start + PGSIZE)
            return 0;
        pte_t *pte = get_pte(mm->pgdir, cursor, 0);
        pte_t required = PTE_U | PTE_V | PTE_R;
        if (pte == NULL || (*pte & required) != required ||
            (write && !(*pte & (PTE_W | PTE_COW))))
            return 0;
        cursor = ROUNDDOWN(cursor, PGSIZE) + PGSIZE;
    }
    return 1;
}
