/*
 * Authors: Giuseppe Vacante- 2025
 * Statistics registration for memory handling
 */

#ifndef _VMSTATS_H_
#define _VMSTATS_H_

#define VMSTATS_NUM 10

enum vmstats_counters {            
    /** TLB misses */
    VMSTAT_TLB_MISS,
    /** TLB misses with no replacement */
    VMSTAT_TLB_MISS_FREE,
    /** TLB misses with replacement */
    VMSTAT_TLB_MISS_REPLACE,
    /** TLB invalidations (number of times) */
    VMSTAT_TLB_INVALIDATION,
    /** TLB misses for pages stored in memory */
    VMSTAT_TLB_RELOAD,
    /** TLB misses requiring zero-filled page */
    VMSTAT_PAGE_FAULT_ZERO,
    /** TLB misses requiring load from disk */
    VMSTAT_PAGE_FAULT_DISK,
    /** Page faults requiring load from ELF */
    VMSTAT_PAGE_FAULT_ELF,
    /** Page faults requiring load from swapfile */
    VMSTAT_PAGE_FAULT_SWAPFILE,
    /** Page faults requiring write on swapfile */
    VMSTAT_SWAPFILE_WRITE
};

/**
 * Functions description
 * 
 * VMSTATS_init: initializes statistics to 0. Invoked at bootstrap.
 * 
 * VMSTATS_increment: increments by one the statistic specified.
 * 
 * VMSTATS_show: shows (by printing on stdout) the statistics collected.
 * Invoked at shutdown.
 * 
 */

void vmstats_init(void);
void vmstats_increment(unsigned int stat_index);
void vmstats_show(void);

#endif  /* _VMSTATS_H_ */