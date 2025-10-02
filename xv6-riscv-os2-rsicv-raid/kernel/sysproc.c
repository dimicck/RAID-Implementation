#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "param.h"
#include "memlayout.h"
#include "spinlock.h"
#include "proc.h"
#include "raid.h"
#include "fs.h"

uint64
sys_exit(void)
{
  int n;
  argint(0, &n);
  exit(n);
  return 0;  // not reached
}

uint64
sys_getpid(void)
{
  return myproc()->pid;
}

uint64
sys_fork(void)
{
  return fork();
}

uint64
sys_wait(void)
{
  uint64 p;
  argaddr(0, &p);
  return wait(p);
}

uint64
sys_sbrk(void)
{
  uint64 addr;
  int n;

  argint(0, &n);
  addr = myproc()->sz;
  if(growproc(n) < 0)
    return -1;
  return addr;
}

uint64
sys_sleep(void)
{
  int n;
  uint ticks0;

  argint(0, &n);
  acquire(&tickslock);
  ticks0 = ticks;
  while(ticks - ticks0 < n){
    if(killed(myproc())){
      release(&tickslock);
      return -1;
    }
    sleep(&ticks, &tickslock);
  }
  release(&tickslock);
  return 0;
}

uint64
sys_kill(void)
{
  int pid;

  argint(0, &pid);
  return kill(pid);
}

// return how many clock tick interrupts have occurred
// since start.
uint64
sys_uptime(void)
{
  uint xticks;

  acquire(&tickslock);
  xticks = ticks;
  release(&tickslock);
  return xticks;
}

uint64
sys_init_raid(void)
{
  int raid;

  argint(0, &raid);
  return init_raid(raid);
}

uint64
sys_read_raid(void)
{
  int blkn;
  uint64 ptr;

  uchar data[BSIZE];
  argint(0, &blkn);
  argaddr(1, &ptr);
  int ret = read_raid_locked(blkn, data);
  copyout(myproc()->pagetable, ptr, (char*)data, BSIZE);
  return ret;
}

uint64
sys_write_raid(void)
{
  int blkn;
  uint64 ptr;

  uchar data[BSIZE];
  argint(0, &blkn);
  argaddr(1, &ptr);
  copyin(myproc()->pagetable, (char*)data, ptr, BSIZE);
  return write_raid_locked(blkn, data);
}

uint64
sys_disk_fail_raid(void)
{
  int diskn;

  argint(0, &diskn);
  return fail_raid_locked(diskn);
}

uint64
sys_disk_repaired_raid(void)
{
  int diskn;

  argint(0, &diskn);
  return repair_raid_locked(diskn);
}

uint64 sys_info_raid(void){
  // Destination virtual addresses
  uint64 blkn_va, blks_va, diskn_va;
  uint blkn, blks, diskn;

  argaddr(0, &blkn_va);
  argaddr(1, &blks_va);
  argaddr(2, &diskn_va);

  int ret = info_raid_locked(&blkn, &blks, &diskn);

  struct proc *my_proc = myproc();

  copyout(my_proc->pagetable, blkn_va, (char*) &blkn, sizeof(uint) );
  copyout(my_proc->pagetable, blks_va, (char*) &blks, sizeof(uint) );
  copyout(my_proc->pagetable, diskn_va, (char*) &diskn, sizeof(uint) );
  return ret;
}

uint64 sys_destroy_raid(void)
{
  return destroy_raid_locked();
}