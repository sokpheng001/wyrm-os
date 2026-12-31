/*
 * Project: Wyrm OS
 * Date: 2026-11-26
 * Authors: kwan, oda, sokpheng001
 *
 * User programs and system calls. Each program has its own address space, so other
 * programs' pages do not exist for it; every pointer it passes in is checked against
 * its own pages before the kernel touches it, and a program that faults is ended
 * without harming the kernel or other programs. System calls that reach anything
 * outside the program's own memory are checked against its permission set (perm.h).
 */

#include "arch.h"
#include "console.h"
#include "heap.h"
#include "ipc.h"
#include "keys.h"
#include "lib/kprintf.h"
#include "net.h"
#include "perm.h"
#include "pmm.h"
#include "syscall.h"
#include "thread.h"
#include "user.h"
#include "wm.h"
#include "lib/gfx.h"

/* ASIDs in use; index 0 stands for ASID 1. */
static bool asid_used[USER_MAX_PROCS];
/* Running programs that can be found by id, by ASID; NULL once a program is ending. */
static struct user_proc *procs[USER_MAX_PROCS];
static u32 next_pid = 1;

struct user_proc *user_find(u64 pid)
{
	for (u32 i = 0; pid && i < USER_MAX_PROCS; i++)
		if (procs[i] && procs[i]->pid == pid)
			return procs[i];
	return NULL;
}

static uptr stack_va(void)
{
	return USER_BASE + USER_SIZE - PMM_PAGE_SIZE;
}

/*
 * Unmap and free every page of p, then its page tables and ASID. Runs in the kernel's
 * own space (the caller switches first), so p's tables are not in use.
 */
static void free_process(struct user_proc *p)
{
	for (u32 i = 0; i < p->code_pages; i++) {
		arch_mmu_unmap_user(p->space, USER_BASE + i * PMM_PAGE_SIZE);
		pmm_free_page(p->code_pa[i]);
	}
	p->code_pages = 0;
	for (u32 i = 0; i < p->in_pages; i++) {
		arch_mmu_unmap_user(p->space, USER_IN_BASE + i * PMM_PAGE_SIZE);
		pmm_free_page(p->in_pa[i]);
	}
	for (u32 i = 0; i < p->out_pages; i++) {
		arch_mmu_unmap_user(p->space, USER_OUT_BASE + i * PMM_PAGE_SIZE);
		pmm_free_page(p->out_pa[i]);
	}
	p->in_pages = p->out_pages = 0;
	kfree(p->in_pa);
	kfree(p->out_pa);
	p->in_pa = p->out_pa = NULL;
	if (p->stack_pa) {
		arch_mmu_unmap_user(p->space, stack_va());
		pmm_free_page(p->stack_pa);
		p->stack_pa = 0;
	}
	if (p->space) {
		arch_mmu_space_destroy(p->space);
		p->space = 0;
	}
	if (p->asid) {
		procs[p->asid - 1] = NULL;
		asid_used[p->asid - 1] = false;
	}
	p->asid = 0;
}

static void user_thread(void *arg)
{
	struct user_proc *p = arg;

	/* Set here, before the program can send or receive, so IPC can always wake it. */
	p->thread = thread_current();
	arch_enter_user(USER_BASE, USER_BASE + USER_SIZE, p->arg);
}

static u32 pages_for(usize len)
{
	return (u32)((len + PMM_PAGE_SIZE - 1) / PMM_PAGE_SIZE);
}

/*
 * Map n fresh pages at va in p's space with perm, recording them in *pa (a new array of
 * n), filled from src (len bytes, the rest zero; src may be NULL for all zero).
 */
static bool map_area(struct user_proc *p, uptr **pa, u32 *count, u64 va, u32 n, const u8 *src,
		     usize len, enum arch_user_perm perm)
{
	if (n == 0)
		return true;
	*pa = kzalloc(n * sizeof(uptr));
	if (!*pa)
		return false;
	for (u32 i = 0; i < n; i++) {
		u8 *page = (u8 *)pmm_alloc_page();

		if (!page)
			return false;
		for (usize b = 0; b < PMM_PAGE_SIZE; b++) {
			usize at = (usize)i * PMM_PAGE_SIZE + b;

			page[b] = src && at < len ? src[at] : 0;
		}
		(*pa)[i] = (uptr)page;
		*count = i + 1;
		if (!arch_mmu_map_user(p->space, va + (u64)i * PMM_PAGE_SIZE, (uptr)page, perm))
			return false;
	}
	return true;
}

struct user_proc *user_spawn(const char *name, const void *code, usize size, u64 arg, u32 perms)
{
	return user_spawn_io(name, code, size, arg, perms, NULL);
}

struct user_proc *user_spawn_io(const char *name, const void *code, usize size, u64 arg, u32 perms,
				const struct user_io *io)
{
	u32 npages = pages_for(size);
	const char *why;

	if (!arch_user_allowed(&why))
		return NULL;
	if (io && (io->in_len > USER_IN_MAX || io->out_len > USER_OUT_MAX ||
		   (io->in_len && !io->in) || (io->out_len && !io->out)))
		return NULL;
	struct user_proc *p = kzalloc(sizeof(*p));
	u32 a = 0;

	if (!p || size == 0 || npages > USER_MAX_PAGES) {
		kfree(p);
		return NULL;
	}
	while (a < USER_MAX_PROCS && asid_used[a])
		a++;
	if (a == USER_MAX_PROCS) {
		kfree(p);
		return NULL;
	}
	asid_used[a] = true;
	p->asid = a + 1;
	p->arg = arg;
	p->perms = perms & PERM_ALL;
	p->no_asking = 0;
	p->space = arch_mmu_space_create(p->asid);

	const u8 *src = code;
	bool ok = p->space != 0;

	for (u32 i = 0; ok && i < npages; i++) {
		u8 *page = (u8 *)pmm_alloc_page();

		ok = page != NULL;
		if (!ok)
			break;
		/* Copy through the kernel's own mapping, zero-filling the rest of the page. */
		for (usize b = 0; b < PMM_PAGE_SIZE; b++)
			page[b] = i * PMM_PAGE_SIZE + b < size ? src[i * PMM_PAGE_SIZE + b] : 0;
		arch_sync_icache((uptr)page, PMM_PAGE_SIZE);
		p->code_pa[i] = (uptr)page;
		p->code_pages = i + 1;
		ok = arch_mmu_map_user(p->space, USER_BASE + i * PMM_PAGE_SIZE, (uptr)page,
				       ARCH_USER_CODE);
	}
	if (ok && io) {
		p->in_len = io->in_len;
		p->out_len = io->out_len;
		p->out_dst = io->out;
		ok = map_area(p, &p->in_pa, &p->in_pages, USER_IN_BASE, pages_for(io->in_len),
			      io->in, io->in_len, ARCH_USER_RODATA) &&
		     map_area(p, &p->out_pa, &p->out_pages, USER_OUT_BASE, pages_for(io->out_len),
			      NULL, 0, ARCH_USER_DATA);
	}
	if (ok) {
		u64 *stack = (u64 *)pmm_alloc_page();

		ok = stack != NULL;
		for (usize w = 0; ok && w < PMM_PAGE_SIZE / sizeof(u64); w++)
			stack[w] = 0;
		p->stack_pa = (uptr)stack;
		ok = ok && arch_mmu_map_user(p->space, stack_va(), (uptr)stack, ARCH_USER_DATA);
	}

	/* IRQs masked: the program becomes findable only once its thread exists, and
	 * before that thread can run (and end). */
	unsigned long flags = arch_irq_save();

	/* Ids are never reused, so a message can never reach a later program by mistake:
	 * once they run out, no more programs start. */
	ok = ok && next_pid != 0;
	p->pid = next_pid;
	if (ok)
		next_pid++;
	ok = ok && thread_create_user(name, user_thread, p, p, p->space);
	if (ok)
		procs[p->asid - 1] = p;
	arch_irq_restore(flags);
	if (!ok) {
		free_process(p);
		kfree(p);
		return NULL;
	}
	return p;
}

void user_release(struct user_proc *p)
{
	kfree(p);
}

/* End the running program with code: free its memory, then the thread. */
static void user_end(int code) ATTR_NORETURN;

static void user_end(int code)
{
	struct thread *t = thread_current();
	struct user_proc *p = t->user;

	for (u32 i = 0; i < SYS_WINDOWS_PER_PROGRAM; i++)
		if (p->windows[i]) {
			console_win_close(p->windows[i]);
			p->windows[i] = 0;
		}

	net_release(p->pid);

	/* Leave p's space before freeing it; kernel code and stack are mapped in every space. */
	unsigned long flags = arch_irq_save();

	/* No longer findable, and nobody may stay queued waiting to send to it. */
	procs[p->asid - 1] = NULL;
	ipc_exit(p);
	keys_release_owner(p->pid);
	t->space = 0;
	arch_mmu_switch(0);
	arch_irq_restore(flags);
	/* The output area goes back to whoever started the program, read through the
	 * kernel's own mapping of its pages, before they are freed. */
	u8 *dst = p->out_dst;

	for (usize b = 0; dst && b < p->out_len; b++)
		dst[b] = ((const u8 *)p->out_pa[b / PMM_PAGE_SIZE])[b % PMM_PAGE_SIZE];
	free_process(p);
	p->exit_code = code;
	p->exited = true;
	thread_exit();
}

/* True if [va, va + len) lies inside [base, base + size). */
static bool inside(u64 va, u64 len, u64 base, u64 size)
{
	return va + len >= va && va >= base && va + len <= base + size;
}

/* True if [va, va + len) lies inside memory a program may write: its stack or its output
 * area (its code and input are read-only; every program's areas are at the same
 * addresses, in its own space). */
static bool user_range_writable(const struct user_proc *p, u64 va, u64 len)
{
	return inside(va, len, stack_va(), PMM_PAGE_SIZE) ||
	       inside(va, len, USER_OUT_BASE, (u64)p->out_pages * PMM_PAGE_SIZE);
}

/* True if [va, va + len) lies inside memory p may read: its code, its input, or memory it
 * may write. */
static bool user_range_ok(const struct user_proc *p, u64 va, u64 len)
{
	return inside(va, len, USER_BASE, (u64)p->code_pages * PMM_PAGE_SIZE) ||
	       inside(va, len, USER_IN_BASE, (u64)p->in_pages * PMM_PAGE_SIZE) ||
	       user_range_writable(p, va, len);
}

/* Copy n bytes between kernel and program memory, in a user access bracket. */
static void user_copy(u8 *dst, const u8 *src, usize n)
{
	arch_user_access_begin();
	for (usize i = 0; i < n; i++)
		dst[i] = src[i];
	arch_user_access_end();
}

_Static_assert(SYS_KEY_OVERHEAD == KEYS_SEAL_OVERHEAD, "syscall.h and keys.h disagree");
_Static_assert(SYS_KEY_DATA_OFFSET == CHACHA20_NONCE_BYTES, "the data follows the nonce");
_Static_assert(SYS_KEY_PER_PROGRAM == KEYS_PER_OWNER, "syscall.h and keys.h disagree");

static long key_error(int rc)
{
	switch (rc) {
	case KEYS_ENOKEY:
		return -SYS_EBADF;
	case KEYS_EFULL:
		return -SYS_ENOSPC;
	case KEYS_EWEAK:
		return -SYS_EAGAIN;
	case KEYS_EBADMSG:
		return -SYS_EBADMSG;
	default:
		return -SYS_E2BIG;
	}
}

/*
 * key_seal and key_open (syscall.h): the program's buffer is copied into the kernel,
 * sealed or opened there with the key store, and the result copied back only on
 * success. The kernel's copies are wiped before they are freed.
 */
static long user_key_crypt(const struct user_proc *p, u64 handle, u64 va, u64 len, bool seal)
{
	u64 total = seal ? len + SYS_KEY_OVERHEAD : len;

	if (len > SYS_KEY_MAX_DATA + (seal ? 0 : SYS_KEY_OVERHEAD))
		return -SYS_E2BIG;
	if (!seal && len < SYS_KEY_OVERHEAD)
		return -SYS_EBADMSG;
	if (!user_range_writable(p, va, total))
		return -SYS_EFAULT;
	if (handle > 0xffffffffu)
		return -SYS_EBADF;

	/* Input, then output: keys_seal and keys_open need them apart. */
	u8 *buf = kmalloc((usize)(2 * total));

	if (!buf)
		return -SYS_ENOMEM;
	u8 *in = buf, *out = buf + total;
	usize n = (usize)len;
	int rc;

	if (seal) {
		user_copy(in, (const u8 *)(uptr)(va + SYS_KEY_DATA_OFFSET), n);
		rc = keys_seal(p->pid, (u32)handle, out, in, n, NULL, 0);
		if (rc == 0)
			user_copy((u8 *)(uptr)va, out, (usize)total);
	} else {
		user_copy(in, (const u8 *)(uptr)va, n);
		rc = keys_open(p->pid, (u32)handle, out, in, n, NULL, 0);
		if (rc == 0)
			user_copy((u8 *)(uptr)(va + SYS_KEY_DATA_OFFSET), out,
				  n - SYS_KEY_OVERHEAD);
	}

	volatile u8 *w = buf;

	for (u64 i = 0; i < 2 * total; i++)
		w[i] = 0;
	kfree(buf);
	if (rc != 0)
		return key_error(rc);
	return seal ? 0 : (long)(len - SYS_KEY_OVERHEAD);
}

_Static_assert(SYS_FILES_PER_PROGRAM == FILE_MAX_OPEN, "syscall.h and file.h disagree");
_Static_assert(SYS_NAME_MAX + 1 == FAT32_NAME_SIZE, "syscall.h and fat32.h disagree");

/* open (syscall.h): the name is copied into the kernel and must hold no NUL. */
static long user_file_open(struct user_proc *p, u64 va, u64 len)
{
	char name[SYS_NAME_MAX + 1];

	if (len > SYS_NAME_MAX)
		return -SYS_ENAMETOOLONG;
	if (!user_range_ok(p, va, len))
		return -SYS_EFAULT;
	user_copy((u8 *)name, (const u8 *)(uptr)va, (usize)len);
	name[len] = '\0';
	for (u64 i = 0; i < len; i++)
		if (name[i] == '\0')
			return -SYS_ENOENT;
	return file_open(p->files, name);
}

/* Bytes one step of a read moves through the kernel's buffer. */
#define USER_FILE_CHUNK 256u

/* read (syscall.h): through a kernel buffer, in steps, into the program's stack. */
static long user_file_read(struct user_proc *p, u64 fd, u64 va, u64 len)
{
	u8 buf[USER_FILE_CHUNK];
	long done = 0;

	if (!user_range_writable(p, va, len))
		return -SYS_EFAULT;
	while ((u64)done < len) {
		u32 want =
		    len - (u64)done < USER_FILE_CHUNK ? (u32)(len - (u64)done) : USER_FILE_CHUNK;
		long n = file_read(p->files, fd, buf, want);

		if (n < 0)
			return done ? done : n;
		user_copy((u8 *)(uptr)(va + (u64)done), buf, (usize)n);
		done += n;
		if ((u32)n < want)
			break;
	}
	if (len == 0 && !(fd < FILE_MAX_OPEN && p->files[fd].open))
		return -SYS_EBADF;
	return done;
}

_Static_assert(SYS_LIST_MAX == FAT32_NAME_SIZE, "a directory's name and its '/' fit");

/* list (syscall.h): one name of the root directory into the program's stack. */
static long user_file_list(const struct user_proc *p, u64 index, u64 va, u64 len)
{
	char name[FAT32_NAME_SIZE + 1];
	bool directory = false;

	if (!user_range_writable(p, va, len))
		return -SYS_EFAULT;
	if (index > 0xffffffffu)
		return 0;

	long n = file_list((u32)index, name, &directory);

	if (n <= 0)
		return n;
	if (directory)
		name[n++] = '/';
	if ((u64)n > len)
		return -SYS_E2BIG;
	user_copy((u8 *)(uptr)va, (const u8 *)name, (usize)n);
	return n;
}

/* Print len bytes of a program's output, filtered (console_write_untrusted). */
static void user_console_write(const u8 *s, usize len)
{
	char buf[64];

	while (len > 0) {
		usize n = len < sizeof(buf) ? len : sizeof(buf);

		/* The only access to the program's memory: a copy, in a user access bracket. */
		arch_user_access_begin();
		for (usize i = 0; i < n; i++)
			buf[i] = (char)s[i];
		arch_user_access_end();
		console_write_untrusted(buf, n);
		s += n;
		len -= n;
	}
}

/* What a program asks for, as a permission request says it ("wants to open windows"). */
static const char *perm_request_text(u32 perm)
{
	switch (perm) {
	case PERM_CONSOLE:
		return "wants to write on the console";
	case PERM_FILES:
		return "wants to read your files";
	case PERM_NETWORK:
		return "wants to use the network";
	case PERM_CAMERA:
		return "wants to use the camera";
	case PERM_MICROPHONE:
		return "wants to use the microphone";
	case PERM_WINDOWS:
		return "wants to open windows";
	default:
		return NULL;
	}
}

/*
 * True if the running program p holds perm. If not, and the desktop is on, the user is
 * asked in a permission request (console_request) while the program waits: Allow once
 * gives it perm until it ends; Deny refuses, and it is not asked again while it runs
 * (nor for a permission it gave up), so a program cannot nag. A refusal is reported on
 * the console, so the user can see what a program tried to reach.
 */
static bool user_may(struct user_proc *p, u32 perm)
{
	if (perm_has(p->perms, perm))
		return true;
	struct thread *t = thread_current();
	const char *what = perm_request_text(perm);

	if (what && !(p->no_asking & perm)) {
		char who[WM_REQ_WHO_MAX + 1];
		usize n = 0;

		for (; t->name[n] && n < WM_REQ_WHO_MAX; n++)
			who[n] = t->name[n] >= 'a' && t->name[n] <= 'z' ? (char)(t->name[n] - 32)
									: t->name[n];
		who[n] = '\0';
		int r = console_request(who, what);

		if (r == 1) {
			p->perms |= perm;
			kprintf("perm: thread %u (%s) allowed %s by the user, until it ends\n",
				t->id, t->name, perm_name(perm));
			return true;
		}
		if (r == 0) {
			p->no_asking |= perm;
			kprintf("perm: thread %u (%s) denied %s by the user\n", t->id, t->name,
				perm_name(perm));
			return false;
		}
	}
	kprintf("perm: thread %u (%s) denied %s\n", t->id, t->name, perm_name(perm));
	return false;
}

/* A coordinate or size a program passed, as a signed number, if within the limit. */
static bool win_coord(u64 v, s32 *out)
{
	s64 s = (s64)v;

	if (s < -SYS_WIN_COORD_MAX || s > SYS_WIN_COORD_MAX)
		return false;
	*out = (s32)s;
	return true;
}

/* The window manager id behind a program's window handle, or 0 if it is not one. */
static u32 win_of(const struct user_proc *p, u64 handle)
{
	return handle >= 1 && handle <= SYS_WINDOWS_PER_PROGRAM ? p->windows[handle - 1] : 0;
}

/* win_open (syscall.h). */
static long user_win_open(struct user_proc *p, u64 w, u64 h, u64 title, u64 len)
{
	char buf[SYS_WIN_TITLE_MAX + 1];
	u32 slot = 0;

	if (w < SYS_WIN_MIN_W || w > SYS_WIN_MAX_W || h < SYS_WIN_MIN_H || h > SYS_WIN_MAX_H)
		return -SYS_EINVAL;
	if (len > SYS_WIN_TITLE_MAX)
		return -SYS_E2BIG;
	if (!user_range_ok(p, title, len))
		return -SYS_EFAULT;
	while (slot < SYS_WINDOWS_PER_PROGRAM && p->windows[slot])
		slot++;
	if (slot == SYS_WINDOWS_PER_PROGRAM)
		return -SYS_EMFILE;
	user_copy((u8 *)buf, (const u8 *)(uptr)title, (usize)len);
	buf[len] = '\0'; /* the window manager keeps printable characters only */

	long id = console_win_open((s32)w, (s32)h, buf);

	if (id < 0)
		return id;
	p->windows[slot] = (u32)id;
	return (long)slot + 1;
}

/* win_fill and win_text (syscall.h). */
static long user_win_draw(struct user_proc *p, u64 nr, u64 *a)
{
	u32 id = win_of(p, a[0]);
	s32 x, y, w, h;

	if (!id)
		return -SYS_EBADF;
	if (!win_coord(a[1], &x) || !win_coord(a[2], &y))
		return -SYS_EINVAL;
	if (nr == SYS_WIN_FILL) {
		if (!win_coord(a[3], &w) || !win_coord(a[4], &h))
			return -SYS_EINVAL;
		console_win_fill(id, (struct gfx_rect){x, y, w, h}, (u32)a[5] & 0xffffffu);
		return 0;
	}
	char text[SYS_WIN_TEXT_MAX];
	u64 scale = (a[5] >> 24) & 0xff;

	if (scale < 1 || scale > GFX_TEXT_SCALE_MAX || (a[5] >> 32))
		return -SYS_EINVAL;
	if (a[4] > SYS_WIN_TEXT_MAX)
		return -SYS_E2BIG;
	if (!user_range_ok(p, a[3], a[4]))
		return -SYS_EFAULT;
	user_copy((u8 *)text, (const u8 *)(uptr)a[3], (usize)a[4]);
	console_win_text(id, x, y, text, (usize)a[4], (u32)scale, (u32)a[5] & 0xffffffu);
	return 0;
}

/* win_put (syscall.h): the picture is copied into the kernel first, its top bytes
 * cleared, so the program cannot change it while it is drawn. */
static long user_win_put(struct user_proc *p, u64 *a)
{
	u32 id = win_of(p, a[0]);
	s32 x, y;

	if (!id)
		return -SYS_EBADF;
	if (!win_coord(a[1], &x) || !win_coord(a[2], &y) || a[3] < 1 || a[3] > SYS_WIN_MAX_W ||
	    a[4] < 1 || a[4] > SYS_WIN_MAX_H)
		return -SYS_EINVAL;
	usize n = (usize)(a[3] * a[4]); /* at most SYS_WIN_MAX_W * SYS_WIN_MAX_H */

	if (!user_range_ok(p, a[5], (u64)n * sizeof(u32)))
		return -SYS_EFAULT;
	u32 *pixels = kmalloc(n * sizeof(u32));

	if (!pixels)
		return -SYS_ENOMEM;
	user_copy((u8 *)pixels, (const u8 *)(uptr)a[5], n * sizeof(u32));
	for (usize i = 0; i < n; i++)
		pixels[i] &= 0xffffffu;
	console_win_put(id, x, y, (s32)a[3], (s32)a[4], pixels);
	kfree(pixels);
	return 0;
}

/* net_lookup(name, len): the name copied in, NUL-terminated. */
static long user_net_lookup(struct user_proc *p, u64 va, u64 len)
{
	char name[SYS_NET_NAME_MAX + 1];

	if (len == 0 || len > SYS_NET_NAME_MAX)
		return -SYS_EINVAL;
	if (!user_range_ok(p, va, len))
		return -SYS_EFAULT;
	user_copy((u8 *)name, (const u8 *)(uptr)va, (usize)len);
	name[len] = '\0';
	return net_sys_lookup(name);
}

/* tcp_send and tcp_recv: the data through a kernel buffer. */
static long user_tcp_io(struct user_proc *p, u64 nr, const u64 *regs)
{
	u64 va = regs[1], len = regs[2] > SYS_NET_CHUNK ? SYS_NET_CHUNK : regs[2];

	if (nr == SYS_TCP_SEND ? !user_range_ok(p, va, len) : !user_range_writable(p, va, len))
		return -SYS_EFAULT;
	u8 *buf = kmalloc(SYS_NET_CHUNK);
	long r;

	if (!buf)
		return -SYS_ENOMEM;
	if (nr == SYS_TCP_SEND) {
		user_copy(buf, (const u8 *)(uptr)va, (usize)len);
		r = net_sys_send(p->pid, regs[0], buf, (u32)len);
	} else {
		u32 wait = regs[3] > SYS_NET_WAIT_MAX ? SYS_NET_WAIT_MAX : (u32)regs[3];

		r = net_sys_recv(p->pid, regs[0], buf, (u32)len, wait);
		if (r > 0)
			user_copy((u8 *)(uptr)va, buf, (usize)r);
	}
	kfree(buf);
	return r;
}

static long syscall_dispatch(u64 nr, u64 *regs);

long user_syscall(u64 nr, u64 *regs)
{
	long r = syscall_dispatch(nr, regs);

	user_stop_point(); /* every system call's end is a stop point */
	return r;
}

void user_stop(struct user_proc *p)
{
	if (p)
		p->stop = true;
}

void user_stop_point(void)
{
	struct thread *t = thread_current();
	struct user_proc *p = t ? t->user : NULL;

	if (p && p->stop && !p->exited)
		user_end(USER_EXIT_STOPPED);
}

static long syscall_dispatch(u64 nr, u64 *regs)
{
	struct user_proc *p = thread_current()->user;
	u64 a0 = regs[0], a1 = regs[1];

	switch (nr) {
	case SYS_WRITE:
		if (!user_may(p, PERM_CONSOLE))
			return -SYS_EPERM;
		if (!user_range_ok(p, a0, a1))
			return -SYS_EFAULT;
		user_console_write((const u8 *)(uptr)a0, (usize)a1);
		return (long)a1;
	case SYS_EXIT:
		user_end((int)a0);
	case SYS_YIELD:
		thread_yield();
		return 0;
	case SYS_PERM_GET:
		return (long)p->perms;
	case SYS_PERM_DROP:
		/* Only ever clears bits: there is no call that sets one, and one given up is
		 * never asked for again. */
		p->perms &= ~(u32)a0;
		p->no_asking |= (u32)a0 & PERM_ALL;
		return (long)p->perms;
	case SYS_SEND:
		return ipc_send(p, a0, &regs[1]);
	case SYS_RECV:
		return ipc_recv(p, &regs[1]);
	case SYS_GETPID:
		return (long)p->pid;
	case SYS_KEY_NEW: {
		u32 handle;
		int rc = keys_new(p->pid, &handle);

		return rc == 0 ? (long)handle : key_error(rc);
	}
	case SYS_KEY_SEAL:
	case SYS_KEY_OPEN:
		return user_key_crypt(p, a0, a1, regs[2], nr == SYS_KEY_SEAL);
	case SYS_OPEN:
		if (!user_may(p, PERM_FILES))
			return -SYS_EPERM;
		return user_file_open(p, a0, a1);
	case SYS_READ:
		if (!user_may(p, PERM_FILES))
			return -SYS_EPERM;
		return user_file_read(p, a0, a1, regs[2]);
	case SYS_LIST:
		if (!user_may(p, PERM_FILES))
			return -SYS_EPERM;
		return user_file_list(p, a0, a1, regs[2]);
	case SYS_CLOSE:
		return file_close(p->files, a0);
	case SYS_WIN_OPEN:
		if (!user_may(p, PERM_WINDOWS))
			return -SYS_EPERM;
		return user_win_open(p, a0, a1, regs[2], regs[3]);
	case SYS_WIN_FILL:
	case SYS_WIN_TEXT:
		if (!user_may(p, PERM_WINDOWS))
			return -SYS_EPERM;
		return user_win_draw(p, nr, regs);
	case SYS_WIN_PUT:
		if (!user_may(p, PERM_WINDOWS))
			return -SYS_EPERM;
		return user_win_put(p, regs);
	case SYS_WIN_EVENT: {
		u32 id = win_of(p, a0);

		if (!user_may(p, PERM_WINDOWS))
			return -SYS_EPERM;
		if (!id)
			return -SYS_EBADF;
		return (long)console_win_event(id);
	}
	case SYS_WIN_CLOSE: {
		u32 id = win_of(p, a0);

		if (!id)
			return -SYS_EBADF;
		console_win_close(id);
		p->windows[a0 - 1] = 0;
		return 0;
	}
	case SYS_AREA:
		if (a0 > SYS_AREA_OUTPUT || a1 > SYS_AREA_LEN)
			return -SYS_EINVAL;
		if (a0 == SYS_AREA_INPUT)
			return p->in_len == 0	    ? 0
			       : a1 == SYS_AREA_LEN ? (long)p->in_len
						    : (long)USER_IN_BASE;
		return p->out_len == 0	    ? 0
		       : a1 == SYS_AREA_LEN ? (long)p->out_len
					    : (long)USER_OUT_BASE;
	case SYS_NET_LOOKUP:
		if (!user_may(p, PERM_NETWORK))
			return -SYS_EPERM;
		return user_net_lookup(p, a0, a1);
	case SYS_TCP_CONNECT:
		if (!user_may(p, PERM_NETWORK))
			return -SYS_EPERM;
		return net_sys_connect(p->pid, a0, a1);
	case SYS_TCP_SEND:
	case SYS_TCP_RECV:
		if (!user_may(p, PERM_NETWORK))
			return -SYS_EPERM;
		return user_tcp_io(p, nr, regs);
	case SYS_TCP_CLOSE:
		return net_sys_close(p->pid, a0);
	case SYS_KEY_DESTROY:
		if (a0 > 0xffffffffu)
			return -SYS_EBADF;
		return keys_destroy(p->pid, (u32)a0) == 0 ? 0 : -SYS_EBADF;
	default:
		return -SYS_ENOSYS;
	}
}

void user_kill(const char *what, uptr pc, uptr addr)
{
	struct thread *t = thread_current();

	kprintf("user: thread %u (%s) killed: %s at pc %p, address %p\n", t->id, t->name, what,
		(void *)pc, (void *)addr);
	user_end(USER_EXIT_KILLED);
}
