/**
 * Authors: Gabriele Raffaele, Alessia Cancemi - 2025
 * TLB high-level handling, including replacement policy
 */

#include <types.h>
#include <lib.h>
#include <vm.h>
#include <mips/tlb.h>
#include <vm_tlb.h>

/**
 * Index of current victim, to be replaced in TLB
 */
static unsigned int current_victim;

/**
 * @brief Implements round-robin replacement policy for the TLB.
 *
 * Returns the index of the current TLB victim entry, which will be
 * overwritten on a TLB miss. After returning the index, the function
 * updates the current victim pointer by incrementing it modulo NUM_TLB,
 * cycling through all TLB entries.
 *
 * @return Index of the TLB entry selected as victim.
 */
static unsigned int vm_tlb_get_victim_round_robin() {

    unsigned int victim;

    victim = current_victim;
    current_victim = (current_victim + 1) % NUM_TLB;

    return victim;
}

/**
 * @brief Invalidates all entries in the TLB.
 *
 * This function iterates over the entire TLB and writes invalid entries
 * using predefined masks from mips/tlb.h. It ensures that no stale
 * virtual-to-physical mappings remain from previous address spaces.
 *
 * Typically called by as_activate at process start and during context switches.
 */
void vm_tlb_invalidate_entries() {
    unsigned long i;

    for(i = 0; i < NUM_TLB; i++) {
        tlb_write(TLBHI_INVALID(i), TLBLO_INVALID(), i);
    }
}

/**
 * @brief Resets the current victim index used by the TLB round-robin replacement algorithm.
 *
 * This function sets the victim pointer to 0, initializing the TLB replacement
 * policy at system bootstrap.
 *
 * Typically called by vm_bootstrap() during OS initialization.
 */
void vm_tlb_reset_current_victim() {
    current_victim = 0;
}

/**
 * @brief Reads the content of the current TLB victim entry.
 *
 * This function retrieves the TLB entry at the index indicated by the
 * current victim pointer using tlb_read, and combines the high and low
 * parts into a single 64-bit value.
 *
 * It is used primarily for statistical checks to determine whether the
 * current victim entry is valid after a TLB miss.
 *
 * @return 64-bit value representing the content of the victim TLB entry.
 */
uint64_t vm_tlb_peek_victim() {
    uint64_t victim_content = 0;
    uint32_t entry_hi, entry_lo;

    tlb_read(&entry_hi, &entry_lo, current_victim);

    victim_content = (victim_content | entry_hi) << 32;
    victim_content |= entry_lo;

    return victim_content;
}

/**
 * @brief Writes a virtual-to-physical mapping into the TLB.
 *
 * This function writes the (vaddr, paddr) pair into the TLB entry selected
 * by the current victim, using the round-robin replacement policy implemented
 * by vm_tlb_get_victim_round_robin(). If the page is writable (dirty = 1),
 * the TLB entry's dirty bit is set to indicate write permission in OS/161.
 *
 * Typically invoked after a TLB miss when no other errors occur.
 *
 * @param vaddr Virtual address to map.
 * @param paddr Physical address corresponding to vaddr.
 * @param dirty Non-zero if the page is writable; zero otherwise.
 */
void vm_tlb_write(vaddr_t vaddr, paddr_t paddr, unsigned char dirty) {

    uint32_t entry_hi, entry_lo;
    unsigned int index;

    entry_hi = vaddr & PAGE_FRAME;
    entry_lo = paddr | TLBLO_VALID;

    /* Marks entry as writable: in os161, if dirty bit is set means that the page is writable */
    if (dirty) {
        entry_lo |= TLBLO_DIRTY;
    }

    index = vm_tlb_get_victim_round_robin();

    tlb_write(entry_hi, entry_lo, index);
}

/** 
 * @brief Handles TLB shootdown requests, which are not used in this implementation.
 */
void vm_tlbshootdown(const struct tlbshootdown *ts)
{
    (void)ts;
}
