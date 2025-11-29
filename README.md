# OS161 Project: C1 - Paging

## Introduction

This project consists of the development of a **virtual memory management system** based on **demand paging** and **dynamic page loading**, identified in the code as *pagevm*.

The original **DUMBVM** configuration has been extended with the files specified in the project brief, along with the module `pagevm.c` (and its header), which implements the main memory management functionalities — described in detail in the following sections.

The implementation follows the **C1.1 variant**, in which each process maintains its own **independent page table**, along with the associated data structures and mechanisms described in the paragraphs below.

## Workload Composition and Division

The workload was clearly divided among the group members using a shared Github repository:

- Alessia Cancemi (s347156): address space and memory manager, modifications to pre-existing DUMBVM files;
- Gabriele Raffaele (s331156): segments, page table, TLB abstraction with wrappers for existing functions;
- Giuseppe Vacante (s332155): coremap and swapfile management, TLB statistics.

Each group member independently implemented their modules, including the documentation and their part of the report, after initially agreeing on the interfaces defined in the header files and the dependencies between them.

Communication was conducted in a **hybrid mode**: primarily through weekly video calls of 2–3 hours, during which the work completed was discussed and future tasks were planned, but also through in-person meetings when necessary.

## Project Architecture

The implementation follows a **layered architecture**: each module provides abstractions at a specific level, and dependencies are mostly unidirectional.

The module descriptions are therefore organized according to their level of abstraction:

- **High level**: includes modules that interface with components already present in the system, such as *runprogram.c*, *loadelf.c*, *main.c*, and *trap.c*.
- **Intermediate levels**: here are the services that support virtual memory management. Segments and the page table are direct and indirect dependencies of the address space; the coremap and the swapfile provide functionalities used both by these intermediate modules and by higher-level ones.
- **Auxiliary modules**: include the TLB abstraction, used by several components to access its operations, and the statistics module, which exposes only interface functions for data collection.

## Documentation

The entire kernel memory subsystem (VM) has been documented using **Doxygen** and **Graphviz**.  
The documentation includes:
- mapping of the main functions
- dependency diagrams
- description of data structures
- overview of VM system modules

The documentation can be viewed by opening the file **[doc_doxygen/html/index.html](./doc_doxygen/html/index.html)** in a browser.
<p align="center">
  <img src="./doc_example.png" alt="Example of Doxygen documentation" width="70%">
</p>

## Codice sorgente

### Address space

Il modulo addrspace gestisce la rappresentazione logica della memoria di un processo. Esso funge da contenitore logico per le diverse regioni di memoria e agisce come interfaccia primaria tra il kernel e la gestione dei segmenti sottostanti.

Nel nostro progetto, l'address space non è un blocco compatto, ma un'aggregazione di tre segmenti distinti gestiti dinamicamente: code (testo del programma), data (variabili globali/statiche) e stack.

#### Struttura Dati
La struttura addrspace funge da wrapper per i puntatori ai descrittori dei singoli segmenti. Questa suddivisione permette una gestione mirata dei permessi e delle operazioni di caricamento per ogni specifica area di memoria.

```C
typedef struct {
    ps_t *seg_code;       /* Segmento codice (Read-Execute) */
    ps_t *seg_data;       /* Segmento dati (Read-Write) */
    ps_t *seg_stack;      /* Segmento stack (Read-Write) */
} addrspace_t ;
```

#### Implementazione

Le funzioni implementate in addrspace.c gestiscono il ciclo di vita dello spazio di indirizzamento. A differenza della configurazione DUMBVM, queste funzioni delegano le operazioni di basso livello (come l'allocazione fisica o la gestione delle page table) al modulo segment.c. I prototipi corrispondenti sono:

```C
addrspace_t *as_create(void);
void as_destroy(addrspace_t *);
int as_copy(addrspace_t *src, addrspace_t **ret);
void as_activate(void);
void as_deactivate(void);
int as_prepare_load(addrspace_t *as);
int as_complete_load(addrspace_t *as);
int as_define_stack(addrspace_t *as, vaddr_t *initstackptr);
int as_define_region(addrspace_t *as,
                                   vaddr_t vaddr, size_t memsize,
                                   size_t file_size,
                                   off_t offset,
                                   struct vnode *v,
                                   int readable,
                                   int writeable,
                                   int executable);
ps_t *as_find_segment(addrspace_t *as, vaddr_t vaddr);
ps_t *as_find_segment_coarse(addrspace_t *as, vaddr_t vaddr);
```

##### Creazione e distruzione

- as_create: Si occupa dell'allocazione della struttura addrspace_t e inizializza a NULL i puntatori ai segmenti. Viene invocata alla creazione di un processo.
- as_destroy: Responsabile della pulizia delle risorse. Invoca seg_destroy sui tre segmenti per liberare la memoria fisica e le page table associate. Un dettaglio fondamentale di questa implementazione riguarda il file eseguibile (ELF): poiché supportiamo il loading dinamico, il file ELF rimane aperto durante l'esecuzione. È compito della as_destroy chiudere definitivamente il vnode associato, prevenendo memory leak nel kernel.

##### Copia e attivazione

Si utilizzano le funzioni:

- _as_copy_: si occupa di creare un nuovo address space e copiarci quello ricevuto come parametro. Si basa sulla _seg_copy_
- _as_activate_: questa funzione viene chiamata in _runprogram_ subito dopo aver creato e settato l'address space del processo. Il suo compito principale è invalidare il TLB (vm_tlb_invalidate_entries). Poiché il TLB non supporta Address Space ID (ASID) per distinguere tra processi diversi, ogni volta che si cambia processo attivo è necessario svuotare il TLB per evitare che il nuovo processo acceda a traduzioni di indirizzi appartenenti al processo precedente.

##### Define

Le funzioni di definizione non allocano memoria fisica, ma configurano i metadati necessari per il demand paging:
- as_define_region: Configura i segmenti codice e dati. Calcola la dimensione allineata alle pagine e passa le informazioni su file offset, permessi e vnode alla funzione seg_define.
- as_define_stack: Configura lo stack. A differenza delle regioni mappate sul file ELF, lo stack viene definito con una dimensione fissa (18 pagine, definite in PAGEVM_STACKPAGES) e inizializzato tramite seg_define_stack.

##### Find (Risoluzione degli Indirizzi)

Un requisito fondamentale nella gestione della memoria virtuale è mappare un indirizzo virtuale arbitrario al segmento corretto. Abbiamo implementato due strategie:
- as_find_segment: Verifica dei confini (base e limite) dei segmenti.
- as_find_segment_coarse: Questa è la versione utilizzata prevalentemente nel sistema. Gli indirizzi virtuali specificati negli header ELF spesso non sono allineati alla pagina (es. un segmento dati può iniziare a metà di una pagina). Se usassimo un controllo rigoroso, l'accesso alla prima parte di quella pagina genererebbe un errore. La versione "coarse" allinea verso il basso l'indirizzo base del segmento (al multiplo di PAGE_SIZE precedente) e verso l'alto il limite superiore.

  Nota: Sebbene necessaria per il funzionamento del paging, questa tecnica espande leggermente la regione accessibile, rischiando di includere indirizzi che non appartengono logicamente al segmento. Questo rischio è stato valutato ed è considerato un compromesso accettabile per garantire la corretta paginazione degli eseguibili non allineati.

### Gestore della memoria (pagevm)

Il modulo pagevm (file pagevm.c) rappresenta l'interfaccia di alto livello del sottosistema di memoria virtuale. Non gestisce direttamente le strutture dati (compito dei segmenti e delle page table), ma coordina le interazioni tra hardware (TLB), memoria fisica (Coremap) e disco (Swapfile) per realizzare il demand paging.

#### Implementazione

Di seguito sono riportati i prototipi delle funzioni che garantiscono l'integrazione tra il kernel e il gestore della memoria:

```C
void vm_bootstrap(void);
void vm_shutdown(void);
int vm_fault(int faulttype, vaddr_t faultaddress);
void pagevm_can_sleep(void);
```

#### Inizializzazione e Terminazione

Queste routine gestiscono l'inizializzazione e la terminazione dell'ambiente globale di memoria virtuale.
- vm_bootstrap: Viene invocata all'avvio del kernel. Il suo ruolo è inizializzare i sottosistemi:
    1. Reset del puntatore vittima del TLB (vm_tlb_reset_current_victim).
    2. Inizializzazione della Coremap (coremap_init), per gestire i frame fisici.
    3. Inizializzazione dello Swapfile (swap_init), per abilitare la memoria             secondaria.
    4. Attivazione del sistema di statistiche (vmstats_init).
- vm_shutdown: Eseguita allo spegnimento, garantisce che i dati siano gestiti e le risorse liberate. Chiude lo swapfile, distrugge la coremap e, aspetto fondamentale per l'analisi delle prestazioni, invoca vmstats_show per stampare il report dettagliato dei fault e delle operazioni di I/O avvenute durante la sessione.

#### Gestione dei Fault

La funzione centrale di questo modulo è _vm_fault_, che implementa la logica centrale del demand paging. Viene invocata dal gestore delle eccezioni ogni volta che la CPU non trova una traduzione valida nel TLB (TLB Miss). La logica implementata segue un flusso decisionale per risolvere il fault:


  1. **Verifica del Fault**:
         - Verifica che il fault non sia avvenuto in un contesto atomico                     (interrupt handler), poiché il paging richiede operazioni bloccanti              (I/O su disco).
         - Controlla la validità dell'address space del processo corrente.
         - Verifica i permessi: se il processo tenta di scrivere                             (VM_FAULT_WRITE) su una pagina di sola lettura (es. segmento code),               il processo viene terminato.
  2. **Identificazione del Segmento**: Utilizza as_find_segment_coarse per             determinare a quale segmento appartiene l'indirizzo virtuale che ha              causato il fault. Se l'indirizzo non cade in nessun segmento, si tratta di       un accesso illegale (Segmentation Fault) e il processo viene terminato.
  3. **Gestione della Pagina**: Viene interrogata la page table del segmento           (tramite seg_get_paddr) per conoscere lo stato della pagina virtuale. Si         aprono tre scenari:
     - Pagina non presente (Empty Entry): È la prima volta che si accede a              questa pagina. Viene allocato un nuovo frame fisico. Se la pagina                appartiene a un file (codice/dati), viene caricata dal file ELF                  (seg_load_page). Se è una pagina di stack, viene semplicemente azzerata          (zero-filled).
     - Pagina in Swap (Swapped Entry): La pagina esisteva ma è stata spostata su        disco per fare spazio. Viene allocato un frame e il contenuto viene              recuperato dallo swapfile (seg_swap_in).
     - Pagina in Memoria (Valid Entry): La pagina è già in RAM, ma la traduzione        mancava nel TLB (TLB Reload).
  4. **Aggiornamento del TLB**: Una volta ottenuto l'indirizzo fisico valido,          questo deve essere inserito nel TLB. Viene selezionata una vittima nel TLB       usando una politica Round Robin (vm_tlb_write) per sovrascrivere una             vecchia traduzione.

##### Utilità
- pagevm_can_sleep: Questa funzione è un controllo di sicurezza. Poiché le operazioni di paging (lettura da ELF o Swap) comportano latenza e attesa di I/O, il thread corrente viene messo in stato di sleep. Questa funzione assicura che il sistema di memoria non venga invocato in contesti in cui lo sleep è proibito (es. all'interno di un interrupt handler o quando si detiene uno spinlock critico), prevenendo deadlock del kernel.

### Segment

A process has an address space composed of several segments, which are memory areas sharing a common semantics; in our case, there are three:

- code: contains the executable’s machine code; it is read-only;
- data: contains global variables; it is read-write;
- stack: contains function stack frames created during execution; it is read-write.

These segments are not necessarily contiguous in physical memory. Therefore, the chosen solution consists in creating a page table for each segment.
The number of required pages is computed after reading the executable, except for the stack, whose size is constant.

#### Data Structures

The data structure representing a single segment is defined in _segment.h_ and is the following:

```C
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
```

The fields have the following meaning:

- **_permissions_**: permissions associated with the segment, defined by the enumerative type:

```C
typedef enum {
    PAGE_RONLY,     /* 0: read-only */
    PAGE_RW,        /* 1: read-write */
    PAGE_EXE,       /* 2: executable */
    PAGE_STACK      /* 3: stack */
} seg_permissions_t;
```

- _seg_size_bytes_: segment size in the executable, in bytes;
- _file_offset_: offset of the segment within the executable;
- _base_vaddr_: initial virtual address of the segment;
- _num_pages_: number of pages occupied by the segment, in memory;
- _seg_size_words_: memory occupied by the segment, considering whole words;
- _elf_vnode_: pointer to the vnode of the executable file to which the segment belongs;
- _page_table_: pointer to the page table associated with the segment

with the constraint that seg_size_bytes $\le$ seg_size_words; moreover, in case the effective size of the segment is less than the memory it occupies, the remainder is completely zeroed out.

#### Implementation

The functions in this module are responsible for performing segment-level operations, possibly acting as simple wrappers for lower-level functions. They are used within the _addrspace_ or _pagevm_ modules; the prototypes are as follows:

```C
ps_t *seg_create(void);
int seg_define(
    ps_t *proc_seg, size_t seg_size_bytes, off_t file_offset,
    vaddr_t base_vaddr, size_t num_pages, size_t seg_size_words,
    struct vnode *elf_vnode, char read, char write, char execute
);
int seg_define_stack(ps_t *proc_seg, vaddr_t base_vaddr, size_t num_pages);
int seg_prepare(ps_t *proc_seg);
int seg_copy(ps_t *src, ps_t **dest);
paddr_t seg_get_paddr(ps_t *proc_seg, vaddr_t vaddr);
void seg_add_pt_entry(ps_t *proc_seg, vaddr_t vaddr, paddr_t paddr);
int seg_load_page(ps_t *proc_seg, vaddr_t vaddr, paddr_t paddr);
void seg_swap_out(ps_t *proc_seg, off_t swapfile_offset, vaddr_t vaddr);
void seg_swap_in(ps_t *proc_seg, vaddr_t vaddr, paddr_t paddr);
void seg_destroy(ps_t *proc_seg);
```

##### Creation and Destruction

The following functions are used:

- **_seg_create_**: creates a new segment, allocating the necessary memory using **_kmalloc_** and zeroing out all of its fields. It is invoked upon the creation of an address space.
- **_seg_destroy_**: destroys the given segment, also freeing the memory held by its page table. It is invoked upon the destruction of the address space to which the segment belongs.
##### Definizione, preparazione e copia

The following functions are used:

- **_seg_define_**: defines the value of the given segment's fields, using parameters passed by the caller (i.e., **_as_define_region_**). These do not include information regarding the page table, which is defined later. This function is used only for the code and data regions, not for the stack.
- **_seg_define_stack_**: similar to the previous function, but used only for the stack and invoked by **_as_define_stack_**. Due to the nature of the stack:

  * It does not exist within the file, so its offset and size within the file are fields that are zeroed out.
  * The number of pages is defined by the constant **_PAGEVM_STACKPAGES_**, which is equal to 18.
  * The size occupied in memory (whole words) is directly linked to the number of pages, according to the constant **_PAGE_SIZE_**.
  * The pointer to the vnode is **_NULL_**, as there's no need to maintain this information: it is used, in the case of other regions, to load pages into memory from the executable, which doesn't happen for the stack.

  It also performs the **page table allocation**, for consistency with the pattern followed in the **_DUMBVM_** configuration, where the preparation function is not invoked on the stack segment.
- **_seg_prepare_**: used to allocate the page table related to the code and data segments. It is invoked once for each of these segments within **_as_prepare_load_**.
- **_seg_copy_**: performs a deep copy of a given segment into a destination segment, invoked in **_as_copy_**. It leverages the analogous function from the **_pt_** module for copying the page table.

##### Address Translation Operations

The following functions are used:

- **_seg_get_paddr_**: retrieves the **physical address** of a memory page, given the virtual address that caused a **TLB miss**. It is invoked by **_vm_fault_** following a TLB miss. It directly uses the analogous function from the **_pt_** module.
- **_seg_add_pt_entry_**: adds the pair (virtual address, physical address), passed as parameters, to the page table, using the analogous function from the **_pt_** module. It is invoked in **_vm_fault_** following a TLB miss.

##### Dynamic Loading of a Page from the Executable

The function **_seg_load_page_** is used, which constitutes a large part of this module's complexity and effectively implements the dynamic loading of program pages from the executable. Given the associated segment, the goal is to load the page associated with a virtual address into memory (assuming it was neither resident in memory nor *swapped*), at a physical address that has already been appropriately derived (and passed as a parameter).

The requested page is represented by an index within the executable, calculated starting from the segment's **_base_vaddr_** field. Three distinct cases may occur:

---

#### 1. First Page

The requested page is the **first page** of the executable. Its offset within the page itself might not be zero (i.e., the starting virtual address of the executable might not be *page-aligned*). For simplicity, this offset is maintained at the physical level as well, loading the first page even if it's only partially occupied by the executable. Two sub-cases are possible:

* The executable ends within the current page.
* The executable also occupies subsequent pages.

These determine how many bytes to read from the ELF file.

---

#### 2. Last Page

The requested page is the **last page** of the executable. Consequently, the loading occurs at a *page-aligned* address, while the offset within the ELF file is calculated based on the total number of pages and the offset within the first page. Two sub-cases are possible:

* The executable ends within the current page.
* The executable ends in a preceding page, but the current page is still occupied. This is because an executable file has a *filesize* (represented by **_seg_size_bytes_** in $\text{ps\_t}$) and a *memsize* (represented by **_seg_size_words_** in $\text{ps\_t}$) that might differ, with the former being less than or equal to the latter. In this case, the occupied (but uninitialized) memory area **must be zeroed out**.

Specifically, in the second sub-case, no bytes are read from the ELF file.

---

#### 3. Intermediate Page

The loading is analogous to the previous case in terms of the offset in the ELF file and the physical address. However, three possible sub-cases emerge regarding the number of bytes to read:

* The executable ends in a preceding page.
* The executable ends within the current page.
* The executable also occupies subsequent pages.

These are handled similarly to the two preceding situations. 

---

### Loading Mechanism

After defining the three loading parameters:

- **_load_paddr_**: the physical address in memory where the page should be loaded;
- **_load_len_bytes_**: the number of bytes to read;
- **_elf_offset_**: the starting read offset within the executable file,

the memory region designated to host the page is **zeroed out**. Then, the actual read operation is performed, following the pattern defined by the operations:

- **_uio_kinit_** to set up the **_uio_** and **_iovec_** data structures;
- **_VOP_READ_** to perform the actual read operation.

The following steps are also performed:

* Checks on the result of the read operation, to return any errors to the caller.
* Verification of the **_load_len_bytes_** parameter for statistical purposes: if it is zero, a page fault related to a **zeroed page** is recorded; otherwise, it concerns a page to be loaded from the executable (and from disk).

##### Swapping Operations

The following functions are used:

- **_seg_swap_out_**: marks the page corresponding to the passed virtual address as **_swapped out_**, using the analogous function from the **_pt_** module. It is invoked by **_allocate_user_page_** within the **_coremap_** module, where the physical swap-out of the frame is performed.
- **_seg_swap_in_**: performs the **swap-in** operations for the frame corresponding to the provided virtual address, assuming the page was in the **_swapped_** state:
  * It retrieves the **offset in the swapfile**, based on the content of the page table at the appropriate entry.
  * It physically performs the **swap-in** operation of the frame, using the provided physical address. 
  * It uses the analogous function from the **_pt_** module to insert the mapping (virtual address, physical address) into the appropriate entry.

### Page Table

As mentioned previously, there are **three page tables** for each process, one for each of the three segments that constitute it. For this reason, no forms of **locking** are necessary, as the page table is not a resource shared between different processes but is private to a single process.

#### Data Structures

The data structure used to represent the page table is defined in **_pt.h_** and is as follows:

```C
typedef struct {
    unsigned long num_pages;
    vaddr_t base_vaddr;
    paddr_t *page_buffer;
} pt_t;
```

whose fields have the following meaning:

- **_num_pages_**: number of pages within the page table;
- **_base_vaddr_**: initial virtual address of the page table, which corresponds to the base virtual address of the segment and is used to calculate the page index belonging to a requested virtual address;
- **_page_buffer_**: array of **physical addresses** of the represented pages, dynamically allocated during the page table creation phase.

Each entry in the page table (i.e., each individual element of the page buffer) can assume the following values:

- **_PT_EMPTY_ENTRY_ (0)**: Since 0 is not a valid physical address (it is occupied by the kernel), it is used to indicate an **empty entry**, meaning a page has not yet been loaded into memory.
- **_PT_SWAPPED_ENTRY_ (1) + swap offset**: Since 1 is not a valid physical address (it is occupied by the kernel), it is used to indicate a page that has been **swapped out**. Of the remaining 31 bits, the least significant ones are used to represent the **offset of the page in the swapfile** (the swapfile size is 9 MB, so 24 bits would be sufficient). The content of these entries does not interfere with valid physical addresses because the CPU works with addresses that are **multiples of 4**.
- **Other values**: In this case, a **valid physical address** for the page is present, meaning the page is in memory and a page fault has not occurred.

To easily derive the **entry index** in the buffer from a virtual address, the buffer was designed so that **each entry occupies an entire page**. This uses more memory but greatly simplifies almost all operations performed on the page table, as deriving the index from a virtual address is necessary in many of them.

#### Implementation

The page table management functions, as was the case for the segments, are divided into different groups depending on the task they perform. The prototypes, defined in the **_pt.h_** file, are as follows:

&nbsp;

```C
pt_t *pt_create(unsigned long num_pages, vaddr_t base_address);
int pt_copy(pt_t *src, pt_t **dest);
paddr_t pt_get_entry(pt_t *pt, vaddr_t vaddr);
void pt_add_entry(pt_t *pt, vaddr_t vaddr, paddr_t paddr);
void pt_clear_content(pt_t *pt);
void pt_swap_out(pt_t *pt, off_t swapfile_offset, vaddr_t vaddr);
void pt_swap_in(pt_t *pt, vaddr_t vaddr, paddr_t paddr);
off_t pt_get_swap_offset(pt_t *pt, vaddr_t vaddr);
void pt_destroy(pt_t *pt);
```

##### Creation and Copy

The following functions are used:

- **_pt_create_**: allocates a new page table, defining the number of pages and the starting virtual address, which are passed as parameters. The buffer used for paging is allocated and zeroed out, using the constant **_PT_EMPTY_ENTRY_**, as the page table is initially (conceptually) empty.
- **_pt_copy_**: copies the content of one page table into a new one, which is allocated within the function. It is used only in the context of copying an address space, invoked by **_seg_copy_**.

##### Deletion and Destruction

The following functions are used:

- **_pt_clear_content_**: executes the side effects of clearing the page table content on the swapfile and physical memory:

  * If an entry is **_swapped_**, it deletes it from the swapfile.
  * If an entry is in memory, it **frees the physical memory**.

  This function is used during the address space destruction phase, invoked by **_seg_destroy_**.
- **_pt_destroy_**: releases the memory resources held by the page table, including the buffers contained within it. Like the previous function, it is used during the address space destruction phase and is invoked by **_seg_destroy_**.

##### Operazioni di traduzione indirizzi

Si utilizzano le funzioni:

- _pt_get_entry_: ottiene l'indirizzo fisico di una pagina a partire dall'indirizzo virtuale; in particolare, ritorna le costanti:
  * _PT_EMPTY_ENTRY_ se l'indirizzo virtuale appartiene ad una pagina non memorizzata e non _swapped_;
  * _PT_SWAPPED_ENTRY_ se l'indirizzo virtuale appartiene ad una pagina _swapped_;
- _pt_add_entry_: inserisce un indirizzo fisico nella entry corrispondente all'indirizzo virtuale; entrambi sono passati come parametri e, in particolare, l'indirizzo fisico è opportunamente ricavato e fornito dal chiamante.

##### Address Translation Operations

The following functions are used:

- **_pt_get_entry_**: retrieves the physical address of a page starting from the virtual address. Specifically, it returns the constants:
  * **_PT_EMPTY_ENTRY_** if the virtual address belongs to a page that is neither in memory nor swapped.
  * **_PT_SWAPPED_ENTRY_** if the virtual address belongs to a **swapped** page. 
- **_pt_add_entry_**: inserts a physical address into the entry corresponding to the virtual address. Both are passed as parameters, and the physical address, in particular, is appropriately derived and supplied by the caller.

&nbsp;

### TLB

The module **_vm_tlb.c_** (with its corresponding header file) contains an abstraction for the management of and interface with the **TLB** (Translation Lookaside Buffer). No new data structures are added, but only functions that act as wrappers (or little more) for the existing read/write functions, in addition to managing the **replacement policy**.

#### Implementation

The functions implemented in this module have the following prototypes:

```C
void vm_tlb_invalidate_entries(void);
void vm_tlb_reset_current_victim(void);
uint64_t vm_tlb_peek_victim(void);
void vm_tlb_write(vaddr_t vaddr, paddr_t paddr, unsigned char dirty);
```

and perform the following tasks:

- **_vm_tlb_invalidate_entries_**: invalidates all entries in the TLB, using the appropriate masks defined in **_mips/tlb.h_**. It is invoked by **_as_activate_**, which is at the start of the process and at every context switch.
- **_vm_tlb_reset_current_victim_**: resets the position of the victim in the **round-robin algorithm** (used to manage replacement) to 0. It is invoked by **_vm_bootstrap_** during the operating system bootstrap.
- **_vm_tlb_peek_victim_**: performs a read operation in the TLB (using the **_tlb_read_** function) of the entry corresponding to the current victim. It is used to check whether the current victim is a valid entry or not, for statistical purposes, following a TLB miss.
- **_vm_tlb_write_**: writes the pair $(\text{vaddr}, \text{paddr})$ into the entry corresponding to the current victim (which in turn may or may not be a valid entry), using the **_tlb_write_** function. The victim's position is obtained through the **_vm_tlb_get_victim_round_robin_** function, which increments the victim index by one (in a circular fashion) and then returns the current one, effectively executing the replacement algorithm. It is invoked following a **TLB miss**, in the absence of other errors.  Furthermore, if the virtual address belongs to a page with write permission, the **dirty bit** is set. This bit (in the os161 TLB) indicates whether the corresponding entry contains the address of a **writable** page.

The functions **_tlb_read_** and **_tlb_write_** are implemented directly in assembly language, and their prototypes are defined in the **_mips/tlb.h_** file.

### Statistics

The module **_vmstats.c_** (with its corresponding header file) contains the data structures and functions for managing the **statistics** related to the memory manager.

#### Data Structures

The structures used by the module are declared in `vmstats.c` (to promote **information hiding**) and are used to record various counters related to the memory subsystem. In particular:

```C
bool vmstats_active = false;
struct spinlock vmstats_lock;

unsigned int vmstats_counts[VMSTATS_NUM];

static const char *vmstats_names[VMSTATS_NUM] = {
    "TLB faults",                 /* TLB misses */
    "TLB faults with free",       /* TLB misses with no replacement */
    "TLB faults with replace",    /* TLB misses with replacement */
    "TLB invalidations",          /* TLB invalidations (number of times) */
    "TLB reloads",                /* TLB misses for pages stored in memory */
    "Page faults (zeroed)",       /* TLB misses requiring zero-filled page */
    "Page faults (disk)",         /* TLB misses requiring load from disk */
    "Page faults from ELF",       /* Page faults requiring load from ELF */
    "Page faults from swapfile",  /* Page faults requiring load from swapfile */
    "Swapfile writes"             /* Page faults requiring write on swapfile */
};
```

in order:

- **`vmstats_active`**: a flag that indicates whether statistics collection is active (i.e., the counters have been initialized).
- **_`vmstats_lock`_**: a spinlock for mutual exclusion access, necessary because this module (with its data structures) is shared among all processes and requires that increments be atomic.
- **_`vmstats_counts`_**: an array of counters, one for each defined statistic.
- **_`vmstats_names`_**: an array of strings, containing the names of the statistics to be collected, useful during the printing phase.

In the header (`vmstats.h`), the number of statistics (**`VMSTATS_NUM`**) and the enumeration of indices (**`VMSTAT_*`**) are also defined, which must correspond to the order of **`vmstats_names`**.

```C
#define VMSTATS_NUM 10

enum vmstats_counters {
    VMSTAT_TLB_MISS,
    VMSTAT_TLB_MISS_FREE,
    VMSTAT_TLB_MISS_REPLACE,
    VMSTAT_TLB_INVALIDATION,
    VMSTAT_TLB_RELOAD,
    VMSTAT_PAGE_FAULT_ZERO,
    VMSTAT_PAGE_FAULT_DISK,
    VMSTAT_PAGE_FAULT_ELF,
    VMSTAT_PAGE_FAULT_SWAPFILE,
    VMSTAT_SWAPFILE_WRITE
};
```
namely:

- **_`VMSTATS_NUM`_**: the number of statistics to collect;
- **_`vmstats_counters`_**: the names of the statistics to be collected, used as an index in **_`vmstats_counts`_** and **_`vmstats_names`_**, and **exposed externally** so they can be used when invoking the increment function.

#### ## Implementation

The functions implemented in this module have the following prototypes:

```C
void vmstats_init(void);  
void vmstats_increment(unsigned int stat_index);
void vmstats_show(void);
```

They perform the following tasks:

- **_`vmstats_init`_**: initializes the **_`vmstats_active`_** flag after zeroing out all counters in **_`vmstats_counts`_**. It is invoked at the bootstrap of the virtual memory manager.
- **_`vmstats_increment`_**: increments the statistic associated with the index provided as a parameter by one, performing the count.
- **_`vmstats_show`_**: prints the associated count value for each statistic, displaying any **warning messages** if the established relationships between the statistics are not respected. It is invoked at the shutdown of the virtual memory manager.

The initialization and increment operations are protected by the **`vmstats_lock`** because they write to shared data. Printing also reads shared data: to get a **consistent snapshot** of the counters, printing should acquire the lock (or copy the values under the lock and then proceed with printing) to avoid inconsistent reads if other threads are updating the counters simultaneously.

### Coremap

La coremap è una componente fondamentale per la gestione della memoria fisica all'interno del sistema di memoria virtuale. Funziona come un registro: ogni frame ha un proprio record che ne descrive lo stato, l'indirizzo virtuale associato e, nel caso delle pagine utente, il processo proprietario.

Questa struttura dati, quindi, permette di tenere traccia dello stato di ogni pagina in memoria fisica, quindi consentendo al sistema di sapere quali pagine sono in uso, quali sono libere e quali dovranno essere sostituite o recuperate dal disco.

Quando la memoria si esaurisce, la coremap guida la scelta di una pagina vittima (`current_victim_page`) da liberare o spostare su disco tramite meccanismi di swapping. In questo modo, kernel e processi utente condividono la memoria fisica in maniera controllata ed efficiente.

#### Strutture dati

La struttura dati utilizzata per la gestione della coremap è definita in coremap.h ed è la seguente:

```C
struct coremap_entry {
    coremap_entry_state entry_type; 
    unsigned long allocation_size;  
  
    unsigned long previous_allocated;   
    unsigned long next_allocated;   
  
    vaddr_t virtual_address;          
    addrspace_t *address_space;        
};
```

Questa struttura serve a rappresentare lo stato e le proprietà di una singola pagina di memoria fisica. Ogni campo ha un ruolo specifico:

- _entry_type_: indica lo stato attuale della pagina (occupata, non tracciata, libera), utilizzando la enum _coremap_entry_state_. Può assumere lo stato:

  * COREMAP_BUSY_KERNEL: la pagina è allocata per l'uso del kernel.
  * COREMAP_BUSY_USER: la pagina è allocata per l'uso utente.
  * COREMAP_UNTRACKED: la pagina non è ancora gestita dalla coremap.
  * COREMAP_FREED: la pagina è stata liberata e può essere riutilizzata.
- _allocation_size_: specifica la dimensione dell'allocazione, ovvero il numero di pagine contigue allocate. Questo è particolarmente rilevante per le allocazioni del kernel, che possono richiedere blocchi di pagine contigue.
- _previous_allocated_ e _next_allocated_:  fungono da puntatori per una lista collegata delle pagine allocate. Vengono utilizzati per implementare una strategia FIFO (First-In-First-Out) per la sostituzione delle pagine, facilitando il tracking delle pagine in ordine di allocazione.
- _virtual_address_:  memorizza l'indirizzo virtuale associato alla pagina. È particolarmente importante per le pagine utente, dove il sistema deve mappare l'indirizzo virtuale dell'utente alla pagina fisica corrispondente.
- _address_space_:  punta allo spazio di indirizzamento (address space) a cui è allocata la pagina. È utilizzato per identificare quale processo utente sta utilizzando la pagina.

#### Implementazione

L'implementazione della coremap è fondamentale per la gestione della memoria all'interno del sistema operativo. I seguenti prototipi sono definiti per gestire l'inizializzazione, l'allocazione, la deallocazione e lo shutdown della coremap:

&nbsp;&nbsp;

```C
void coremap_init(void);    
void coremap_shutdown(void);  
vaddr_t alloc_kpages(unsigned npages); 
void free_kpages(vaddr_t addr);   
paddr_t alloc_user_page(vaddr_t vaddr); 
void free_user_page(paddr_t paddr); 
```

##### Inizializzazione e Terminazione

- _`coremap_init()`_: funzione che inizializza la coremap, allocando la memoria necessaria per gestire tutte le pagine di memoria fisica disponibili. Imposta l'entry_type come `COREMAP_UNTRACKED`, indicando che le pagine non sono ancora gestite, e tutte gli altri elementi della coremap_entry a un valore di default.
- _`coremap_shutdown()`_: funzione responsabile dell'arresto e della pulizia della coremap, liberando la memoria allocata e disattivando la coremap quando il sistema non ne ha più bisogno.

##### Allocazione e Deallocazione pagine - Kernel

- _`alloc_kpages(unsigned npages)`_: funzione che gestisce l'allocazione delle pagine per il kernel. Tenta di allocare _npages_ contigue, restituendo l'indirizzo virtuale del primo blocco. Se non ci sono pagine libere sufficienti, il sistema tenta di "rubare" memoria richiamando la funzione _ram_stealmem()_, fornita di default da os161 in ram.c, la quale ritorna l'indirizzo fisico di un frame che non è stato ancora utilizzato.
- _`free_kpages(vaddr_t addr)`_: funzione che libera una serie di pagine allocate al kernel a partire dall'indirizzo che viene passato, segnandole come COREMAP_FREED nella coremap, rendendole disponibili per future allocazioni.

##### Allocazione e Deallocazione pagine - Processi utente

- _`alloc_user_page(vaddr_t vaddr)`_: funzione che gestisce l'allocazione delle pagine per i processi utente. Cerca prima di utilizzare pagine libere e, se necessario, sostituisce una pagina esistente usando una strategia di sostituzione FIFO. Se una pagina viene sostituita, la funzione interagisce con lo swapfile per gestire il trasferimento della pagina vittima al disco. Inoltre è fondamentale, dal punto di vista implementativo, identificare il segmento che contiene la pagina selezionata come "vittima". Questo passaggio è essenziale per poter marcare come "swapped" l'entry della corretta page table corrispondente all'indirizzo virtuale e per salvare l'offset dello swapfile dove la pagina è stata memorizzata. La ricerca del segmento viene effettuata tramite la funzione
  `ps_t *as_find_segment_coarse(addrspace_t *as, vaddr_t vaddr)` definita in _addrspace.h_.
- _`free_user_page(paddr_t paddr)`_: funzione che libera le pagine allocate ai processi utente, rimuovendo la pagina dalla coda di allocazione e segnandola come COREMAP_FREED nella coremap.

### Swapfile

Lo swapfile è un'area del disco che il sistema operativo utilizza come estensione della memoria fisica del sistema. Quando per esempio la memoria RAM è piena e, ad esempio, serve spazio per nuove pagine, il sistema può spostare (swap out) alcune pagine dalla memoria al disco, all'interno del file di swap (swapfile), liberando così della memoria. Le pagine inserite all'interno dello swapfile possono poi essere recuperate tramite operazioni di swap in. 

La gestione tramite swapfile è efficace poiché permette di estendere la memoria disponibile senza interrompere l’esecuzione dei processi. Internamente, il sistema utilizza una bitmap per tenere traccia degli slot liberi e occupati nello swapfile, così da sapere dove memorizzare o recuperare una pagina.

#### Implementazione

L'implementazione dello swapfile prevede diverse funzioni per la gestione dello spazio di swap e il trasferimento delle pagine tra memoria fisica e disco. Lo swapfile è limitato a 9 MB (dimensione definita in _swapfile.h_) e se a tempo di esecuzione viene richiesto uno spazio di swap maggiore, il sistema panica indicando la violazione. I prototipi delle funzioni principali sono:

```C
int swap_init(void);
int swap_out(paddr_t page_paddr, off_t *ret_offset);
int swap_in(paddr_t page_paddr, off_t swap_offset);
void swap_free(off_t swap_offset);
void swap_shutdown(void);
```

##### Inizializzazione

- _`swap_init()`_: funzione che inizializza lo swapfile e crea una bitmap utilizzata per tracciare quali slot di swap sono liberi o occupati. La bitmap contiene un bit per ogni pagina che può essere memorizzata nello swapfile, quindi il numero totale di bit corrisponde al numero di page-slot disponibili.

##### Operazioni di swapping

- _`swap_out(paddr_t page_paddr, off_t *ret_offset)`_: funzione che scrive una pagina dalla memoria fisica al file di swap. Il parametro _page_paddr_ indica l'indirizzo fisico della pagina da spostare su disco. La funzione restituisce l'offset nel file di swap dove la pagina è stata memorizzata, permettendo di recuperarla in seguito. 
- _`swap_in(paddr_t page_paddr, off_t swap_offset)`_: funzione che legge una pagina dal file di swap e la ripristina nella memoria fisica. Il parametro _swap_offset_ indica l'offset nel file di swap da cui recuperare la pagina.

##### Pulizia e Terminazione

- _`swap_free(off_t swap_offset)`_: funzione che libera lo spazio nel file di swap associato ad una pagina che non è più necessaria. Il parametro _swap_offset_ specifica l'offset della pagina nel file di swap da liberare.
- _`swap_shutdown()`_: funzione che chiude e libera le risorse associate allo swapfile quando il sistema non ne ha più bisogno. Chiude il file di swap e rilascia la memoria utilizzata dalla bitmap.

### Modifiche ad altri file

Di seguito si riportano le modifiche (minoritarie, ma necessarie) effettuate ad altri file del kernel di os161, già esistenti nella versione di partenza.

#### trap.c

trap.c rappresenta il modulo che gestisce qualunque eccezione prodotto dall'hardware. 
Ogni volta che la CPU incontra una situazione che non può risolvere autonomamente, il controllo viene trasferito al kernel tramite exception.s, che costruisce un trapframe e richiama mips_trap().

A differenza di DUMBVM, il modello con Paging introduce una gestione molto più robusta delle eccezioni. Nel sistema base (DUMBVM), un errore di memoria dell'utente porta sempre al panic del kernel, quindi a un crash totale del sistema. 

Con l'implementazione del paging, invece, trap.c inserisce:
- le eccezioni di tipo TLB (EX_TLBL, EX_TLBS, EX_MOD) vengono inoltrate a vm_fault().
- se il fault è gestibile, il kernel aggiorna la TLB e il processo riprende normalmente,
- se il fault non è recuperabile, il kernel non va in panic, ma termina correttamente solo il processo coinvolto tramite sys__exit(), liberando le risorse e continuando a eseguire gli altri processi.
  
Tale comportamento è implementato nella funzione _kill_curthread_, che in caso di TLB miss o di tentativo di scrittura su una pagina marcata come read-only stampa un messaggio di errore e invoca direttamente sys__exit(). Questo percorso viene attivato quando vm_fault() restituisce un valore non nullo, indicando un accesso a memoria invalido.

In questo modo il sistema evita un crash completo e consente sia l’esecuzione di ulteriori test sia la corretta terminazione dell’ambiente con il comando _q_, mantenendo la possibilità di registrare le statistiche richieste da test come _faulter_.

Tale modifica è valida solo quando l'opzione condizionale _OPT_PAGING_ è abilitata.

#### runprogram.c

In questa implementazione, è stata aggiunta una modifica con un flag condizionale (utilizzando #if !OPT_PAGING) per determinare se il file rimane aperto o viene chiuso subito dopo il caricamento dell'eseguibile. Se l'opzione di paging (OPT_PAGING) è disabilitata, il file viene chiuso immediatamente. Altrimenti, il file rimane aperto per essere chiuso successivamente durante la distruzione dello spazio di indirizzamento chiamando la _as_destroy_. Questa modifica è stata introdotta per supportare il loading dinamico, che necessita dell'accesso continuo al file eseguibile durante l'esecuzione del programma.

&nbsp;

#### loadelf.c

In questa implementazione, il codice è stato modificato per supportare il loading dinamico, che consente di caricare pagine dell'eseguibile in memoria solo quando è abilitata l'opzione condizionale OPT_PAGING. In tal caso, _as_define_region_ viene chiamata con parametri aggiuntivi che includono l'offset del file, la dimensione in memoria, la dimensione del file e il puntatore al file. Questo consente alla funzione di gestire le regioni di memoria in modo da supportare la paginazione a richiesta.

La funzione _as_prepare_load_ viene chiamata per preparare il caricamento del programma nello spazio di indirizzamento. Tuttavia, se la paginazione a richiesta è attiva, il caricamento effettivo delle pagine dei segmenti in _load_segment_ non viene eseguito in questa fase.

#### main.c

All'interno della funzione _boot_ è stata inserita la chiamata a _vm_shutdown_, per effettuare la terminazione del gestore della memoria virtuale permettendo, tra l'altro, la visualizzazione delle statistiche sul terminale; tale invocazione avviene solo quando l'opzione condizionale _OPT_PAGING_ è abilitata.

## Test

Per verificare il corretto funzionamento del sistema, abbiamo utilizzato i test già presenti all'interno di os161, scegliendo quelli adatti per ciò che è stato sviluppato:

- _palin_: effettua un semplice controllo su una stringa di 8000 caratteri, senza stressare la VM; non provoca replacements del TLB né swap in di pagine;
- _matmult_: effettua un prodotto matriciale (controllando il risultato ottenuto con quello atteso), occupando molto spazio in memoria e stressando maggiormente la VM rispetto al precedente;
- _sort_: ordina un array di grandi dimensioni usando l'algoritmo _quick sort_;
- _zero_: verifica che le aree di memoria da azzerare in allocazione siano correttamente azzerate (si ignora il controllo effettuato sulla syscall _sbrk_);
- _faulter_: verifica che l'accesso illegale ad un'area di memoria produca l'interruzione del programma;
- _ctest_: effettua l'attraversamento di una linked list;
- _huge_: alloca e manipola un array di grandi dimensioni.

Per assicurarci che le funzioni basilari del kernel fossero già correttamente implementate, abbiamo eseguito i kernel tests seguenti:

- _at_: gestione degli array;
- _at2_: come il precedente, ma con array di grandi dimensioni;
- _bt_: gestione della bitmap;
- _km1_: verifica della kmalloc;
- _km2_: come il precedente, ma in condizioni di stress.

Di seguito si riportano le statistiche registrate per ogni test: ognuno è stato eseguito una volta sola, per poi effettuare lo shutdown del sistema.

&nbsp;

&nbsp;

&nbsp;

&nbsp;

&nbsp;

&nbsp;

&nbsp;

| Nome test | TLB faults | TLB faults (free) | TLB faults (replace) | TLB invalidations | TLB reloads | Page faults (zeroed) | Page faults (disk) | Page faults (ELF) | Page faults (swapfile) | Swapfile writes |
| :-------: | :--------: | :---------------: | :------------------: | :---------------: | :---------: | :------------------: | :----------------: | :---------------: | :--------------------: | :-------------: |
|   palin   |   13979  |       13979     |          0          |       7809    |    13974    |          1          |         4         |         4         |           0           |        0        |
|  matmult  |    4355    |       4336       |          19          |       1230       |    3547f    |         380         |        428        |         3         |          425          |       733       |
|   sort   |    7052    |       7014       |          38          |       3144       |    5316    |         289         |        1447        |         4         |          1443          |      1661      |
|   zero   |    143    |        143        |          0          |        139        |     137     |          3          |         3         |         3         |           0           |        0        |
|  faulter  |     61     |        61        |          0          |        131     |     58     |          2          |         1         |         1         |           0           |        0        |
|   ctest   |   248591   |      248579      |          12          |      249633      |   124707   |         257         |       124707       |         3         |         124704         |     124889     |
|   huge   |    7459    |       7441       |          18          |       6752       |    3880    |         512         |        3067        |         3         |          3064          |      3506      |
