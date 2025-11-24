/**
 * Authors: Gabriele Raffaele - 2025
 * TLB high-level handling, including replacement policy
 */

#ifndef _VM_TLB_H
#define _VM_TLB_H

#include <types.h>


/**
 * @brief Invalidates all entries in the TLB.
 */
void vm_tlb_invalidate_entries(void);
/**
 * @brief Resets the current victim index used by the TLB round-robin replacement algorithm.
*/
void vm_tlb_reset_current_victim(void);
/**
 * @brief Reads the content of the current TLB victim entry.
 */
uint64_t vm_tlb_peek_victim(void);
/**
 * @brief Writes a virtual-to-physical mapping into the TLB.
 */
void vm_tlb_write(vaddr_t vaddr, paddr_t paddr, unsigned char dirty);

#endif  /* _VM_TLB_H */