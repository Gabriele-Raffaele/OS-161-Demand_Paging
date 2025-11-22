/**
 * Authors: Alessia Cancemi - 2025
 * Memory allocator based on demand paging
 */

#ifndef _PAGEVM_H_
#define _PAGEVM_H_

#define PAGEVM_STACKPAGES 18

/**
 * Initialize the virtual memory subsystem based on demand paging.
 *
 * This function sets up the VM data structures (coremap, swap subsystem,
 * TLB state, statistics, etc.) and must be called once during kernel
 * bootstrap before any user process is created.
 */
void vm_bootstrap(void);

/**
 * Cleanly shut down the virtual memory subsystem.
 *
 * Releases VM resources, flushes pending state (e.g., swapfile
 * metadata) and prints final VM statistics before the kernel terminates.
 */
void vm_shutdown(void);

/**
 * Handle a virtual memory fault for the current address space.
 *
 * On a TLB miss or protection fault, this routine locates the segment
 * containing @p faultaddress, allocates or retrieves the corresponding
 * physical frame (possibly from swap), and installs the appropriate
 * TLB entry.
 *
 * @param faulttype   Type of fault (VM_FAULT_READ, VM_FAULT_WRITE,
 *                    VM_FAULT_READONLY).
 * @param faultaddress User virtual address that triggered the fault.
 *
 * @return 0 on success; a kernel error code (e.g. EFAULT, ENOMEM,
 *         EINVAL) on failure.
 */
int vm_fault(int faulttype, vaddr_t faultaddress);

/**
 * Allow the VM system to temporarily sleep while holding no
 *        critical locks.
 *
 * Some VM operations may need to block (e.g., waiting for I/O during
 * swap). This function is used to explicitly mark that the VM layer
 * can sleep safely in the current context.
 */
void pagevm_can_sleep(void);

#endif  /* _PAGEMVM_H_ */
