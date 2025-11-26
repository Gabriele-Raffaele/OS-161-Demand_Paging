/**
 * Authors: Gabriele Raffaele - 2025
 * Segments handling, used to distinguish among code, data, stack
 */

#include <types.h>
#include <lib.h>
#include <vm.h>
#include <kern/errno.h>
#include <uio.h>
#include <vnode.h>
#include <swapfile.h>
#include <vmstats.h>
#include <segment.h>

/**
 * @brief Creates a new segment.
 * 
 * Allocates the necessary memory using kmalloc and zeroes all fields.
 * Called during the creation of an address space by the functions
 * as_define_stack() and as_define_region() in addrspace.c.
 *
 * @return Pointer to the newly created segment.
 */
ps_t *seg_create(void) {

    ps_t *proc_segment;

    /*
     * Memory allocation
     */
    proc_segment = (ps_t *)kmalloc(sizeof(ps_t));

    if (proc_segment == NULL) {
        return (ps_t *)NULL;
    }

    /*
     * Zeroing of all fields
     */
    proc_segment->permissions = 0;
    proc_segment->seg_size_bytes = 0;
    proc_segment->file_offset = 0;
    proc_segment->base_vaddr = 0;
    proc_segment->num_pages = 0;
    proc_segment->seg_size_words = 0;
    proc_segment->elf_vnode = NULL;
    proc_segment->page_table = NULL;

    return proc_segment;
}

/**
 * @brief Defines the fields of a segment using parameters from the caller.
 * 
 * This function sets the values of the segment structure fields based on the
 * arguments passed by as_define_region(). It does not set up the page table,
 * which is handled separately. This function is intended only for code and
 * data regions, not for the stack.
 *
 * @param proc_seg Pointer to the segment to define.
 * @param seg_size_bytes Size of the segment in bytes.
 * @param file_offset Offset in the file associated with the segment.
 * @param base_vaddr Base virtual address of the segment.
 * @param num_pages Number of pages in the segment.
 * @param seg_size_words Size of the segment in words.
 * @param elf_vnode Pointer to the vnode representing the ELF file.
 * @param read Indicates if the segment is readable (must be true).
 * @param write Indicates if the segment is writable.
 * @param execute Indicates if the segment is executable.
 * 
 * @return 0 on success.
 */
int seg_define(ps_t *proc_seg, size_t seg_size_bytes, off_t file_offset, vaddr_t base_vaddr,
                size_t num_pages, size_t seg_size_words, struct vnode *elf_vnode, char read, char write, char execute) {
    
    KASSERT(read);                              /* Read operation should be always allowed */
    KASSERT(proc_seg != NULL);
    KASSERT(elf_vnode != NULL);
    KASSERT(proc_seg->page_table == NULL);
    
    if (write) {
        proc_seg->permissions = PAGE_RW;
    }
    else if (execute) {
        proc_seg->permissions = PAGE_EXE;
    }
    else {
        proc_seg->permissions = PAGE_RONLY;
    }

    proc_seg->seg_size_bytes = seg_size_bytes;
    proc_seg->file_offset = file_offset;
    proc_seg->base_vaddr = base_vaddr;
    proc_seg->num_pages = num_pages;
    proc_seg->seg_size_words = seg_size_words;
    proc_seg->elf_vnode = elf_vnode;

    return 0;
}

/**
 * @brief Defines a stack segment and allocates its page table.
 * 
 * Similar to seg_define(), but specifically for the stack and invoked by
 * as_define_stack(). Since the stack does not exist in a file:
 * - File offset and file size fields are set to 0.
 * - Number of pages is defined by PAGEVM_STACKPAGES (18 pages).
 * - Memory size in words is calculated as num_pages * PAGE_SIZE.
 * - elf_vnode pointer is NULL, as no file loading is needed for the stack.
 * 
 * Unlike other segments, seg_prepare() is not called for the stack.
 * Therefore, the page table is created and initialized directly in this function
 * via pt_create(), maintaining consistency with the DUMBVM setup.
 *
 * @param proc_seg Pointer to the segment to define.
 * @param base_vaddr Base virtual address of the stack.
 * @param num_pages Number of pages for the stack segment.
 *
 * @return 0 on success, ENOMEM if page table allocation fails.
 */
int seg_define_stack(ps_t *proc_seg, vaddr_t base_vaddr, size_t num_pages) {

    pt_t *page_table;

    KASSERT(proc_seg != NULL);
    KASSERT(proc_seg->page_table == NULL);
    KASSERT(num_pages > 0);     /* Stack cannot have 0 pages */

    proc_seg->permissions = PAGE_STACK;
    proc_seg->seg_size_bytes = 0;
    proc_seg->file_offset = 0;
    proc_seg->base_vaddr = base_vaddr;
    proc_seg->num_pages = num_pages;
    proc_seg->seg_size_words = num_pages * PAGE_SIZE;
    proc_seg->elf_vnode = NULL;     /* Not necessary since there are no stack pages to load from disk */

    /*
     * For stack, seg_prepare is not invoked -> Page table initialization is done here
     */
    page_table = pt_create(proc_seg->num_pages, proc_seg->base_vaddr);

    if (page_table == NULL) {
        return ENOMEM;
    }

    proc_seg->page_table = page_table;

    return 0;
}

/**
 * @brief Allocates and initializes the page table for a segment.
 * 
 * Used for code and data segments only, and invoked once per segment
 * inside as_prepare_load(). The page table is created using pt_create()
 * based on the number of pages and base virtual address of the segment.
 *
 * @param proc_seg Pointer to the segment whose page table is to be created.
 *
 * @return 0 on success, ENOMEM if page table allocation fails.
 */
int seg_prepare(ps_t *proc_seg) {

    pt_t *page_table;

    /*
     * Page table initialization for segment
     * Invoked only for text and data segments
     */
    page_table = pt_create(proc_seg->num_pages, proc_seg->base_vaddr);

    if (page_table == NULL) {
        return ENOMEM;
    }

    proc_seg->page_table = page_table;

    return 0;
}

/**
 * @brief Performs a deep copy of a segment into a destination segment.
 * 
 * Invoked in _as_copy_, the function follows these steps:
 * 1. Creates a new segment using seg_create().
 * 2. Defines the segment structure depending on the type:
 *    - For code/data segments, calls seg_define().
 *    - For the stack segment, calls seg_define_stack().
 * 3. Prepares the page table (via seg_prepare()) only for code and data segments,
 *    following the initialization pattern used in as_prepare_load().
 * 
 * The actual page table contents are copied by the page table module (pt),
 * ensuring consistent replication of virtual-to-physical mappings.
 *
 * @param src Pointer to the source segment to copy.
 * @param dest Pointer to the destination segment pointer, which will be set
 *             to point to the newly created copy.
 *
 * @return 0 on success, ENOMEM if memory allocation or segment definition fails.
 */
int seg_copy(ps_t *src, ps_t **dest) {

    ps_t *new_seg;
    int seg_define_result;
    char writable, executable;

    KASSERT(dest != NULL);
    KASSERT(src != NULL);
    KASSERT(src->page_table != NULL);
    KASSERT(src->permissions == PAGE_STACK || src->elf_vnode != NULL);  /* vnode pointer NULL is allowed only for stack */

    /*
     * Segment creation
     */
    new_seg = seg_create();

    if (new_seg == NULL) {
        return ENOMEM;
    }

    /*
     * Segment definition: discrimination between stack and other segments
     */
    if (src->permissions != PAGE_STACK) {
        writable = (src->permissions == PAGE_RW) ? 1 : 0;
        executable = (src->permissions == PAGE_EXE) ? 1 : 0;
        seg_define_result = seg_define(
            new_seg, src->seg_size_bytes, src->file_offset, src->base_vaddr, 
            src->num_pages, src->seg_size_words, src->elf_vnode, 1, writable, executable
        );
    }
    else {
        seg_define_result = seg_define_stack(new_seg, src->base_vaddr, src->num_pages);
    }

    if (seg_define_result) {
        return ENOMEM;
    }

    /*
     * Segment preparation (page table creation) for text and data segment
     * Similar to the pattern used in address space definition and preparation
     */
    if (src->permissions != PAGE_STACK) {
        seg_prepare(new_seg);
    }
    
    *dest = new_seg;

    return 0;
}

/**
 * @brief Retrieves the physical address of a memory page for a given virtual address.
 * 
 * Invoked by _vm_fault_ after a TLB miss. The function uses pt_get_entry()
 * from the page table module (_pt_) to find the corresponding entry
 * and return its physical address.
 *
 * @param proc_seg Pointer to the segment containing the page table.
 * @param vaddr Virtual address that caused the TLB miss.
 *
 * @return Physical address corresponding to the given virtual address.
 */
paddr_t seg_get_paddr(ps_t *proc_seg, vaddr_t vaddr) {

    paddr_t paddr;

    KASSERT(proc_seg != NULL);
    KASSERT(proc_seg->page_table != NULL);

    paddr = pt_get_entry(proc_seg->page_table, vaddr);

    return paddr;
}

/**
 * @brief Adds a virtual-to-physical address mapping to a segment's page table.
 * 
 * Invoked by _vm_fault_ after a TLB miss. Uses pt_add_entry() from the
 * page table module (_pt_) to insert the (virtual address, physical address)
 * pair into the segment's page table.
 *
 * @param proc_seg Pointer to the segment whose page table will be updated.
 * @param vaddr Virtual address to map.
 * @param paddr Physical address corresponding to the virtual address.
 */
void seg_add_pt_entry(ps_t *proc_seg, vaddr_t vaddr, paddr_t paddr) {

    KASSERT(proc_seg != NULL);
    KASSERT(proc_seg->page_table != NULL);

    pt_add_entry(proc_seg->page_table, vaddr, paddr);
}

/**
 * @brief Dynamically loads a page from the executable into memory.
 * 
 * Given a segment and a virtual address, this function loads the corresponding
 * page into a provided physical address if the page is not already resident
 * or swapped out. It handles first, last, and intermediate pages differently
 * due to possible offsets and partial page usage.
 * 
 * The function computes:
 * - load_paddr: the physical address where the page should be loaded.
 * - load_len_bytes: the number of bytes to read from the ELF file.
 * - elf_offset: offset in the ELF file to start reading from.
 * 
 * The memory area for the page is zeroed before reading. The actual reading
 * is performed via uio_kinit() and VOP_READ(). Page fault statistics are updated
 * depending on whether the page is zeroed or read from the executable.
 *
 * @param proc_seg Pointer to the segment containing the page.
 * @param vaddr Virtual address of the page to load.
 * @param paddr Physical address where the page will be loaded.
 *
 * @return 0 on success, or an error code if reading from the executable fails
 *         or is truncated.
 */
int seg_load_page(ps_t *proc_seg, vaddr_t vaddr, paddr_t paddr) {

    vaddr_t page_seg_base_vaddr, seg_base_offset_in_page, previous_pages_offset;
    unsigned long index;
    paddr_t load_paddr;
    size_t load_len_bytes;
    off_t elf_offset;
    struct iovec iovec;
    struct uio uio;
    int result;

    KASSERT(proc_seg != NULL);
    KASSERT(proc_seg->elf_vnode != NULL);
    
    /*
     * Segment start virtual address, page aligned. Used
     * to compute index of entry in page table.
     */
    page_seg_base_vaddr = proc_seg->base_vaddr & PAGE_FRAME;
    index = (vaddr - page_seg_base_vaddr) / PAGE_SIZE;

    KASSERT(index < proc_seg->num_pages);

    /*
     *  Offset of segment start virtual address in its first page
     */  
    seg_base_offset_in_page = proc_seg->base_vaddr & (~PAGE_FRAME);

    /*
     * Faulty virtual address is in first page. Segment virtual space could
     * begin with an internal page offset: page loading must start from begin of
     * segment for needed length, zeroing the starting (and final, if needed)
     * portion of the physical frame.
     */
    if (index == 0) {
        /*
         * Physical frame is filled as it was in the ELF file
         */
        load_paddr = paddr + seg_base_offset_in_page;

        /*
         * Loading starts from the beginning of the segment virtual space
         */
        elf_offset = proc_seg->file_offset;

        /*
         * If the number of bytes to load is limited to the current page, all
         * segment is loaded, otherwise only the portion in the current page
         * is loaded
         */
        if (proc_seg->seg_size_bytes > PAGE_SIZE - seg_base_offset_in_page) {
            load_len_bytes = PAGE_SIZE - seg_base_offset_in_page;
        }
        else {
            load_len_bytes = proc_seg->seg_size_bytes;
        }
    }
    /*
     * Faulty virtual address is in last page. Loading point is at page beginning,
     * number of bytes to read depend to the length of the segment virtual space.
     * The other portion of the page must be zeroed.
     */
    else if (index == proc_seg->num_pages - 1) {
        
        /*
         * Loading starts at page beginning
         */
        load_paddr = paddr;

        /*
         * Offset in ELF is given by:
         * - segment offset in ELF
         * - number of bytes of previous pages
         * - removing the base offset of the segment in the first page
         */
        previous_pages_offset = (proc_seg->num_pages - 1) * PAGE_SIZE - seg_base_offset_in_page;
        elf_offset = proc_seg->file_offset + previous_pages_offset;

        /*
         * The number of bytes to read could be:
         * - 0: the effective dimension of the segment is lower than what can be stored in the pages allocated for it
         *      and the faulty address is there
         * - >0: there is some content of the segment to read in the current page
         */
        if (proc_seg->seg_size_bytes <= previous_pages_offset) {
            load_len_bytes = 0;
        }
        else {
            load_len_bytes = proc_seg->seg_size_bytes - previous_pages_offset;
        }
    }
    /*
     * Faulty address is inside a middle page. Loading point is at page beginning,
     * file offset depend on page index; the number of bytes to read could be the whole page,
     * a portion of it or it could be zero. The other portion of the page must be zeroed.
     */
    else {
        /*
         * Loading starts at page beginning
         */
        load_paddr = paddr;

        /*
         * Offset in ELF is computed as in the previous case
         */
        previous_pages_offset = index * PAGE_SIZE - seg_base_offset_in_page;
        elf_offset = proc_seg->file_offset + previous_pages_offset;

        /*
         * The number of bytes to read could be:
         * - 0: as in previous case
         * - PAGE_SIZE: the segment does not finish in the current page, so this must be fully loaded
         * - otherwise: the segment ends in the current page, but this is not the last one allocated for the segment
         */
        if (proc_seg->seg_size_bytes <= previous_pages_offset) {
            load_len_bytes = 0;
        }
        else if (proc_seg->seg_size_bytes > PAGE_SIZE + previous_pages_offset) {
            load_len_bytes = PAGE_SIZE;
        }
        else {
            load_len_bytes = proc_seg->seg_size_bytes - previous_pages_offset;
        }
    }

    /*
     * The physical frame corresponding to the page to load
     * is zeroed: it will be filled (if necessary) using VOP_READ
     */
    bzero((void *)PADDR_TO_KVADDR(paddr), PAGE_SIZE);

    /*
     * Update statistics:
     * - if there are no bytes to read, it is a page fault requiring a new zeroed page
     * - otherwise, it is a page fault that requires a read operation from ELF file and, consequently, from disk
     */
    if (load_len_bytes == 0) {
        vmstats_increment(VMSTAT_PAGE_FAULT_ZERO);
    }
    else {
        vmstats_increment(VMSTAT_PAGE_FAULT_DISK);
        vmstats_increment(VMSTAT_PAGE_FAULT_ELF);
    }

    /*
     * Read from ELF file, given physical start addres in memory, start offset in ELF file
     * and number of bytes to read 
     */
    uio_kinit(&iovec, &uio, (void *)PADDR_TO_KVADDR(load_paddr), load_len_bytes, elf_offset, UIO_READ);
    result = VOP_READ(proc_seg->elf_vnode, &uio);

    if (result) {
        return result;
    }

    /*
     * Successful read, but stopped before reading all bytes for some reason
     */
    if (uio.uio_resid > 0) {
        kprintf("Error: truncated read on executable");
        return ENOEXEC;
    }

    return 0;
}

/**
 * @brief Marks a page of a segment as swapped out.
 * 
 * Invoked by the coremap module, specifically by allocate_user_page().
 * Internally calls pt_swap_out() from the page table module (_pt_) to update
 * the segment's page table and record the swap file offset for the given page.
 *
 * @param proc_seg Pointer to the segment containing the page.
 * @param swapfile_offset Offset in the swap file where the page is stored.
 * @param vaddr Virtual address of the page to mark as swapped out.
 */
void seg_swap_out(ps_t *proc_seg, off_t swapfile_offset, vaddr_t vaddr) {

    KASSERT(proc_seg != NULL);
    KASSERT(proc_seg->page_table != NULL);

    pt_swap_out(proc_seg->page_table, swapfile_offset, vaddr);
}

/**
 * @brief Performs a swap-in operation for a page marked as swapped out.
 * 
 * Given a virtual address and a physical frame to hold the page, the function:
 * 1. Retrieves the swap file offset for the page using pt_get_swap_offset(),
 *    consulting the segment's page table.
 * 2. Transfers the page data from the swap file to main memory via swap_in().
 * 3. Updates the page table using pt_swap_in() to mark the page as resident
 *    and map the virtual address to the physical address.
 *
 * This restores the page in RAM, making it accessible again to the requesting process.
 *
 * @param proc_seg Pointer to the segment containing the page.
 * @param vaddr Virtual address of the page to swap in.
 * @param paddr Physical address of the frame where the page will be loaded.
 */
void seg_swap_in(ps_t *proc_seg, vaddr_t vaddr, paddr_t paddr){

    off_t swapfile_offset;

    /*
     * Computes swapfile offset of the page of the given virtual address
     */
    swapfile_offset = pt_get_swap_offset(proc_seg->page_table, vaddr);

    /*
     * Performs actual page swap in
     */
    swap_in(paddr, swapfile_offset);

    /*
     * Marks as stored in memory the swapped-in page, together with its physical address
     */
    pt_swap_in(proc_seg->page_table, vaddr, paddr);
}

/**
 * @brief Destroys the given segment, freeing all associated resources.
 * 
 * The function performs the following steps:
 * - Checks that the segment pointer (_proc_seg_) is valid.
 * - If the segment has a page table, clears its contents using pt_clear_content(),
 *   freeing any physical or swapped pages associated with the segment.
 * - Calls pt_destroy() to deallocate the page table structure itself.
 * - Frees the memory occupied by the segment structure using kfree().
 * 
 * This function is called during the destruction of an address space
 * by as_destroy().
 *
 * @param proc_seg Pointer to the segment to destroy.
 */
void seg_destroy(ps_t *proc_seg){

    KASSERT(proc_seg != NULL);

    /*
     * Page table clearing and destruction
     */
    if (proc_seg->page_table != NULL) {
        pt_clear_content(proc_seg->page_table);
        pt_destroy(proc_seg->page_table);
    }

    kfree(proc_seg);
}