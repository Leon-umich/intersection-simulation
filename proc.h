// Segments in proc->gdt.
#define NSEGS 7

// Per-CPU state
struct cpu {
  uchar id;
  struct context *scheduler;
  struct taskstate ts;
  struct segdesc gdt[NSEGS];
  volatile uint started;
  int ncli;
  int intena;

  // Cpu-local storage variables; see below
  struct cpu *cpu;
  struct proc *proc;           // The currently-running process.
};

extern struct cpu cpus[NCPU];
extern int ncpu;

// Per-CPU variables, holding pointers to the current cpu and proc.
extern struct cpu *cpu asm("%gs:0");   // &cpus[cpunum()]
extern struct proc *proc asm("%gs:4"); // cpus[cpunum()].proc

// Saved registers for kernel context switches.
struct context {
  uint edi;
  uint esi;
  uint ebx;
  uint ebp;
  uint eip;
};

enum procstate { UNUSED, EMBRYO, SLEEPING, RUNNABLE, RUNNING, ZOMBIE };

// --- O(1) scheduler queue kinds (define type at top level) ---
enum qtype { Q_FQ = 0, Q_AQ = 1, Q_EQ = 2 };

// Per-process state
struct proc {
  // --- O(1) scheduler fields (these must be INSIDE the struct) ---
  enum qtype queuetype;   // current queue: FQ/AQ/EQ
  int ticks_left;         // ms remaining in current slice
  int first_time;         // 1 until it finishes its first FQ slice
  struct proc *qnext;     // singly-linked run-queue next
  int quantumsize;        // kept for your code that reads/writes it

  // --- stock xv6 fields ---
  uint sz;                // Size of process memory (bytes)
  pde_t *pgdir;           // Page table
  char *kstack;           // Bottom of kernel stack for this process
  enum procstate state;   // Process state
  int pid;                // Process ID
  struct proc *parent;    // Parent process
  struct trapframe *tf;   // Trap frame for current syscall
  struct context *context;// swtch() here to run process
  void *chan;             // If non-zero, sleeping on chan
  int killed;             // If non-zero, have been killed
  struct file *ofile[NOFILE]; // Open files
  struct inode *cwd;      // Current directory
  char name[16];          // Process name (debugging)
};
