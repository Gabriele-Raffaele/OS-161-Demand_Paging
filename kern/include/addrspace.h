/*
 * Copyright (c) 2000, 2001, 2002, 2003, 2004, 2005, 2008, 2009
 *	The President and Fellows of Harvard College.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 3. Neither the name of the University nor the names of its contributors
 *    may be used to endorse or promote products derived from this software
 *    without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE UNIVERSITY AND CONTRIBUTORS ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE UNIVERSITY OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
 * OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
 * SUCH DAMAGE.
 */

/**
 * Authors: Alessia Cancemi - 2025
 * Definitions and prototypes for Address Space management.
 *
 * This file defines the interface for managing a process's virtual memory.
 * It supports both the DUMBVM configuration and the advanced PAGING configuration.
 * The address space is managed as a collection of segments (code, data, stack).
 */

#ifndef _ADDRSPACE_H_
#define _ADDRSPACE_H_

/*
 * Address space structure and operations.
 */


#include <vm.h>
#include <segment.h>
#include "pagevm.h"
#include "opt-paging.h"

struct vnode;


/**
 * @struct addrspace_t
 * @brief Data structure representing a process's virtual address space.
 *
 * Maintains the information necessary to translate virtual addresses into physical ones
 * and manage memory regions.
 */

typedef struct {
#if OPT_DUMBVM
        vaddr_t as_vbase1;
        paddr_t as_pbase1;
        size_t as_npages1;
        vaddr_t as_vbase2;
        paddr_t as_pbase2;
        size_t as_npages2;
        paddr_t as_stackpbase;
#endif
#if OPT_PAGING

        ps_t *seg_code;
        ps_t *seg_data;
        ps_t *seg_stack;

#endif

} addrspace_t ;


 /*
 * Note that when using dumbvm, addrspace.c is not used and these
 * functions are found in dumbvm.c.
 */

/**
 * @brief Creates a new empty address space.
 *
 * Allocates the `addrspace_t` structure and initializes segment pointers to NULL.
 * Called upon creation of a new process.
 *
 * @return Pointer to the new address space, or NULL if allocation fails (ENOMEM).
 */
addrspace_t *as_create(void);

/**
 * @brief Destroys an address space and frees associated resources.
 *
 * Frees the structure memory and invokes `seg_destroy` on the segments.
 * If dynamic loading is active, it also handles closing the ELF file vnode.
 *
 * @param as The address space to destroy.
 */
void as_destroy(addrspace_t *);

/**
 * @brief Creates an exact copy of an address space (used for fork).
 *
 * Allocates a new address space and performs a deep copy of the segment contents
 * and relative page tables from the source to the new address space.
 *
 * @param src Source address space (parent).
 * @param ret Pointer where the new address space (child) is returned.
 * @return 0 on success, error code on failure.
 */
int as_copy(addrspace_t *src, addrspace_t **ret);

/**
 * @brief Activates the current process's address space.
 *
 * Makes the address space visible to the CPU/MMU. In this implementation,
 * it invalidates the TLB (`vm_tlb_invalidate_entries`) to ensure consistency
 * during context switching.
 */
void as_activate(void);

/**
 * @brief Deactivates the current process's address space.
 *
 * Used to prevent the processor from accessing an address space while
 * it is being destroyed or swapped out.
 */
void as_deactivate(void);

/**
 * @brief Prepares the address space for executable loading.
 *
 * Initializes necessary structures (such as page tables) before
 * actual loading operations occur.
 *
 * @param as The address space to prepare.
 * @return 0 on success.
 */
int as_prepare_load(addrspace_t *as);

/**
 * @brief Completes executable loading operations.
 *
 * Called after `load_elf` has finished. Makes code regions
 * Read-Only if necessary.
 *
 * @param as The loaded address space.
 * @return 0 on success.
 */
int as_complete_load(addrspace_t *as);

/**
 * @brief Defines and initializes the stack region.
 *
 * Allocates the stack segment and returns the initial stack pointer.
 *
 * @param as The address space in which to define the stack.
 * @param initstackptr Pointer to return the stack's base address.
 * @return 0 on success.
 */
int as_define_stack(addrspace_t *as, vaddr_t *initstackptr);
#if OPT_PAGING

/**
 * @brief Defines a memory region (segment) within the address space.
 *
 * Version for PAGING/Demand Paging. Maps a virtual region to a portion
 * of the executable file (ELF) without immediately loading data.
 *
 * @param as The current address space.
 * @param vaddr Virtual base address of the region.
 * @param memsize Size of the region in memory (in bytes).
 * @param file_size Size of the region in the file (in bytes).
 * @param offset Offset in the ELF file from which to start reading data.
 * @param v Vnode of the executable file (for dynamic loading).
 * @param readable Readable flag (1=yes).
 * @param writeable Writeable flag (1=yes).
 * @param executable Executable flag (1=yes).
 * @return 0 on success, error code otherwise.
 */
int as_define_region(addrspace_t *as,
                                   vaddr_t vaddr, size_t memsize,
                                   size_t file_size,
                                   off_t offset,
                                   struct vnode *v,
                                   int readable,
                                   int writeable,
                                   int executable);

/**
 * @brief Finds the segment an address belongs to.
 *
 * Performs a strict check on segment boundaries.
 *
 * @param as The address space to search in.
 * @param vaddr The virtual address to resolve.
 * @return Pointer to the segment (`ps_t*`) or NULL if the address is not mapped.
 */
ps_t *as_find_segment(addrspace_t *as, vaddr_t vaddr);

/**
 * @brief Finds the segment an address belongs to.
 *
 * Version used by `vm_fault`. Handles cases where ELF segments
 * are not perfectly page-aligned, extending the search to aligned page boundaries.
 *
 * @param as The address space to search in.
 * @param vaddr The virtual address to resolve.
 * @return Pointer to the segment (`ps_t*`) or NULL if the address is not mapped.
 */
ps_t *as_find_segment_coarse(addrspace_t *as, vaddr_t vaddr);
#else

/** Standard version for DUMBVM */
int as_define_region(addrspace_t *as,
                                   vaddr_t vaddr, size_t sz,
                                   int readable,
                                   int writeable,
                                   int executable);
#endif


/**
 * Functions in loadelf.c
 *    load_elf - load an ELF user program executable into the current
 *               address space. Returns the entry point (initial PC)
 *               in the space pointed to by ENTRYPOINT.
 */

int load_elf(struct vnode *v, vaddr_t *entrypoint);


#endif /* _ADDRSPACE_H_ */
