/*
 * Author: Gabriele Raffaele - 2025
 * Page table handling 
 */

#ifndef _PT_H_
#define _PT_H_

#include <types.h>

/* Physical 0 is not valid -> Used to mark empty entry */
#define PT_EMPTY_ENTRY      0

/* 
 *  Physical 1 is not valid -> Used to mark (as LSB) swapped entry
 *  The mask is used to get last bit, or higher ones (if negated)
 *  which contain the offset of the page in the swapfile
 */
#define PT_SWAPPED_ENTRY    1
#define PT_SWAPPED_MASK     0x00000001

/**
 * Data structure description
 * 
 * num_pages: number of pages of the page table
 * base_vaddr: starting virtual address of the page table
 * page_buffer: page entries of the page table, as starting physical address 
 */
typedef struct {
    unsigned long num_pages;
    vaddr_t base_vaddr;
    paddr_t *page_buffer;
} pt_t;


/**
 * @brief Creates and initializes a new page table for a segment.
 */
pt_t *pt_create(unsigned long num_pages, vaddr_t base_address);
/**
 * @brief Creates a copy of an existing page table.
 */
int pt_copy(pt_t *src, pt_t **dest);
/**
 * @brief Retrieves the physical address of a page from a virtual address.
 */
paddr_t pt_get_entry(pt_t *pt, vaddr_t vaddr);
/**
 * @brief Inserts a physical address into the page table entry corresponding to a virtual address.
 */
void pt_add_entry(pt_t *pt, vaddr_t vaddr, paddr_t paddr);
/**
 * @brief Clears all resources associated with a page table.
 */
void pt_clear_content(pt_t *pt);
/**
 * @brief Marks a page in the page table as swapped out.
 */
void pt_swap_out(pt_t *pt, off_t swapfile_offset, vaddr_t vaddr);
/**
 * @brief Marks a previously swapped-out page as resident in memory.
 */
void pt_swap_in(pt_t *pt, vaddr_t vaddr, paddr_t paddr);
/**
 * @brief Retrieves the swapfile offset for a page marked as swapped out.
 */
off_t pt_get_swap_offset(pt_t *pt, vaddr_t vaddr);
/**
 * @brief Releases all memory resources held by a page table.
 */
void pt_destroy(pt_t *pt);

#endif  /* _PT_H_ */