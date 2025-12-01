/**
 * Authors: Giuseppe Vacante - 2025
 * Coremap handling, used to track freed frames
 */

#include <types.h>
#include <kern/errno.h>
#include <spinlock.h>
#include <current.h>
#include <cpu.h>
#include <proc.h>
#include <addrspace.h>
#include <pagevm.h>
#include <coremap.h>
#include <swapfile.h>

/**
 * Implementation of the coremap used to coordinate physical memory pages.
 * Oversees operations for allocating and reclaiming pages,
 * including support for kernel and user page types.
 */


/** Spinlocks for synchronization (busy waiting) */
static struct spinlock coremap_lock = SPINLOCK_INITIALIZER;   /** Lock for coremap operations */
static struct spinlock stealmem_lock = SPINLOCK_INITIALIZER; /** Lock for stealmem operations */
static struct spinlock page_replacement_lock = SPINLOCK_INITIALIZER; /** Lock for page replacement */

/** Coremap structure and related variables */
static struct coremap_entry *coremap = NULL; /** Coremap array to track pages */
static int total_ram_frames = 0; /** Total number of RAM frames */
static bool is_coremap_initialized = false; /** Flag to check if coremap is initialized */

/** Linked list variables for page replacement strategy */
static unsigned long invalid_reference = 0; /** Indicates an invalid reference */
static unsigned long last_allocated_page = 0; /** Refers to the last allocated page */
static unsigned long current_victim_page = 0; /** Refers to the current page selected for replacement */

/**
 * @brief Check whether the coremap has been initialized.
 *
 * Reads the internal flag that indicates whether the coremap is active.
 * The function acquires the coremap lock briefly to access the shared flag.
 *
 * @return true if the coremap is initialized and active, false otherwise.
 */
static bool is_coremap_active() {
    bool active;
    spinlock_acquire(&coremap_lock);
    active = is_coremap_initialized;
    spinlock_release(&coremap_lock);
    return active;
}


/**
 * @brief Find and allocate a contiguous block of freed frames.
 *
 * Scans the coremap for a contiguous run of `npages` entries currently
 * marked as free and marks them as busy with the specified `entry_type`.
 * For user pages the function also records the address space and virtual
 * address information in each entry.
 *
 * @param npages     Number of contiguous pages requested.
 * @param entry_type Type to write into the coremap entries (COREMAP_BUSY_USER or COREMAP_BUSY_KERNEL).
 * @param as         Address space owning the pages (used for user allocations), or NULL for kernel.
 * @param vaddr      Virtual address to associate with the allocated pages (page-aligned).
 *
 * @return Physical address of the first allocated page on success, 0 if no suitable block was found.
 *         Note: the implementation may return error codes in some invalid-parameter cases.
 */
static paddr_t allocate_free_pages(unsigned long npages,
                                   unsigned char entry_type,
                                   addrspace_t *as,
                                   vaddr_t vaddr) {
    paddr_t address;
    long i, first_free_page, found_block_start;
    long pages_needed = (long)npages;

    if (!is_coremap_active()) {
        return 0;
    }

    spinlock_acquire(&coremap_lock);
    for (i = 0, first_free_page = found_block_start = -1; i < total_ram_frames; i++) {
        if (coremap[i].entry_type == COREMAP_FREED) {
            if (i == 0 || coremap[i - 1].entry_type != COREMAP_FREED) {
                first_free_page = i; /* Start of a new free block */
            }
            if (i - first_free_page + 1 >= pages_needed) {
                found_block_start = first_free_page;
                break;
            }
        }
    }

    if (found_block_start >= 0) {
        /* Allocation of the block of pages */
        for (i = found_block_start; i < found_block_start + pages_needed; i++) {
            coremap[i].entry_type = entry_type;
            
            if (entry_type == COREMAP_BUSY_USER) {
                coremap[i].address_space = as;
                coremap[i].virtual_address = vaddr;
            } else if (entry_type == COREMAP_BUSY_KERNEL){
                coremap[i].address_space = NULL;
                coremap[i].virtual_address = 0;
            } else {
                return EINVAL;
            }
        }
        coremap[found_block_start].allocation_size = npages; // When the page is not reserved for kernel operations, there is no need to store the allocation size since only kernel requests involve multiple adjacent pages.

        address = (paddr_t)found_block_start * PAGE_SIZE;
    } else {
        address = 0;
    }

    spinlock_release(&coremap_lock);
    return address;
}

/**
 * @brief Allocate contiguous pages for kernel use.
 *
 * Attempts to allocate `npages` from free coremap-managed pages. If no suitable
 * free block is found, the function falls back to `ram_stealmem()` while holding
 * the stealmem lock. When pages are successfully obtained, the coremap entries
 * are updated to reflect a kernel allocation.
 *
 * @param npages Number of contiguous pages to allocate.
 * @return Physical address of the first allocated page on success, 0 on failure.
 */
static paddr_t allocate_kernel_pages(unsigned long npages) {
    paddr_t address;
    unsigned long i;

    /* Try to allocate from freed pages managed by coremap */
    address = allocate_free_pages(npages, COREMAP_BUSY_KERNEL, NULL, 0);
    if (address == 0) {
        /* if there are no free pages available, call stealmem */
        spinlock_acquire(&stealmem_lock);
        address = ram_stealmem(npages);
        spinlock_release(&stealmem_lock);
    }

    /* Updating coremap to track the newly obtained pages */
    if (address != 0 && is_coremap_active()) {
        spinlock_acquire(&coremap_lock);
        for (i = 0; i < npages; i++) {
            int page_index = (address / PAGE_SIZE) + i;
            coremap[page_index].entry_type = COREMAP_BUSY_KERNEL;
        }
        coremap[address / PAGE_SIZE].allocation_size = npages;
        spinlock_release(&coremap_lock);
    }

    return address;
}

/**
 * @brief Free a contiguous block of physical pages.
 *
 * Marks `npages` entries starting at `address` as free in the coremap and clears
 * their metadata (virtual address and address space). The function assumes the
 * address argument is page-aligned.
 *
 * @param address Physical address of the first page to free (must be page-aligned).
 * @param npages  Number of pages to free.
 * @return 1 on success, 0 if the coremap is not active or the operation is not performed.
 */
static int free_pages(paddr_t address, unsigned long npages) {
    long i, first_page, pages_to_free = (long)npages;

    if (!is_coremap_active()) {
        return 0;
    }
    first_page = address / PAGE_SIZE;
    KASSERT(total_ram_frames > first_page);

    spinlock_acquire(&coremap_lock);
    for (i = first_page; i < first_page + pages_to_free; i++) {
        coremap[i].entry_type = COREMAP_FREED;
        coremap[i].virtual_address = 0;
        coremap[i].address_space = NULL;
    }
    coremap[first_page].allocation_size = 0;
    spinlock_release(&coremap_lock);

    return 1;
}

/**
 * @brief Allocate a single page for a user address space, performing replacement if needed.
 *
 * Tries to obtain a free frame for the page associated with `associated_vaddr`.
 * If no free frame is available the function selects a victim page according to
 * the FIFO replacement policy, writes it to swap (via swap_out), and updates
 * the coremap and related structures to reuse the frame.
 *
 * The function interacts with address-space segments (via as_find_segment_coarse)
 * and calls seg_swap_out to let the owning segment persist the victim page.
 *
 * @param associated_vaddr Page-aligned virtual address that will be mapped to the allocated frame.
 * @return Physical address of the allocated (or reclaimed) frame on success, 0 on failure.
 */
static paddr_t allocate_user_page(vaddr_t associated_vaddr) {
    addrspace_t *current_as;  // Pointer to the current address space of the process
    ps_t *victim_ps;
    paddr_t address;  // Physical address of the page to allocate
    unsigned long last_allocated_temp, current_victim_temp, new_victim;
    off_t swapfile_offset;  // Offset in the swap-file where the page will be swapped out
    int result;  // Result of the swap-out operation

    // Retrieve the current address space of the process
    current_as = proc_getas();
    KASSERT(current_as != NULL);  // Ensure the address space is correctly initialized
    KASSERT((associated_vaddr & PAGE_FRAME) == associated_vaddr);  // Ensuring that virtual address is page-aligned

    // Try to allocate a free page from the coremap
    address = allocate_free_pages(1, COREMAP_BUSY_USER, current_as, associated_vaddr);
    if (address == 0) {
        // if there are no free pages available, call stealmem
        spinlock_acquire(&stealmem_lock);  
        address = ram_stealmem(1);  // Requesting a page from the system
        spinlock_release(&stealmem_lock);  
    }

    // Updating the coremap state if active
    if (is_coremap_active()) {
        spinlock_acquire(&page_replacement_lock);  
        last_allocated_temp = last_allocated_page;  // Saving the index of the last allocated page
        current_victim_temp = current_victim_page;  // Saving the index of the current victim page
        spinlock_release(&page_replacement_lock);  

        if (address != 0) {
            long page_index = address / PAGE_SIZE;  // Compute the index of the page in the coremap
            KASSERT(total_ram_frames > page_index);  // Ensure the page index is within valid range

            /* Update coremap entry for the newly allocated user page:
             * - mark frame busy for user
             * - record allocation size, owning address space and virtual address
             * - will be linked into the FIFO allocation list below
             */
            spinlock_acquire(&coremap_lock);  // Acquiring lock for coremap operations
            coremap[page_index].entry_type = COREMAP_BUSY_USER;  
            coremap[page_index].allocation_size = 1;  
            coremap[page_index].address_space = current_as;  
            coremap[page_index].virtual_address = associated_vaddr;  

            // Updating the linked list of allocated pages
            if (last_allocated_temp != invalid_reference) {
                // in case of existing allocated pages, link the new page at the end
                coremap[last_allocated_temp].next_allocated = page_index;  // Link the last allocated page to the new page
                coremap[page_index].previous_allocated = last_allocated_temp;  // Set the new page's previous link
                coremap[page_index].next_allocated = invalid_reference;  // No next page
            } else {
                // in case of first allocated page, set both links to invalid_reference
                coremap[page_index].previous_allocated = invalid_reference; 
                coremap[page_index].next_allocated = invalid_reference; 
            }

            spinlock_release(&coremap_lock);  

            // Update page replacement tracking
            spinlock_acquire(&page_replacement_lock);  
            if (current_victim_temp == invalid_reference) {
                // If there were no previous allocated pages, set the current victim to the newly allocated page
                current_victim_page = page_index;
            }
            last_allocated_page = page_index;  // Update the last allocated page to be the newly allocated page
            spinlock_release(&page_replacement_lock);  
        } 
        else {
            // SWAP OUT OPERATION
            // No free page could be allocated, need to swap out a victim page
            address = (paddr_t)current_victim_temp * PAGE_SIZE;  // Physical address of the victim page
            result = swap_out(address, &swapfile_offset);  // Swap out the victim page to the swap file

            if (result) {
                panic("Failed to swap out a page to file");  
            }

            // Acquire coremap lock to update the victim page entry
            spinlock_acquire(&coremap_lock);

            /*Locate the segment within the address space that matches the page selected for swapping.
            * `coremap[current_victim_temp].address_space` identifies the address space owning the page.
            * `coremap[current_victim_temp].virtual_address` specifies the page’s virtual address.
            *
            * The coarse-grained lookup is used because a segment’s base virtual address may not be aligned to page boundaries.
            * Since the virtual address stored in the coremap is page-aligned, it might be lower than the actual segment base,
            * potentially causing mismatches.
            *
            * This approach aligns all virtual addresses to page boundaries before comparison, allowing it to function correctly
            * where the fine-grained method would fail.
            * However, it is less strict: the alignment step may cause some virtual addresses that do not truly belong to a segment
            * to be treated as part of it. Therefore, correctness relies on the caller using it appropriately.
            */
            victim_ps = as_find_segment_coarse(coremap[current_victim_temp].address_space, coremap[current_victim_temp].virtual_address);

            /* Verify that the segment pointer `victim_ps` is valid. A NULL value means the lookup failed, likely because the
             virtual address does not correspond to any segment in the target address space.*/

            KASSERT(victim_ps != NULL);

            // Execute the swap-out procedure for the located segment.
            // The `seg_swap_out` routine stores the page into the swap file at the specified `swapfile_offset`,
            // using the page’s virtual address (`coremap[current_victim_temp].virtual_address`) as reference.
            // This is the point where the page’s contents are transferred from physical memory to the swap file.

            seg_swap_out(victim_ps, swapfile_offset, coremap[current_victim_temp].virtual_address); 


            KASSERT(coremap[current_victim_temp].entry_type == COREMAP_BUSY_USER);  // Ensure the victim page is marked as busy for user
            KASSERT(coremap[current_victim_temp].allocation_size == 1);  // Ensure the victim page size is 1

            //  Update the coremap entry for the reclaimed page:
            coremap[current_victim_temp].virtual_address = associated_vaddr;  
            coremap[current_victim_temp].address_space = current_as;  
            new_victim = coremap[current_victim_temp].next_allocated;  // Get the next victim page in the allocation list

            // Update the linked list to remove the victim page and link the newly allocated page
            coremap[last_allocated_temp].next_allocated = current_victim_temp;  // Link the last allocated page to the victim page
            coremap[current_victim_temp].next_allocated = invalid_reference;  // No next page
            coremap[current_victim_temp].previous_allocated = last_allocated_temp;  // Set the victim page's previous link

            spinlock_release(&coremap_lock);  

            // Update page replacement tracking
            spinlock_acquire(&page_replacement_lock);  
            KASSERT(new_victim != invalid_reference);  // Ensure there is a new victim page available
            last_allocated_page = current_victim_temp;  // Update the last allocated page to be the victim page
            current_victim_page = new_victim;  // Update the current victim page to be the next in the list
            spinlock_release(&page_replacement_lock);  
        }
    }
    return address;  // Return the physical address of the allocated or reclaimed page
}

/**
 * @brief Free a single user page and update replacement bookkeeping.
 *
 * Removes the page corresponding to `paddr` from the allocation queue (FIFO),
 * clears its links, and marks the coremap entry as free. The function also
 * updates the replacement cursors (`current_victim_page` and `last_allocated_page`)
 * under appropriate locks.
 *
 * @param paddr Physical address of the user page to free (must be page-aligned).
 */
static void free_page_user(paddr_t paddr) {
    long last_allocated_new, current_victim_new;  // Temporary variables to hold updated page references

    if (is_coremap_active()) {
        long page_index = paddr / PAGE_SIZE;  // Compute the index of the page in the coremap
        KASSERT(total_ram_frames > page_index);  // Ensure the page index is within valid range
        KASSERT(coremap[page_index].allocation_size == 1);  // Ensure the page size is 1

        // Save the current state of the page replacement cursors
        spinlock_acquire(&page_replacement_lock);  
        last_allocated_new = last_allocated_page;  // Save the index of the last allocated page
        current_victim_new = current_victim_page;  // Save the index of the current victim page
        spinlock_release(&page_replacement_lock);  

        // Update the linked list to remove the page being freed
        spinlock_acquire(&coremap_lock);  
        if (coremap[page_index].previous_allocated == invalid_reference) {
            // The page is the first in the allocation queue
            if (coremap[page_index].next_allocated == invalid_reference) {
                // The page is the only one in the allocation queue
                current_victim_new = invalid_reference;  // No more victim pages
                last_allocated_new = invalid_reference;  // No more allocated pages
            } else {
                // Update the allocation queue to remove the page
                KASSERT(page_index == current_victim_new);  // The page being freed is the current victim page
                coremap[coremap[page_index].next_allocated].previous_allocated = invalid_reference;  // Update the next page's previous link
                current_victim_new = coremap[page_index].next_allocated;  // Set the new current victim page
            }
        } else {
            if (coremap[page_index].next_allocated == invalid_reference) {
                // The page is the last in the allocation queue
                KASSERT(page_index == last_allocated_new);  // The page being freed is the last allocated page
                coremap[coremap[page_index].previous_allocated].next_allocated = invalid_reference;  // Update the previous page's next link
                last_allocated_new = coremap[page_index].previous_allocated;  // Set the new last allocated page
            } else {
                // The page is in the middle of the allocation queue
                coremap[coremap[page_index].next_allocated].previous_allocated = coremap[page_index].previous_allocated;  // Update the next page's previous link
                coremap[coremap[page_index].previous_allocated].next_allocated = coremap[page_index].next_allocated; // Update the previous page's next link
            }
        }

        // Clear the page's links
        coremap[page_index].next_allocated = invalid_reference;  // No next links in the queue
        coremap[page_index].previous_allocated = invalid_reference;  //  No previous links in the queue
        spinlock_release(&coremap_lock);  

        // Mark the page as free in the coremap
        free_pages(paddr, 1);  

        // Update the page replacement cursors
        spinlock_acquire(&page_replacement_lock); 
        current_victim_page = current_victim_new;  // Update the current victim page
        last_allocated_page = last_allocated_new;  // Update the last allocated page
        spinlock_release(&page_replacement_lock);  
    }
}

/**
 * @brief Initialize the coremap and related replacement structures.
 *
 * Allocates internal memory for the coremap array based on the amount of
 * physical RAM, initializes each entry as untracked, and sets up the
 * replacement list sentinels (invalid_reference, last_allocated_page,
 * current_victim_page). Marks the coremap as active.
 *
 * This function is intended to be called at bootstrap (e.g. from pagevm).
 */
void coremap_init(void) {
    int i;

    // Determine the total number of RAM frames
    total_ram_frames = ((int)ram_getsize()) / PAGE_SIZE;

    // Allocate memory for the coremap array
    coremap = kmalloc(sizeof(struct coremap_entry) * total_ram_frames);
    if (coremap == NULL) {
        panic("Failed to allocate memory for coremap");
    }

    // Initialize each coremap entry
    for (i = 0; i < total_ram_frames; i++) {
        coremap[i].entry_type = COREMAP_UNTRACKED; // Entry type as untracked initially
        coremap[i].virtual_address = 0;
        coremap[i].address_space = NULL;
        coremap[i].allocation_size = 0;
        coremap[i].next_allocated = invalid_reference;
        coremap[i].previous_allocated = invalid_reference;
    }

    // Initialize linked list variables 
    invalid_reference = total_ram_frames;
    last_allocated_page = invalid_reference;
    current_victim_page = invalid_reference;

    // Set coremap as initialized
    spinlock_acquire(&coremap_lock);
    is_coremap_initialized = true;
    spinlock_release(&coremap_lock);
}

/**
 * @brief Shutdown the coremap and free allocated resources.
 *
 * Marks the coremap as inactive and releases the memory allocated for the
 * coremap array. Callers must ensure there are no concurrent coremap
 * operations in progress when invoking this function.
 */
void coremap_shutdown(void) {
    spinlock_acquire(&coremap_lock);
    is_coremap_initialized = 0;
    spinlock_release(&coremap_lock);

    // Free the handler (i.e. the array coremap)
    kfree(coremap);
}


/**
 * @brief Kernel-facing wrapper to allocate `npages` kernel pages.
 *
 * Ensures the caller is in a context where sleeping is allowed (pagevm_can_sleep),
 * calls the internal allocator to obtain physical pages and converts the
 * returned physical address to a kernel virtual address (KSEG0).
 *
 * @param npages Number of contiguous pages requested.
 * @return Kernel virtual address of the first page on success, 0 on failure.
 */
vaddr_t alloc_kpages(unsigned npages) {
    paddr_t physical_address;

    /*
    * Assert that the current context allows sleeping:
    * - Verifies that the CPU is not holding any spinlock, so entering a blocking state is safe.
    * - Ensures the thread is not executing inside an interrupt handler, confirming the context is valid for sleep operations.
    */
    pagevm_can_sleep(); 

    physical_address = allocate_kernel_pages(npages);
    if (physical_address == 0) {
        return 0;
    }
    return PADDR_TO_KVADDR(physical_address); // Convert physical address to kernel virtual address
}

/**
 * @brief Free kernel-space pages previously allocated with alloc_kpages.
 *
 * Converts the provided KSEG0 virtual address to a physical address and frees
 * the block using the internal free_pages helper. Assumes the address points
 * to the first page of a block previously allocated by the coremap.
 *
 * @param addr Kernel virtual address of the block to free.
 */
void free_kpages(vaddr_t addr) {
    if (is_coremap_active()) {
        paddr_t physical_address = addr - MIPS_KSEG0; // Convert KSEG0 virtual address to physical address
        long first_page = physical_address / PAGE_SIZE;
        KASSERT(total_ram_frames > first_page);
        free_pages(physical_address, coremap[first_page].allocation_size);
    }
}

/**
 * @brief Public wrapper for user page allocation.
 *
 * Ensures it is safe to sleep, then calls the internal allocator to obtain a
 * physical frame for the provided user virtual address.
 *
 * @param vaddr Page-aligned user virtual address to associate with the new page.
 * @return Physical address of the allocated frame on success, 0 on failure.
 */
paddr_t alloc_user_page(vaddr_t vaddr) {
    paddr_t paddr;

    /*
    * Assert that the current context allows sleeping:
    * - Verifies that the CPU is not holding any spinlock, so entering a blocking state is safe.
    * - Ensures the thread is not executing inside an interrupt handler, confirming the context is valid for sleep operations.
    */
    pagevm_can_sleep(); 

    paddr = allocate_user_page(vaddr);
    return paddr;
}

/**
 * @brief Public wrapper to free a user page.
 *
 * Calls the internal free_page_user implementation to remove the page from
 * replacement bookkeeping and mark the frame as free.
 *
 * @param paddr Physical address of the page to free.
 */
void free_user_page(paddr_t paddr) {
    free_page_user(paddr);
}
