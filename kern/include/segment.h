/**
 * Authors: Gabriele Raffaele - 2025
 * Segments handling, used to distinguish among code, data, stack
 */

#ifndef _SEGMENT_H_
#define _SEGMENT_H_

#include <types.h>
#include <pt.h>

/* More options should be defined to cover all possible cases, but here these are sufficient */
typedef enum {
    PAGE_RONLY,     /* 0: read-only */
    PAGE_RW,        /* 1: read-write */
    PAGE_EXE,       /* 2: executable */
    PAGE_STACK      /* 3: stack */
} seg_permissions_t;

/**
 * Data structure description
 * 
 * permissions: segment permissions, as defined by seg_permissions_t
 * seg_size_bytes: dimension (in bytes) of the segment in the corresponding ELF file
 * file_offset: offset (in bytes) of the segment (as its starting point) in the corresponding ELF file
 * base_vaddr: starting virtual address of the segment in the corresponding ELF file
 * num_pages: number of pages needed to store all the content of the segment (there could be internal fragmentation)
 * seg_size_words: length (in number of words) of the segment in the corresponding ELF file
 * elf_vnode: pointer to the vnode of the corresponding ELF file
 * page_table: pointer to the page table of the segment
 */
typedef struct  {
    seg_permissions_t permissions;
    size_t seg_size_bytes;
    off_t file_offset;
    vaddr_t base_vaddr;
    size_t num_pages;
    size_t seg_size_words;
    struct vnode *elf_vnode;
    pt_t *page_table;
} ps_t;


 /**
 * @brief Creates a new segment.
 */
ps_t *seg_create(void);
/**
 * @brief Defines the fields of a segment using parameters from the caller.
 */
int seg_define(ps_t *proc_seg, size_t seg_size_bytes, off_t file_offset, vaddr_t base_vaddr,
                size_t num_pages, size_t seg_size_words, struct vnode *elf_vnode, char read, char write, char execute);
/**
 * @brief Defines a stack segment and allocates its page table.
 */
int seg_define_stack(ps_t *proc_seg, vaddr_t base_vaddr, size_t num_pages);
/**
 * @brief Allocates and initializes the page table for a segment.
 */
int seg_prepare(ps_t *proc_seg);
/**
 * @brief Performs a deep copy of a segment into a destination segment.
 */
int seg_copy(ps_t *src, ps_t **dest);
/**
 * @brief Retrieves the physical address of a memory page for a given virtual address.
 */
paddr_t seg_get_paddr(ps_t *proc_seg, vaddr_t vaddr);
/**
 * @brief Adds a virtual-to-physical address mapping to a segment's page table.
 */
void seg_add_pt_entry(ps_t *proc_seg, vaddr_t vaddr, paddr_t paddr);
/**
 * @brief Dynamically loads a page from the executable into memory.
 */
int seg_load_page(ps_t *proc_seg, vaddr_t vaddr, paddr_t paddr);
/**
 * @brief Marks a page of a segment as swapped out.
 */
void seg_swap_out(ps_t *proc_seg, off_t swapfile_offset, vaddr_t vaddr);
/**
 * @brief Performs a swap-in operation for a page marked as swapped out.
 */
void seg_swap_in(ps_t *proc_seg, vaddr_t vaddr, paddr_t paddr);
/**
 * @brief Destroys the given segment, freeing all associated resources.
 */
void seg_destroy(ps_t *proc_seg);

#endif  /* _SEGMENT_H_ */