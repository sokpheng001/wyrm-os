/*
 * Project: Wyrm OS
 * Date: 2026-11-26
 * Authors: kwan, oda, sokpheng001
 *
 * User programs: code that runs in user mode (EL0) in its own pages and reaches the
 * kernel only through system calls (syscall.h).
 */

#ifndef WYRM_USER_H
#define WYRM_USER_H

#include "compiler.h"
#include "file.h"
#include "ipc.h"
#include "syscall.h"
#include "types.h"

#ifndef __ASSEMBLY__

/*
 * Every program has its own address space with the same layout: code at USER_BASE,
 * its input area (if any) at USER_IN_BASE, its output area (if any) at USER_OUT_BASE,
 * a one-page stack ending at USER_BASE + USER_SIZE, unmapped guard space between them.
 * Another program's pages are simply not in its page tables.
 */
#if defined(__aarch64__)
/* The top 1 GB of the AArch64 kernel's 48-bit space (arch/aarch64/mmu.c), in a 512 GB
 * level 0 entry the kernel never maps anything of its own in: far above the RAM and
 * devices of the ARM boards, including QEMU virt's PCI Express windows. */
#define USER_BASE 0xffffc0000000ul
#else
#define USER_BASE 0x4000000000ul /* 256 GB: above RAM and devices on every board */
#endif
#define USER_SIZE	  0x40000000ul /* 1 GB: one level 1 entry of the space */
#define USER_MAX_PROCS	  64u	       /* programs alive at once (one ASID each) */
#define USER_MAX_PAGES	  4u	       /* code pages per program */
#define USER_EXIT_KILLED  (-1)
#define USER_EXIT_STOPPED (-2)			     /* stopped from outside (user_stop) */
#define USER_IN_BASE	  (USER_BASE + 0x10000000ul) /* 256 MB in */
#define USER_OUT_BASE	  (USER_BASE + 0x20000000ul) /* 512 MB in */
#define USER_IN_MAX	  (4ul << 20)		     /* largest input area: 4 MB */
#define USER_OUT_MAX	  (80ul << 20)		     /* largest output area: 80 MB */

/*
 * A program's input and output areas (user_spawn_io): in_len bytes copied from in into
 * read-only pages before it starts, and out_len zeroed writable bytes copied back to out
 * when it ends, however it ends (out must stay valid until then). Either length may be 0.
 */
struct user_io {
	const void *in;
	usize in_len;
	void *out;
	usize out_len;
};

struct thread;

struct user_proc {
	u32 pid; /* unique id, never reused; programs address messages to it */
	u32 asid;
	uptr space;
	u32 code_pages;
	uptr code_pa[USER_MAX_PAGES];
	uptr stack_pa;
	/* Input and output areas: their pages (kernel-allocated arrays) and lengths. */
	uptr *in_pa, *out_pa;
	u32 in_pages, out_pages;
	usize in_len, out_len;
	void *out_dst; /* where the output goes when the program ends */
	u64 arg;       /* passed to the program in x0 */
	u32 perms;     /* PERM_* bits the program holds (perm.h) */
	/* Never asked for again while it runs: given up (SYS_PERM_DROP), or refused by the
	 * user in a permission request. */
	u32 no_asking;
	struct thread *thread;
	int exit_code;
	bool exited;
	volatile bool stop; /* user_stop: end at the next stop point */

	/* Message passing (kernel/ipc.c). */
	bool ipc_receiving;	       /* blocked in recv, waiting for a sender */
	u32 ipc_from;		       /* sender of the message just received */
	u64 ipc_msg[IPC_WORDS];	       /* outgoing while sending, incoming while receiving */
	long ipc_result;	       /* outcome for a sender that was queued */
	struct user_proc *ipc_senders; /* programs waiting for this one to receive */
	struct user_proc *ipc_next;    /* link in the receiver's ipc_senders queue */

	/* Open files (kernel/file.c); nothing to release when the program ends. */
	struct file_slot files[FILE_MAX_OPEN];

	/* Windows on the desktop, by handle - 1: window manager ids, 0 for a free handle.
	 * Closed when the program ends. */
	u32 windows[SYS_WINDOWS_PER_PROGRAM];
};

/*
 * Start a user program in a new address space: copy size bytes of position-independent
 * code into fresh pages mapped read+execute at USER_BASE, give it a stack, and run it
 * in a new thread with arg in x0, holding the permissions in perms (unknown bits are
 * ignored). Returns the program, which stays valid after it ends (exit_code), or NULL.
 */
struct user_proc *user_spawn(const char *name, const void *code, usize size, u64 arg, u32 perms);

/* user_spawn with an input and an output area (io may be NULL for none); NULL also if
 * an area is larger than USER_IN_MAX or USER_OUT_MAX, or a length has no buffer. */
struct user_proc *user_spawn_io(const char *name, const void *code, usize size, u64 arg, u32 perms,
				const struct user_io *io);

/* Release a finished program's bookkeeping (its pages were freed when it ended). */
void user_release(struct user_proc *p);

/*
 * System call from the running user program: number nr, argument registers regs[0..5]
 * (x0-x5). Returns the result for x0; calls with more results also overwrite regs[1..].
 */
long user_syscall(u64 nr, u64 *regs);

/* The running program with id pid, or NULL if there is none (or it is ending). */
struct user_proc *user_find(u64 pid);

/* The running user program caused an exception: report it and end the program only. */
void user_kill(const char *what, uptr pc, uptr addr) ATTR_NORETURN;

/*
 * Ask program p to end (as when the terminal it runs in is closed). It ends with
 * USER_EXIT_STOPPED at its next stop point: the end of a system call, or an interrupt
 * that arrives while it runs (the timer's comes every tick), so even a program that
 * never calls the kernel is stopped within a tick.
 */
void user_stop(struct user_proc *p);

/* A stop point: the architecture code calls it when going back to a user program after
 * an interrupt. Ends the running program if it was asked to stop; else returns. */
void user_stop_point(void);

#endif /* !__ASSEMBLY__ */

#endif /* WYRM_USER_H */
