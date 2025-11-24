/** 
 * Author: Gabriele Raffaele - 2025
 * Page table handling module
 */

#include <types.h>
#include <lib.h>
#include <kern/errno.h>
#include <vm.h>
#include <swapfile.h>
#include <coremap.h>
#include <pt.h>

/**
 * @brief Copies the page_buffer contents from a source page table to a destination page table.
 *
 * This function iterates over all entries in the source page table's
 * page_buffer and replicates them into the destination page table.
 * It is used internally by pt_copy() to perform a full duplication
 * of a page table, including its buffered page metadata.
 *
 * @param src Pointer to the source page table.
 * @param dest Pointer to the destination page table, whose page_buffer
 *             will be overwritten with the copied contents.
 */
static void pt_page_buffer_copy(pt_t *src, pt_t *dest) {
    unsigned long i;

    for(i = 0; i < src->num_pages; i++) {
        dest->page_buffer[i] = src->page_buffer[i];
    }
}

/**
 * @brief Computes the page table index corresponding to a given virtual address.
 *
 * Each entry in the page table represents a page of the segment. The function:
 * 1. Aligns the virtual address to the page frame.
 * 2. Computes the index relative to the segment by subtracting the
 *    segment's base address and dividing by the page size.
 * 3. Asserts that the resulting index is within the bounds of the page table.
 *
 * @param pt Pointer to the page table.
 * @param vaddr Virtual address to convert.
 *
 * @return Index in the page table corresponding to the page containing vaddr.
 */
static unsigned long pt_get_entry_index(pt_t *pt, vaddr_t vaddr) {

    vaddr_t page_vaddr;
    unsigned long index;

    /*
     * Given virtual address, its page is loaded at entry position
     * in page aligned way, so that each entry is stored in a specific page
     * and conversion from page virtual address to page table index is easy
     */
    page_vaddr = vaddr & PAGE_FRAME;
    index = (page_vaddr - (pt->base_vaddr & PAGE_FRAME)) / PAGE_SIZE;

    /* Boundary check for computed index */
    KASSERT(index < pt->num_pages);

    return index;
}


/**
 * @brief Creates and initializes a new page table for a segment.
 *
 * The function:
 * 1. Allocates a pt_t structure and its page_buffer.
 * 2. Sets num_pages and base_vaddr.
 * 3. Initializes all page_buffer entries to PT_EMPTY_ENTRY.
 *
 * The resulting table is ready to track resident or swapped pages.
 *
 * @param num_pages   Number of pages in the segment.
 * @param base_address Base virtual address of the segment.
 *
 * @return Pointer to the new page table, or NULL on allocation failure.
 */
pt_t *pt_create(unsigned long num_pages, vaddr_t base_address) {

    unsigned long i;
    pt_t *page_table;
    paddr_t *page_buffer;

    // Page table allocation
     
    page_table = (pt_t *)kmalloc(sizeof(pt_t));

    if (page_table == NULL) {
        return (pt_t *)NULL;
    }

    page_table->num_pages = num_pages;
    page_table->base_vaddr = base_address;
    
    //Page buffer allocation

    page_buffer = (paddr_t *)kmalloc(sizeof(paddr_t) * num_pages);

    if (page_buffer == NULL) {
        return (pt_t *)NULL;
    }

    page_table->page_buffer = page_buffer;

    /*
     * Buffer initialization to empty entries
     */
    for(i = 0; i < page_table->num_pages; i++) {
        page_table->page_buffer[i] = PT_EMPTY_ENTRY;
    }
    
    return page_table;
}
/**
 * @brief Creates a copy of an existing page table.
    *
 * The function performs the following operations:
 * 1. Validates the input parameters @p src and @p dest.
 * 2. Allocates and initializes an empty page table via pt_create().
 * 3. Copies all entries of the source page table into the newly created
 *    one through pt_page_buffer_copy().
 * 4. Assigns the resulting page table to @p dest.
 *
 *
 * @param src Pointer to the source page table.
 * @param dest Output parameter set to the newly created page table.
 *
 * @return 0 on success, or ENOMEM if allocation fails.
 */
int pt_copy(pt_t *src, pt_t **dest){

    pt_t *new_page_table;

    KASSERT(src != NULL);
    KASSERT(dest != NULL);

    /*
     * New page table creation and initialization to empty
     */
    new_page_table = pt_create(src->num_pages, src->base_vaddr);

    if (new_page_table == NULL) {
        return ENOMEM;
    }

    /*
     * Page table copy to destination
     */
    new_page_table->num_pages = src->num_pages;
    new_page_table->base_vaddr = src->base_vaddr;
    pt_page_buffer_copy(new_page_table, src);

    *dest = new_page_table;

    return 0;
}

/**
 * @brief Retrieves the physical address of a page from a virtual address.
 *
 * Returns special constants depending on the page state:
 * - PT_EMPTY_ENTRY: if the virtual address corresponds to a page neither
 *   stored in memory nor swapped out.
 * - PT_SWAPPED_ENTRY: if the virtual address corresponds to a page that
 *   is currently swapped out.
 * - Otherwise, returns the physical address of the resident page.
 *
 * @param pt Pointer to the page table containing the page.
 * @param vaddr Virtual address of the page to query.
 *
 * @return Physical address of the page, or PT_EMPTY_ENTRY / PT_SWAPPED_ENTRY.
 */
paddr_t pt_get_entry(pt_t *pt, vaddr_t vaddr) {

    unsigned long index;
    paddr_t page_paddr;

    KASSERT(pt != NULL);
    KASSERT(pt->page_buffer != NULL);

    index = pt_get_entry_index(pt, vaddr);

    /*
     * Entry is not already populated
     */
    if (pt->page_buffer[index] == PT_EMPTY_ENTRY) {
        page_paddr = PT_EMPTY_ENTRY;
    }
    /*
     * Entry has been already populated, but its page is currently swapped
     */
    else if ((pt->page_buffer[index] & PT_SWAPPED_MASK) == PT_SWAPPED_ENTRY) {
        page_paddr = PT_SWAPPED_ENTRY;
    }
    /*
     * Entry has been already populated, and its page is currently in memory
     */
    else {
        page_paddr = pt->page_buffer[index];
    }

    return page_paddr;
}

/**
 * @brief Inserts a physical address into the page table entry corresponding to a virtual address.
 *
 * The physical address must be precomputed and provided by the caller.
 * The function ensures that the entry is either empty or marked as swapped
 * before inserting the new physical address.
 *
 * @param pt Pointer to the page table to update.
 * @param vaddr Virtual address whose entry will be updated.
 * @param paddr Physical address to insert into the page table.
 */
void pt_add_entry(pt_t *pt, vaddr_t vaddr, paddr_t paddr) {

    unsigned long index;

    KASSERT(pt != NULL);
    KASSERT(pt->page_buffer != NULL);

    index = pt_get_entry_index(pt, vaddr);

    /*
     * Content check: entry cannot be already populated with physical page in memory
     */
    KASSERT(pt->page_buffer[index] == PT_EMPTY_ENTRY || (pt->page_buffer[index] & PT_SWAPPED_MASK) == PT_SWAPPED_ENTRY);

    pt->page_buffer[index] = paddr;
}

/**
 * @brief Clears all resources associated with a page table.
 *
 * This function frees all memory and swapfile space linked to the page table.
 * For each entry in the page_buffer:
 * - Swapped pages: releases the corresponding swapfile space using swap_free().
 * - Resident pages: frees the physical memory frame using free_user_page().
 * - Empty entries: no action is performed.
 *
 * Typically called by seg_destroy() when an address space is destroyed.
 *
 * @param pt Pointer to the page table to clear.
 */
void pt_clear_content(pt_t *pt) {

    unsigned long i;

    KASSERT(pt != NULL);

    for(i = 0; i < pt->num_pages; i++) {
        /*
         * Swapped page: cleared from swapfile
         */
        if((pt->page_buffer[i] & PT_SWAPPED_MASK) == PT_SWAPPED_ENTRY) {
            swap_free(pt->page_buffer[i] & (~PT_SWAPPED_MASK));
        }
        /*
         * Page stored in memory: memory is freed
         */
        else if(pt->page_buffer[i] != PT_EMPTY_ENTRY) {
            free_user_page(pt->page_buffer[i]);
        }
    }
}

/**
 * @brief Marks a page in the page table as swapped out.
 *
 * This function updates the page table entry corresponding to the given
 * virtual address to indicate that the page has been written to the swapfile.
 * 
 * Steps performed:
 * 1. Computes the page table index for vaddr using pt_get_entry_index().
 * 2. Checks that the page is currently resident in memory:
 *    - entry is not PT_EMPTY_ENTRY
 *    - entry is not already marked as PT_SWAPPED_ENTRY
 * 3. Stores the swapfile offset in the entry combined with PT_SWAPPED_MASK.
 *
 * This allows the system to later swap the page back into memory when needed.
 * Typically called by seg_swap_out().
 *
 * @param pt Pointer to the page table.
 * @param swapfile_offset Offset in the swapfile where the page is stored.
 * @param vaddr Virtual address of the page to mark as swapped out.
 */
void pt_swap_out(pt_t *pt, off_t swapfile_offset, vaddr_t vaddr) {

    unsigned long index;
    
    KASSERT(pt != NULL);
    KASSERT(pt->page_buffer != NULL);

    index = pt_get_entry_index(pt, vaddr);

    /*
     * Content check: entry to swap out must be already populated
     * and with its page stored in memory
     */
    KASSERT(pt->page_buffer[index] != PT_EMPTY_ENTRY);
    KASSERT((pt->page_buffer[index] & PT_SWAPPED_MASK) != PT_SWAPPED_ENTRY);

    pt->page_buffer[index] = swapfile_offset | PT_SWAPPED_MASK;
}

/**
 * @brief Marks a previously swapped-out page as resident in memory.
 *
 * This function updates the page table entry for the given virtual address
 * with the provided physical address, effectively reversing pt_swap_out().
 * It is implemented as a simple wrapper around pt_add_entry().
 *
 * Typically called by seg_swap_in().
 *
 * @param pt Pointer to the page table.
 * @param vaddr Virtual address of the page being swapped in.
 * @param paddr Physical address where the page is now resident.
 */
void pt_swap_in(pt_t *pt, vaddr_t vaddr, paddr_t paddr) {
    pt_add_entry(pt, vaddr, paddr);
}

/**
 * @brief Retrieves the swapfile offset for a page marked as swapped out.
 *
 * This function computes the page table index for the given virtual address,
 * verifies that the page is currently swapped out, and extracts the offset
 * in the swapfile by masking out PT_SWAPPED_MASK.
 *
 * It is typically used during swap-in operations and called by seg_swap_in()
 * to determine from where in the swapfile to load the page.
 *
 * @param pt Pointer to the page table.
 * @param vaddr Virtual address of the swapped page.
 *
 * @return Offset in the swapfile corresponding to the page.
 */
off_t pt_get_swap_offset(pt_t *pt, vaddr_t vaddr) {

    unsigned long index;
    off_t swapfile_offset;

    KASSERT(pt != NULL);
    KASSERT(pt->page_buffer != NULL);

    index = pt_get_entry_index(pt, vaddr);

    /*
     * Content check: entry must correspond to a swapped page
     */
    KASSERT((pt->page_buffer[index] & PT_SWAPPED_MASK) == PT_SWAPPED_ENTRY);

    swapfile_offset = pt->page_buffer[index] & (~PT_SWAPPED_MASK);

    return swapfile_offset;
}

/**
 * @brief Releases all memory resources held by a page table.
 *
 * This function frees the memory allocated for the page table structure
 * as well as its internal page_buffer using kfree(). It is typically
 * called during address space destruction and invoked by seg_destroy().
 *
 * @param pt Pointer to the page table to destroy.
 */
void pt_destroy(pt_t *pt) {

    KASSERT(pt != NULL);
    KASSERT(pt->page_buffer != NULL);

    kfree(pt->page_buffer);
    kfree(pt);
}