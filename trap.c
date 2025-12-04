#include "types.h"
#include "defs.h"
#include "param.h"
#include "memlayout.h"
#include "mmu.h"
#include "proc.h"
#include "x86.h"
#include "traps.h"
#include "spinlock.h"

// Interrupt descriptor table (shared by all CPUs).
struct gatedesc idt[256];
extern uint vectors[];  // in vectors.S: array of 256 entry pointers

struct spinlock tickslock;
uint ticks;

void
tvinit(void)
{
  int i;
  for(i = 0; i < 256; i++)
    SETGATE(idt[i], 0, SEG_KCODE<<3, vectors[i], 0);
  SETGATE(idt[T_SYSCALL], 1, SEG_KCODE<<3, vectors[T_SYSCALL], DPL_USER);

  initlock(&tickslock, "time");
}

void
idtinit(void)
{
  lidt(idt, sizeof(idt));
}

//PAGEBREAK: 41
void
trap(struct trapframe *tf)
{
  if (tf->trapno == T_SYSCALL) {
    if (proc && proc->killed)
      exit();
    proc->tf = tf;
    syscall();
    if (proc && proc->killed)
      exit();
    return;
  }

  switch (tf->trapno) {
      case T_IRQ0 + IRQ_TIMER:
    if (cpu->id == 0) {
      acquire(&tickslock);
      ticks++;
      wakeup(&ticks);
      release(&tickslock);
    }

    // O(1) tick accounting + preemption (scheduler will requeue)
    if (proc && proc->state == RUNNING) {
      // charge one 10 ms tick
      proc->ticks_left -= 10;

      // print once per tick for spin processes
      if (strncmp(proc->name, "spin", 4) == 0) {
        const char *qname = (proc->queuetype == Q_FQ) ? "FQ" :
                            (proc->queuetype == Q_AQ) ? "AQ" : "EQ";
        cprintf("Process %s %d has consumed 10 ms in %s\n",
                proc->name, proc->pid, qname);
      }

      // if the slice expired, just yield; scheduler() will move it FQ→AQ or AQ→EQ
      if (proc->ticks_left <= 0) {
        yield();
      }
    }

    lapiceoi();
    return;



  case T_IRQ0 + IRQ_IDE:
    ideintr();
    lapiceoi();
    return;

  case T_IRQ0 + IRQ_KBD:
    kbdintr();
    lapiceoi();
    return;

  case T_IRQ0 + IRQ_COM1:
    uartintr();
    lapiceoi();
    return;

  case T_IRQ0 + 7:
  case T_IRQ0 + IRQ_SPURIOUS:
    cprintf("cpu%d: spurious interrupt at %x:%x\n", cpu->id, tf->cs, tf->eip);
    lapiceoi();
    return;
  }

  // Unexpected trap
  if (proc == 0 || (tf->cs & 3) == 0) {
    cprintf("unexpected trap %d from cpu %d eip %x (cr2=0x%x)\n",
            tf->trapno, cpu->id, tf->eip, rcr2());
    panic("trap");
  }

  // In user space: mark to kill
  cprintf("pid %d %s: trap %d err %d on cpu %d eip %x (cr2=0x%x)\n",
          proc->pid, proc->name, tf->trapno, tf->err, cpu->id, tf->eip, rcr2());
  proc->killed = 1;

  // If we’re back to user space and killed, exit now
  if (proc && (tf->cs & 3) == DPL_USER)
    exit();
}