# Progetto OS161: C1 - paging

## Introduzione

Il progetto realizzato consiste nello sviluppo di un sistema di gestione della memoria virtuale basato su **demand paging** e **caricamento dinamico delle pagine**, identificato all’interno del codice con il nome *pagevm*.

Alla configurazione originaria di **DUMBVM** sono stati aggiunti i file previsti dalla traccia del progetto, insieme al modulo pagevm.c (e al relativo header), che implementa le principali funzionalità di gestione della memoria — descritte in dettaglio nelle sezioni successive.

L’implementazione segue la variante **C1.1**, nella quale ogni processo mantiene una propria **page table indipendente**, con le relative strutture dati e meccanismi illustrati nei paragrafi che seguono.

## Composizione e suddivisione carichi di lavoro

Il carico di lavoro è stato suddiviso in maniera netta tra i componenti del gruppo, utilizzando una repository condivisa su Github:

- Alessia Cancemi (s347156): address space e gestore della memoria, modifica a file già esistenti in *DUMBVM*;
- Gabriele Raffaele (s331156): segmenti, page table, astrazione per il TLB con wrapper per funzioni già esistenti;
- Giuseppe Vacante (s332155): coremap e gestione dello swapfile, statistiche per il TLB

Ogni componente del gruppo ha gestito in modo autonomo l'implementazione dei moduli, compresa la cura della documentazione e della propria parte di report, dopo aver concordato inizialmente l'interfaccia definita negli header file e le dipendenze tra essi.

La comunicazione è avvenuta in modalità ibrida: principalmente tramite videochiamate settimanali della durata di 2–3 ore, durante le quali si è discusso il lavoro svolto e pianificato quello successivo, ma anche attraverso momenti di confronto in presenza quando necessario.

## Architettura del progetto

L’implementazione segue una struttura riconducibile a una **layered architecture**: ogni modulo fornisce astrazioni a un livello specifico e le dipendenze seguono una direzione pressoché unidirezionale.

La descrizione dei moduli è quindi organizzata in base al loro livello di astrazione:

- **Livello alto**: comprende i moduli che si interfacciano con componenti già presenti nel sistema, come *runprogram.c*, *loadelf.c*, *main.c* e *trap.c.*
- **Livelli intermedi**: qui si collocano i servizi che supportano la gestione della memoria virtuale. I segmenti e la page table costituiscono dipendenze dirette e indirette dell’address space; la coremap, così come lo swapfile, fornisce funzionalità utilizzate sia da questi moduli intermedi sia da quelli di livello superiore.
- **Moduli ausiliari**: includono l’astrazione del TLB, impiegata da diversi componenti per accedere alle sue operazioni, e il modulo per le statistiche, che espone esclusivamente funzioni di interfaccia per la raccolta dei dati.

## Documentazione

L’intero sottosistema di memoria (VM) del kernel è stato documentato utilizzando **Doxygen** e **Graphviz**.La documentazione include:

- mappatura delle funzioni principali
- diagrammi delle dipendenze
- descrizione delle strutture dati
- panoramica dei moduli del VM system

La documentazione è consultabile aprendo il file  **[doc_doxygen/html/index.html](./doc_doxygen/html/index.html)** tramite browser.

<p align="center">
  <img src="./doc_example.png" alt="Esempio di documentazione Doxygen" width="70%">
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

### Segmento

Un processo ha uno spazio di indirizzamento costituito da diversi segmenti, che sono aree di memoria aventi una semantica comune; nel nostro caso, essi sono tre:

- codice: contiene il codice dell'eseguibile, è read-only;
- dati: contiene le variabili globali, è read-write;
- stack: contiene gli stack frame delle funzioni chiamate durante l'esecuzione del processo, è read-write.

Essi non sono necessariamente contigui in memoria fisica, pertanto la soluzione adottata è la realizzazione di una page table per ognuno di essi; il numero di pagine necessarie è calcolato a valle della lettura dell'eseguibile, tranne che nel caso dello stack, in cui è costante.

#### Strutture dati

La struttura dati che rappresenta il singolo segmento è definita in _segment.h_ ed è la seguente:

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

I campi hanno il significato seguente:

- _permissions_: permessi associati al segmento, definiti dal tipo enumerativo:

```C
typedef enum {
    PAGE_RONLY,     /* 0: read-only */
    PAGE_RW,        /* 1: read-write */
    PAGE_EXE,       /* 2: executable */
    PAGE_STACK      /* 3: stack */
} seg_permissions_t;
```

- _seg_size_bytes_: dimensione del segmento nell'eseguibile, in bytes;
- _file_offset_: offset del segmento all'interno dell'eseguibile;
- _base_vaddr_: indirizzo virtuale iniziale del segmento;
- _num_pages_: numero di pagine occupate dal segmento, in memoria;
- _seg_size_words_: memoria occupata dal segmento, considerando le parole intere;
- _elf_vnode_: puntatore al vnode del file eseguibile a cui il segmento appartiene;
- _page_table_: puntatore alla page table associata al segmento

con il vincolo che _seg_size_bytes_ ≤ _seg_size_words_; inoltre, nel caso in cui la dimensione effettiva del segmento sia inferiore alla memoria che esso occupa, il residuo viene completamente azzerato.

#### Implementazione

Le funzioni di questo modulo si occupano di svolgere operazioni a livello segmento, eventualmente agendo da semplici wrapper per funzioni di livello inferiore. Esse sono utilizzate all'interno dei moduli _addrspace_ o _pagevm_; i prototipi sono i seguenti:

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

##### Creazione e distruzione

Si utilizzano le funzioni:

- _seg_create_: crea un nuovo segmento, allocando la memoria necessaria mediante _kmalloc_ e azzerandone tutti i campi, viene invocata alla creazione di un address space;
- _seg_destroy_: distrugge il segmento dato, liberando anche la memoria detenuta dalla propria page table, viene invocata alla distruzione dell'address space a cui il segmento appartiene.

##### Definizione, preparazione e copia

Si utilizzano le funzioni:

- _seg_define_: definisce il valore dei campi del segmento dato, utilizzando i parametri passati dal chiamante (ovvero _as_define_region_); essi non includono informazioni riguardanti la page table, che viene definita in seguito; tale funzione è utilizzata solo per le regioni di codice e dati, non per lo stack;
- _seg_define_stack_: come la precedente, ma utilizzata solo per lo stack e invocata da _as_define_stack_; per la natura dello stack:

  * esso non esiste all'interno del file, pertanto offset e dimensione nel file sono campi azzerati;
  * il numero di pagine è definito dalla costante _PAGEVM_STACKPAGES_, pari a 18;
  * la dimensione occupata in memoria (parole intere) è legata direttamente al numero di pagine, secondo la costante _PAGE_SIZE_;
  * il puntatore al vnode è _NULL_, in quanto non è necessario mantenere tale informazione: essa è utilizzata, nel caso delle altre regioni, per caricare pagine in memoria dall'eseguibile, cosa che non avviene nel caso dello stack.

  Essa effettua anche l'allocazione della page table, per coerenza con il pattern seguito nella configurazione _DUMBVM_, in cui la funzione di preparazione non viene invocata sul segmento di stack.
- _seg_prepare_: utilizzata per allocare la page table relativa ai segmenti codice e dati, invocata una volta per ognuno dei segmenti, all'interno di _as_prepare_load_;
- _seg_copy_: effettua la copia in profondità di un segmento dato in un segmento destinazione, invocata in _as_copy_; si avvale dell'analoga funzione del modulo _pt_ per la copia della page table.

##### Operazioni di traduzione indirizzi

Si utilizzano le funzioni:

- _seg_get_paddr_: ottiene l'indirizzo fisico di una pagina di memoria, dato l'indirizzo virtuale che ha causato una TLB miss; è invocata da _vm_fault_, in seguito ad una TLB miss; utilizza direttamente la funzione analoga del modulo _pt_;
- _seg_add_pt_entry_: aggiunge alla page table la coppia (indirizzo virtuale, indirizzo fisico), passati come parametri, utilizzando l'analoga funzione del modulo _pt_; viene invocata in _vm_fault_, in seguito ad una TLB miss.

##### Loading (dinamico) di una pagina dall'eseguibile

Si utilizza la funzione _seg_load_page_, che costituisce buona parte della complessità di questo modulo e consente, di fatto, di implementare il loading dinamico delle pagine del programma dall'eseguibile. Dato il segmento associato, l'obiettivo è caricare in memoria la pagina associata ad un indirizzo virtuale (posto che essa non fosse né residente in memoria né _swapped_), ad un indirizzo fisico già opportunamente ricavato (e passato come parametro).

La pagina richiesta è rappresentata da un indice all'interno dell'eseguibile, calcolato a partire dal campo _base_vaddr_ del segmento; si possono presentare tre casi distinti:

- **prima pagina**: la pagina richiesta è la prima dell'eseguibile, il cui offset all'interno della pagina stessa potrebbe non essere nullo (ovvero, l'indirizzo virtuale di inizio dell'eseguibile potrebbe non essere _page aligned_) e, per semplicità, si mantiene tale offset anche a livello fisico, effettuando il caricamento della prima pagina anche se solo parzialmente occupata dall'eseguibile; ci sono due sottocasi possibili:

  * l'eseguibile termina nella pagina corrente;
  * l'eseguibile occupa anche altre pagine,

  tramite cui si determina quanti byte leggere dall'ELF file.
- **ultima pagina**: la pagina richiesta è l'ultima dell'eseguibile, di conseguenza il caricamento avviene ad un indirizzo _page aligned_, mentre l'offset all'interno dell'ELF file viene calcolato a partire dal numero di pagine totali e dall'offset all'interno della prima pagina; ci sono due sottocasi possibili:

  * l'eseguibile termina nella pagina corrente;
  * l'eseguibile termina in una pagina precedente, ma la pagina corrente è ancora occupata: ciò è dovuto al fatto che un file eseguibile ha una _filesize_ (rappresentata in _ps_t_ da _seg_size_bytes_) e una _memsize_ (rappresentata in _ps_t_ da _seg_size_words_) che potrebbero differire, con la prima minore o uguale alla seconda; in tal caso, l'area di memoria occupata (ma non valorizzata) deve essere azzerata,

  e, in particolare, nel secondo caso non si leggono byte dall'ELF file.
- **pagina intermedia**: il caricamento è analogo al caso precedente, a livello di offset nell'ELF file e di indirizzo fisico, ma si delineano tre sottocasi possibili, per quanto riguarda il numero di byte da leggere:

  * l'eseguibile termina in una pagina precedente;
  * l'eseguibile termina nella pagina corrente;
  * l'eseguibile occupa anche pagine successive,

  i quali sono gestiti analogamente alle due situazioni precedenti.

Dopo aver definito i tre parametri del caricamento, ovvero:

- _load_paddr_: indirizzo fisico in memoria a cui caricare la pagina;
- _load_len_bytes_: numero di byte da leggere;
- _elf_offset_: offset di inizio lettura all'interno del file eseguibile,

si azzera la regione di memoria deputata ad ospitare la pagina, per poi effettuare la lettura, seguendo il pattern dato dalle operazioni:

- _uio_kinit_ per effettuare il setup delle strutture dati _uio_ e _iovec_;
- _VOP_READ_ per effettuare l'operazione di lettura vera e propria.

Vengono inoltre effettuati:

- controlli sul risultato dell'operazione di lettura, per ritornare al chiamante eventuali errori;
- verifica sul parametro _load_len_bytes_, per fini statistici: se esso è nullo, si registra un page fault relativo ad una pagina azzerata, altrimenti riguarda una pagina da caricare dall'eseguibile (e dal disco).

##### Operazioni di swapping

Si utilizzano le funzioni:

- _seg_swap_out_: segna come _swapped out_ la pagina corrispondente all'indirizzo virtuale passato, mediante l'analoga funzione del modulo _pt_; è invocata da _allocate_user_page_ all'interno del modulo _coremap_, all'interno del quale si effettua fisicamente lo swap out del frame;
- _seg_swap_in_: effettua le operazioni di swap in del frame corrispondente all'indirizzo virtuale fornito, supponendo che la pagina fosse in stato di _swapped_:
  * ottiene l'offset nello swapfile, a partire dal contenuto della page table alla entry opportuna;
  * effettua fisicamente l'operazione di swap in del frame, utilizzando l'indirizzo fisico fornito;
  * utilizza l'analoga funzione del modulo _pt_ per inserire la corrispondenza (indirizzo virtuale, indirizzo fisico) nella entry opportuna.

### Page table

Come detto in precedenza, sono presenti tre page table per ogni processo, una per ognuno dei tre segmenti che li costituiscono; per questa ragione, non sono necessarie forme di locking, in quanto la page table non è una risorsa condivisa tra diversi processi, ma propria di un singolo processo.

#### Strutture dati

La struttura dati utilizzata per rappresentare la page table è definita in _pt.h_ ed è la seguente:

```C
typedef struct {
    unsigned long num_pages;
    vaddr_t base_vaddr;
    paddr_t *page_buffer;
} pt_t;
```

i cui campi hanno il significato seguente:

- _num_pages_: numero di pagine all'interno della page table;
- _base_vaddr_: indirizzo virtuale iniziale della page table, corrisponde con l'indirizzo virtuale di base del segmento e serve per calcolare la pagina di appartenenza di un indirizzo virtuale richiesto;
- _page_buffer_: vettore di indirizzi fisici delle pagine rappresentate, allocato dinamicamente in fase di creazione della page table.

Ogni entry della page table (ovvero ogni singolo elemento del buffer di pagine) può assumere i seguenti valori:

- _PT_EMPTY_ENTRY_ (0): poiché 0 non è un indirizzo fisico valido (è occupato dal kernel), viene utilizzato per indicare una entry vuota, ovvero una pagina non ancora caricata in memoria;
- _PT_SWAPPED_ENTRY_ (1) + swap offset: poiché 1 non è un indirizzo fisico valido (è occupato dal kernel), viene utilizzato per indicare una pagina di cui è stato effettuato swap out; dei 31 bit rimanenti, i meno significativi vengono utilizzati per rappresentare l'offset della pagina nello swapfile (esso ha dimensione 9 MB, pertanto sarebbero sufficienti 24 bit); il contenuto di queste entries non interferisce con gli indirizzi fisici validi in quanto e la CPU lavora con indirizzi multipli di 4;
- altri valori: in questo caso è presente un indirizzo fisico valido per la pagina, ovvero essa è presente in memoria e non è avvenuto un page fault.

Per poter ricavare in modo semplice l'indice della entry nel buffer, a partire da un indirizzo virtuale, il buffer è stato realizzato in modo che ogni entry occupi un'intera pagina: ciò occupa più memoria, ma semplifica notevolmente lo svolgimento di quasi tutte le operazioni effettuate sulla page table, in quanto ricavare l'indice a partire da un indirizzo virtuale è necessario in molte di esse.

#### Implementazione

Le funzioni di gestione della page table, come nel caso dei segmenti, si suddividono in diversi gruppi a seconda del compito che svolgono. I prototipi, definiti nel file _pt.h_, sono i seguenti:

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

##### Creazione e copia

Si utilizzano le funzioni:

- _pt_create_: alloca una nuova page table, definendo il numero di pagine e l'indirizzo virtuale di partenza, passati come parametri; il buffer utilizzato per la paginazione è allocato e azzerato, utilizzando la costante _PT_EMPTY_ENTRY_, in quanto inizialmente la page table è (concettualmente) vuota;
- _pt_copy_: copia il contenuto di una page table in una nuova, allocata all'interno della funzione; è utilizzato soltanto nel contesto della copia di un address space, invocata da _seg_copy_.

##### Cancellazione e distruzione

Si utilizzano le funzioni:

- _pt_clear_content_: effettua i side effects della cancellazione del contenuto della page table su swapfile e memoria fisica:

  * se una entry è _swapped_, la elimina dallo swapfile;
  * se una entry è in memoria, libera la memoria fisica,

  ed è utilizzata in fase di distruzione di un address space, invocata da _seg_destroy_;
- _pt_destroy_: rilascia le risorse di memoria detenute dalla page table, inclusi i buffer contenuti all'interno; come la precedente, è utilizzata in fase di distruzione di un address space ed è invocata da _seg_destroy_.

##### Operazioni di traduzione indirizzi

Si utilizzano le funzioni:

- _pt_get_entry_: ottiene l'indirizzo fisico di una pagina a partire dall'indirizzo virtuale; in particolare, ritorna le costanti:
  * _PT_EMPTY_ENTRY_ se l'indirizzo virtuale appartiene ad una pagina non memorizzata e non _swapped_;
  * _PT_SWAPPED_ENTRY_ se l'indirizzo virtuale appartiene ad una pagina _swapped_;
- _pt_add_entry_: inserisce un indirizzo fisico nella entry corrispondente all'indirizzo virtuale; entrambi sono passati come parametri e, in particolare, l'indirizzo fisico è opportunamente ricavato e fornito dal chiamante.

##### Operazioni di swapping

Si utilizzano le funzioni:

- _pt_swap_out_: segna come _swapped_ la entry corrispondente all'indirizzo virtuale fornito; utilizzando la costante _PT_SWAPPED_MASK_, memorizza anche l'offset nello swapfile della pagina a cui l'indirizzo virtuale appartiene;
- _pt_swap_in_: duale alla precedente, è di fatto solo un wrapper per _pt_add_entry_, in quanto necessita solo della scrittura di un nuovo indirizzo fisico in corrispondenza della entry relativa alla pagina a cui appartiene l'indirizzo virtuale dato;
- _pt_get_swap_offset_: dato un indirizzo virtuale, ricava l'offset nello swapfile della pagina a cui esso appartiene, attraverso i 31 bit più significativi della entry corrispondente; è utilizzata durante l'operazione di swap in, invocata da _seg_swap_in_.

&nbsp;

### TLB

Il modulo _vm_tlb.c_ (con il relativo header file) contiene un'astrazione per la gestione e l'interfaccia con il TLB: non vengono aggiunte strutture dati, ma solo funzioni che svolgono funzione di wrapper (o poco più) rispetto alle funzioni di lettura/scrittura già esistenti, oltre alla gestione della politica di replacement.

#### Implementazione

Le funzioni implementate in questo modulo hanno i prototipi seguenti:

```C
void vm_tlb_invalidate_entries(void);
void vm_tlb_reset_current_victim(void);
uint64_t vm_tlb_peek_victim(void);
void vm_tlb_write(vaddr_t vaddr, paddr_t paddr, unsigned char dirty);
```

e svolgono i compiti seguenti:

- _vm_tlb_invalidate_entries_: invalida tutte le entries del TLB, utilizzando le apposite maschere definite in _mips/tlb.h_; è invocata da _as_activate_, ovvero all'inizio del processo e ad ogni context switching;
- _vm_tlb_reset_current_victim_: resetta a 0 la posizione della vittima dell'algoritmo round-robin, usato per gestire il replacement; è invocata da _vm_bootstrap_, durante il bootstrap del sistema operativo;
- _vm_tlb_peek_victim_: effettua una lettura nel TLB (mediante la funzione _tlb_read_), della entry corrispondente alla vittima corrente; è utilizzata per verificare che la vittima corrente sia una entry valida o meno, per fini statistici, in seguito a TLB miss;
- _vm_tlb_write_: scrive la coppia (_vaddr_, _paddr_), all'interno della entry corrispondente alla vittima corrente (che a sua volta può essere una entry valida o meno), utilizzando la funzione _tlb_write_; la posizione della vittima è ricavata attraverso la funzione _vm_tlb_get_victim_round_robin_, che incrementa di un'unità (in modo circolare) l'indice della vittima, per poi ritornare quella corrente, eseguendo di fatto l'algoritmo di replacement; è invocata in seguito ad una TLB miss, in assenza di altri errori. Inoltre, se l'indirizzo virtuale appartiene ad una pagina con permesso di scrittura, viene settato il _dirty bit_, il quale (nel TLB di os161) indica se la entry corrispondente contiene l'indirizzo di una pagina _writable_.

Le funzioni _tlb_read_ e _tlb_write_ sono implementate direttamente in linguaggio assembly e i loro prototipi sono definiti nel file _mips/tlb.h_.

### Statistiche

Il modulo _vmstats.c_ (con il relativo header file) contiene le strutture dati e le funzioni per la gestione delle statistiche relative al gestore della memoria.

#### Strutture dati

Le strutture utilizzate dal modulo sono dichiarate in `vmstats.c` (per favorire l'information hiding) e servono a registrare diversi contatori relativi al sottosistema di memoria. In particolare:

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

nell'ordine:

- `vmstats_active`: flag che indica se la raccolta delle statistiche è attiva (i contatori sono stati inizializzati);
- _`vmstats_lock`_: spinlock per l'accesso in mutua esclusione, necessario in quanto tale modulo (con le sue strutture dati) è condiviso a tutti i processi e richiede che gli incrementi siano indipendenti;
- _`vmstats_counts`_: vettore di contatori, uno per ogni statistica definita;
- _`vmstats_names`_: vettore di stringhe, contenenti i nomi delle statistiche da collezionare, utile in fase di stampa.

Nell'header (`vmstats.h`) sono inoltre definiti il numero di statistiche (`VMSTATS_NUM`) e l'enumerazione degli indici (`VMSTAT_*`) che devono corrispondere all'ordine di `vmstats_names`.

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

ovvero:

- _`VMSTATS_NUM`_: il numero di statistiche da collezionare;
- _`vmstats_counters`_: i nomi delle statistiche da collezionare, utilizzati come indice in _`vmstats_counts`_ e _`vmstats_names`_, esposti all'esterno per poter essere utilizzati nell'invocazione della funzione di incremento

#### Implementazione

Le funzioni implementate in questo modulo hanno i prototipi seguenti:

```C
void vmstats_init(void);  
void vmstats_increment(unsigned int stat_index);
void vmstats_show(void);
```

Esse svolgono i compiti seguenti:

- _`vmstats_init`_: inizializza il flag _`vmstats_active`_, dopo aver azzerato tutti i contatori in _`vmstats_counts`_; viene invocata al bootstrap del gestore della memoria virtuale;
- _`vmstats_increment`_: incrementa di un'unità la statistica associata all'indice fornito come parametro, effettuando il conteggio;
- _`vmstats_show`_: stampa, per ogni statistica, il valore di conteggio associato, mostrando eventuali messaggi di warning qualora le relazioni presenti tra le statistiche non fossero rispettate; viene invocata allo shutdown del gestore della memoria virtuale.

Le operazioni di inizializzazione e incremento sono protette dal `vmstats_lock` perché scrivono su dati condivisi. Anche la stampa legge dati condivisi: per ottenere uno snapshot coerente dei contatori la stampa dovrebbe acquisire il lock (o copiare i valori sotto lock e poi procedere alla stampa), così da evitare letture inconsistenti se altri thread stanno aggiornando i contatori contemporaneamente.

### Coremap

La coremap è una componente fondamentale per la gestione della memoria fisica all'interno del sistema di memoria virtuale. Funziona come un registro: ogni frame ha la sua entry, che indica se la pagina è usata dal kernel o da un processo utente, se è libera, a quale indirizzo virtuale è associata e, nel caso delle pagine utente, a quale address space appartiene.

Questa struttura permette al sistema di sapere in ogni momento quali frame sono disponibili e quali no, evitando ricerche disordinate o scansioni inutili. Inoltre, quando la RAM si riempie, la coremap è anche il punto da cui parte la scelta della **pagina vittima** da rimpiazzare: tramite una piccola coda FIFO interna, il sistema individua la pagina “più vecchia” tra quelle allocate dai processi e la prepara allo swap-out.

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

- _`coremap_init()`_: funzione che inizializza la coremap calcolando il numero totale di frame fisici (`total_ram_frames` tramite `ram_getsize()`), allocando l’array di **`coremap_entry`** e impostando ogni entry con `entry_type = COREMAP_UNTRACKED` e valori di default per gli altri campi. In questa fase vengono inizializzati anche i riferimenti per la gestione della coda FIFO (`invalid_reference`, `current_victim_page`, `last_allocated_page`). Infine, sotto protezione di `coremap_lock`, viene impostato il flag `is_coremap_initialized = true`, in modo che le altre funzioni possano verificare se la coremap è attiva.
- _`coremap_shutdown()`_: funzione che disattiva la coremap impostando **`is_coremap_initialized` a 0 sotto *`coremap_lock` e rilascia la memoria allocata per l’array** `coremap`. È pensata per essere chiamata in fase di shutdown del sottosistema di memoria, quando non ci sono più operazioni di allocazione in corso.

##### Allocazione e Deallocazione pagine - Kernel

- _`alloc_kpages(unsigned npages)`_: funzione che gestisce l'allocazione di un blocco di *npages* per il kernel. Internamente chiama `allocate_kernel_pages()`, che prova prima a usare frame liberati e tracciati dalla coremap (tramite `allocate_free_pages()` sotto `coremap_lock`). Se non trova spazio sufficiente, ricorre a `ram_stealmem()` protetta da `stealmem_lock`, prelevando memoria non ancora gestita. In caso di successo, se la coremap è attiva, le relative entry vengono marcate come `COREMAP_BUSY_KERNEL` e viene impostato `allocation_size` sulla prima pagina del blocco. Il valore restituito da `alloc_kpages()` è l’indirizzo virtuale in KSEG0 (ottenuto con `PADDR_TO_KVADDR`).
- _`free_kpages(vaddr_t addr)`_: funzione che libera un blocco di pagine kernel precedentemente allocato con `alloc_kpages()`. Converte l’indirizzo virtuale in fisico, ricava l’indice del primo frame nella coremap e, tramite `allocation_size` di quella entry, determina quante pagine devono essere rilasciate. La funzione delega a `free_pages()` il lavoro di marcare le entry come `COREMAP_FREED` e azzerare i campi `virtual_address` e `address_space`, operazione che avviene sotto `coremap_lock` per garantire consistenza.

##### Allocazione e Deallocazione pagine - Processi utente

- _`alloc_user_page(vaddr_t vaddr)`_: funzione che si occupa di allocare una singola pagina per un processo utente. Prima di tutto, tramite pagevm_can_sleep(), verifica di essere in un contesto in cui è lecito dormire. Poi chiama la funzione interna allocate_user_page(), che:

  1) recupera l’addrspace corrente (proc_getas()),
  2) prova ad ottenere un frame libero tramite allocate_free_pages(1, COREMAP_BUSY_USER, as, vaddr),
  3) se non ci sono frame liberi, tenta un’ultima volta con ram_stealmem(1) sotto stealmem_lock,
  4) se anche questo fallisce, entra nella logica di page replacement:
     * sotto page_replacement_lock legge gli indici current_victim_page e last_allocated_page,
     * individua il frame vittima a partire da current_victim_page,
     * chiama swap_out() passando l’indirizzo fisico della vittima per scriverne il contenuto nello swapfile e ottenere l’offset,
     * sotto coremap_lock usa as_find_segment_coarse() per trovare il segmento a cui appartiene la pagina vittima e chiama seg_swap_out() per aggiornare la page table (marcando la pagina come “swapped” e salvando l’offset),
     * riutilizza il frame vittima aggiornando virtual_address e address_space con i valori della nuova pagina,
     * sistema i puntatori previous_allocated e next_allocated in modo che la pagina appena allocata finisca in fondo alla coda FIFO,
     * aggiorna infine last_allocated_page e sposta current_victim_page sul prossimo elemento, sempre sotto page_replacement_lock.

  Nel caso più semplice (frame libero trovato subito), la funzione aggiorna la entry della coremap e inserisce la pagina in fondo alla lista, collegandola con previous_allocated/next_allocated e aggiornando last_allocated_page (e, se necessario, anche current_victim_page).
- _`free_user_page(paddr_t paddr)`_: funzione che libera una pagina utente a partire dal suo indirizzo fisico. Se la coremap è attiva, ricava l’indice del frame e verifica che `allocation_size` sia pari a 1 (come previsto per le pagine utente). Poi:

  1. sotto `page_replacement_lock` acquisisce una copia di `current_victim_page` e `last_allocated_page`,
  2. sotto `coremap_lock` rimuove la pagina dalla coda FIFO, aggiornando correttamente i link dei vicini (gestendo i casi in cui la pagina sia in testa, in coda o in mezzo alla lista) e azzera i campi `previous_allocated` e `next_allocated`,
  3. chiama `free_pages(paddr, 1)` per segnare il frame come `COREMAP_FREED`,
  4. aggiorna infine `current_victim_page` e `last_allocated_page` sulla base del nuovo stato della lista, sempre protetto da `page_replacement_lock`.

### Swapfile

Lo swapfile è un file su disco utilizzato come estensione della memoria fisica. Quando il sistema non ha più frame liberi e una pagina deve comunque essere allocata, il kernel seleziona una pagina vittima e la trasferisce nel file di swap (operazione di swap out ). In questo modo il frame fisico viene liberato e può essere usato per soddisfare la nuova richiesta. Se successivamente la pagina vittima viene nuovamente richiesta da un processo, il kernel la recupera dal disco tramite una operazione di swap in.

Dal punto di vista concettuale, il ruolo dello swapfile è duplice:

1. **Fornire spazio aggiuntivo** quando la RAM è insufficiente.
2. **Conservare in modo persistente** il contenuto delle pagine vittime, in modo da poterle ricaricare correttamente quando servono.

A livello interno, il sistema si affida a una *bitmap* per tracciare quali slot del file di swap sono occupati o liberi. Ogni bit rappresenta uno slot da una pagina: se il bit vale 1, quello slot contiene una pagina swappata; se vale 0, è disponibile. In questo modo il sistema può localizzare rapidamente uno spazio libero o ritrovare lo slot corrispondente a una pagina vittima.

#### Implementazione

L'implementazione dello swapfile prevede diverse funzioni per la gestione dello spazio di swap e il trasferimento delle pagine tra memoria fisica e disco. Lo swapfile è limitato a 9 MB (dimensione definita in _swapfile.h_) e se a tempo di esecuzione viene richiesto uno spazio di swap maggiore, il sistema panica indicando la violazione.

I prototipi delle funzioni principali sono:

```C
int swap_init(void);
int swap_out(paddr_t page_paddr, off_t *ret_offset);
int swap_in(paddr_t page_paddr, off_t swap_offset);
void swap_free(off_t swap_offset);
void swap_shutdown(void);
```

##### Inizializzazione

- _`swap_init()`_: Questa funzione prepara l’intero sistema di swapping. Per prima cosa apre (o crea, se assente) il file di swap nel percorso definito da `SWAPFILE_PATH`. Una volta aperto, costruisce una bitmap: ogni bit rappresenta uno slot di una pagina all’interno dello swapfile, quindi la dimensione della bitmap è `SWAPFILE_SIZE / PAGE_SIZE`. La bitmap permette di sapere rapidamente quali slot sono liberi e quali già occupati.
  Se abilitata la modalità di debug (`SWAP_DEBUG`), il file viene preventivamente riempito con zero, scrivendo ripetutamente blocchi da 1 KB: non è necessario per il funzionamento, ma un utile strumento diagnostico.
  L’accesso al file e alla bitmap è protetto da uno spinlock (`swaplock`), poiché più thread potrebbero accedere alle aree di swap in contemporanea.

##### Operazioni di swapping

- _`swap_out(paddr_t page_paddr, off_t *ret_offset)`_: Questa funzione sposta una pagina dalla memoria fisica al file di swap.
  Il flusso è il seguente:

  1. **Acquisisce lo spinlock** **`swaplock`** per proteggere bitmap e operazioni concorrenti.
  2. Usa **`bitmap_alloc()` **per trovare il primo slot libero nello swapfile. Se nessuno è disponibile, viene sollevato un `panic()`perché la memoria virtuale non può più estendersi.
  3. Calcola l’offset fisico nel file: `offset = index * PAGE_SIZE`.
  4. Rilascia il lock, dato che la bitmap non deve più essere modificata.
  5. Scrive l’intera pagina fisica nel file usando un’operazione VFS (`VOP_WRITE`), tramite una struttura `uio `opportunamente inizializzata.
  6. Controlla che la scrittura sia completa (verifica `u.uio_resid == 0`).
  7. Restituisce l’offset attraverso il parametro `ret_offset`.

  L’offset diventa quindi il riferimento univoco che permetterà in futuro di recuperare la pagina dallo swapfile.
- _`swap_in(paddr_t page_paddr, off_t swap_offset)`_: Funzione complementare a `swap_out()`, usata durante un page fault quando serve ripristinare il contenuto di una pagina precedentemente swappata.
  Il comportamento include:

  1. Calcolo dell’indice bitmap da `swap_offset / PAGE_SIZE` e verifica (sotto lock) che lo slot risulti effettivamente occupato, evitando errori logici (ad esempio tentare di leggere da uno slot libero).
  2. Lettura del contenuto dello swapfile all'indirizzo indicato, tramite `VOP_READ`.
  3. Copia diretta del contenuto letto all'interno del frame fisico puntato da `page_paddr`.
  4. Marcatura dello slot come libero tramite `bitmap_unmark()` (protetta da lock), così da permetterne il riutilizzo.

  Anche qui si verifica che l’operazione di lettura sia completa (`u.uio_resid == 0`).
  La funzione inoltre aggiorna le statistiche (VMSTAT) relative ai page fault provenienti da disco.

##### Pulizia e Terminazione

- _`swap_free(off_t swap_offset)`_: Questa funzione libera lo slot del file di swap associato all’offset indicato.
  Non legge né modifica il contenuto del file: semplicemente individua il bit corrispondente nella bitmap e lo marca come libero.
  È usata ad esempio quando una pagina swappata non serve più, come nel caso di un processo che termina e rilascia tutte le proprie pagine.
- _`swap_shutdown()`_: Quando il sistema di memoria virtuale viene smontato, questa funzione:

  - chiude il vnode del file di swap tramite  `vfs_close()`;
  - distrugge la bitmap che tracciava gli slot;
  - rilascia tutte le risorse interne.

  È fondamentale che allo shutdown non vi siano operazioni concorrenti sullo swapfile, altrimenti potrebbero generarsi inconsistenze o crash.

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
|   palin   |   13979   |       13979       |          0          |       7809       |    13974    |          1          |         4         |         4         |           0           |        0        |
|  matmult  |    4355    |       4336       |          19          |       1230       |    3547f    |         380         |        428        |         3         |          425          |       733       |
|   sort   |    7052    |       7014       |          38          |       3144       |    5316    |         289         |        1447        |         4         |          1443          |      1661      |
|   zero   |    143    |        143        |          0          |        139        |     137     |          3          |         3         |         3         |           0           |        0        |
|  faulter  |     61     |        61        |          0          |        131        |     58     |          2          |         1         |         1         |           0           |        0        |
|   ctest   |   248591   |      248579      |          12          |      249633      |   124707   |         257         |       124707       |         3         |         124704         |     124889     |
|   huge   |    7459    |       7441       |          18          |       6752       |    3880    |         512         |        3067        |         3         |          3064          |      3506      |
