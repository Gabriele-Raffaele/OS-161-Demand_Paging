/* 
 * Authors: Giuseppe Vacante - 2025
 * Swap in/out handling
*/

#include <types.h>
#include <kern/fcntl.h>
#include <vnode.h>
#include <vfs.h>
#include <uio.h>
#include <vm.h>
#include <bitmap.h>
#include <swapfile.h>
#include <vmstats.h>

/** Enable this to fill the swap file with zeroes for debugging */
#define SWAP_DEBUG 0 

/** Spinlock for synchronizing access to the swap file and bitmap */
static struct spinlock swaplock = SPINLOCK_INITIALIZER;

/** Handle for the swap file in the file system (see SWAPFILE_PATH for location) */
static struct vnode *swapfile;

/** Bitmap to track used and free pages in the swap file */
static struct bitmap *swapmap;

/**
 *  @brief Initialize the swap subsystem.
 *
 * Opens (or creates) the swapfile and initializes the data structures used
 * to manage swap slots (notably the swap bitmap). If the compile-time debug
 * flag (SWAP_DEBUG) is enabled, the function may initialize the file contents (e.g. fill
 * with zeroes) for reproducible testing.
 *
 * On failure to open the swapfile the implementation calls panic.
 *
 * @return 0 on success (function does not currently return other error codes).
 */
int swap_init(void)
{
    int result;
    char path[32];

    /* Open the swap file for read and write, creating it if necessary */
    strcpy(path, SWAPFILE_PATH);
    result = vfs_open(path, O_RDWR | O_CREAT, 0, &swapfile);
    if (result) {
        panic("swapfile.c: Failed to open the swap file");
    }

#if SWAP_DEBUG
    char *zeroes;
    struct uio u;
    struct iovec iov;
    off_t offset;
    const size_t zeroes_size = 1024;

    /* Write zeroes to the swap file to ensure it's empty */
    zeroes = (char *) kmalloc(zeroes_size);
    bzero(zeroes, zeroes_size);
    for (offset = 0; offset < SWAPFILE_SIZE; offset += zeroes_size) {
        uio_kinit(&iov, &u, zeroes, zeroes_size, offset, UIO_WRITE);
        result = VOP_WRITE(swapfile, &u);
        if (result) {
            panic("DEBUG ERROR: Unable to zero out swap file");
        }
    }
    kfree(zeroes);
#endif

    /* Create a bitmap to track free and used pages in the swap file */
    swapmap = bitmap_create(SWAPFILE_SIZE / PAGE_SIZE);

    return 0;
}

/**
 * @brief Write a physical page to the swapfile and allocate a swap slot.
 * 
 * Finds a free slot in the swapfile (using the swap bitmap), writes the
 * PAGE_SIZE bytes from the provided physical frame to that slot, marks the
 * slot as used and returns the file offset of the allocated slot via
 * @p ret_offset.
 *
 * The function asserts that the provided physical address is valid and
 * page-aligned. On failure to allocate a slot or to complete the write the
 * implementation calls panic.
 *
 * @param page_paddr  Physical address of the page to write (must be page-aligned).
 * @param ret_offset  Out-parameter: receives the offset (in bytes) in the swapfile
 *                    where the page has been stored.
 *
 * @return 0 on success.
 */
int swap_out(paddr_t page_paddr, off_t *ret_offset)
{
    unsigned int free_index;
    off_t free_offset;
    struct iovec iov;
    struct uio u;
    int result;

    KASSERT(page_paddr != 0);
    KASSERT((page_paddr & PAGE_FRAME) == page_paddr);

    spinlock_acquire(&swaplock);
    result = bitmap_alloc(swapmap, &free_index);
    if (result) {
        panic("swapfile.c: No space available in swap file");
    }
    spinlock_release(&swaplock);

    free_offset = free_index * PAGE_SIZE;
    KASSERT(free_offset < SWAPFILE_SIZE);

    /* Write the page to the swap file */
    uio_kinit(&iov, &u, (void *) PADDR_TO_KVADDR(page_paddr), PAGE_SIZE, free_offset, UIO_WRITE);
    VOP_WRITE(swapfile, &u);
    if (u.uio_resid != 0) {
        panic("swapfile.c: Failed to write to swap file");
    }

    *ret_offset = free_offset;

    vmstats_increment(VMSTAT_SWAPFILE_WRITE);
    return 0;
}

/**
 * @brief Read a page from the swapfile into a physical frame and free the slot.
 *
 * Reads PAGE_SIZE bytes from the given swapfile offset into the provided
 * physical frame address. The function verifies that the swap slot is
 * currently marked as used in the swap bitmap before reading. After a
 * successful read the corresponding bitmap entry is cleared (slot freed).
 *
 * The function asserts that both the target physical address and the swap
 * offset are page-aligned and within valid ranges. On read failure or if the
 * slot is not marked as used the implementation calls panic.
 *
 * @param page_paddr   Physical address of the destination frame (must be page-aligned).
 * @param swap_offset  Offset (in bytes) within the swapfile identifying the slot.
 *
 * @return 0 on success.
 */
int swap_in(paddr_t page_paddr, off_t swap_offset) {
    unsigned int swap_index;
    struct iovec iov;
    struct uio u;

    KASSERT((page_paddr & PAGE_FRAME) == page_paddr);
    KASSERT((swap_offset & PAGE_FRAME) == swap_offset);
    KASSERT(swap_offset < SWAPFILE_SIZE);

    swap_index = swap_offset / PAGE_SIZE;

    spinlock_acquire(&swaplock);
    if (!bitmap_isset(swapmap, swap_index)) {
        panic("swapfile.c: Accessing an uninitialized page in swap file");
    }
    spinlock_release(&swaplock);

    /* Read the page from the swap file */
    uio_kinit(&iov, &u, (void *) PADDR_TO_KVADDR(page_paddr), PAGE_SIZE, swap_offset, UIO_READ);
    VOP_READ(swapfile, &u);
    if (u.uio_resid != 0) {
        panic("swapfile.c: Failed to read from swap file");
    }

    spinlock_acquire(&swaplock);
    bitmap_unmark(swapmap, swap_index);
    spinlock_release(&swaplock);

    vmstats_increment(VMSTAT_PAGE_FAULT_SWAPFILE);
    vmstats_increment(VMSTAT_PAGE_FAULT_DISK);
    return 0;
}

/**
 * @brief Free a previously allocated swap slot.
 *
 * Marks the swap slot identified by @p swap_offset as free in the swap bitmap.
 * The function does not erase or zero the contents of the file slot; it only
 * updates bookkeeping so the slot can be reused.
 *
 * Preconditions: the provided offset must be page-aligned and refer to a slot
 * currently marked as used. If the slot is already free or the offset is invalid
 * the implementation calls panic.
 *
 * @param swap_offset  Offset (in bytes) of the swap slot to free.
 */
void swap_free(off_t swap_offset) {
    unsigned int swap_index;

    KASSERT((swap_offset & PAGE_FRAME) == swap_offset);
    KASSERT(swap_offset < SWAPFILE_SIZE);

    swap_index = swap_offset / PAGE_SIZE;

    spinlock_acquire(&swaplock);
    if (!bitmap_isset(swapmap, swap_index)) {
        panic("swapfile.c: Invalid attempt to free an uninitialized page");
    }

    /* Mark the page as free without zeroing it */
    bitmap_unmark(swapmap, swap_index);
    spinlock_release(&swaplock);
}

/**
 * @brief Shutdown the swap subsystem and release resources.
 *
 * Closes the swapfile and destroys the swap bitmap. The function asserts that
 * swap initialization has previously completed and that internal handles are
 * valid. It is the caller's responsibility to ensure no concurrent swap
 * operations are active at the time of shutdown.
 */
void swap_shutdown(void) {
    KASSERT(swapfile != NULL);
    KASSERT(swapmap != NULL);

    /* Close the swap file and destroy the bitmap */
    vfs_close(swapfile);
    bitmap_destroy(swapmap);
}
