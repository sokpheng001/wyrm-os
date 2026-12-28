/*
 * Project: Wyrm OS
 * Date: 2026-12-02
 * Authors: kwan, oda, sokpheng001
 *
 * Keyboard self-test (make KERNEL_TEST=keyboard), shared by every board with a keyboard:
 * it only uses the keyboard buffer, the uptime and waiting for interrupts. With
 * KERNEL_TEST=keyburst the kernel is first busy with interrupts off, as while the desktop
 * draws: keys typed then must wait in the device until it listens again.
 */

#include "arch.h"
#include "keyboard.h"
#include "lib/kprintf.h"
#include "selftest.h"
#include "time.h"

#if defined(KERNEL_TEST_KEYBOARD) || defined(KERNEL_TEST_KEYBURST)
/* Longest line kept, and how long to wait for the test to type it. */
#define SELFTEST_KEYS_LINE    80u
#define SELFTEST_KEYS_WAIT_MS 10000u
/* keyburst: how long the kernel stays busy with interrupts off after saying it is ready
 * (the test types the whole line in this time). */
#define SELFTEST_KEYS_BUSY_MS 6000u

/*
 * Read one line from the keyboard (tests/boot_test.sh types it through QEMU once this
 * prints that it is ready) and print it back, so the test can compare it with what it
 * typed: every key went through the driver, the key map, Shift and the buffer.
 */
void selftest_keyboard(void)
{
	char line[SELFTEST_KEYS_LINE];
	usize n = 0;
	bool done = false;
	u64 start = time_uptime_ms();

	kprintf("Self-test: keyboard ready, type a line\n");
#if defined(KERNEL_TEST_KEYBURST)
	/* Busy, deaf to the keyboard: the device keeps what is typed meanwhile. The counter
	 * runs on without interrupts. Once they are on again, the keys that waited are read
	 * at once, before any new one could come. */
	unsigned long flags = arch_irq_save();
	usize waited = 0;

	while (time_uptime_ms() - start < SELFTEST_KEYS_BUSY_MS)
		;
	arch_irq_restore(flags);
	for (int c; !done && (c = keyboard_getc()) >= 0; waited++) {
		if (c == '\n')
			done = true;
		else if (n < SELFTEST_KEYS_LINE - 1)
			line[n++] = (char)c;
	}
	start = time_uptime_ms();
#endif
	while (!done && time_uptime_ms() - start < SELFTEST_KEYS_WAIT_MS) {
		int c = keyboard_getc();

		if (c < 0)
			arch_wait_for_interrupt();
		else if (c == '\n')
			done = true;
		else if (n < SELFTEST_KEYS_LINE - 1)
			line[n++] = (char)c;
	}
	line[n] = '\0';
#if defined(KERNEL_TEST_KEYBURST)
	if (done)
		kprintf("Self-test: keyboard got \"%s\" (%lu dropped, %lu waited)\n", line,
			(unsigned long)keyboard_dropped(), (unsigned long)waited);
#else
	if (done)
		kprintf("Self-test: keyboard got \"%s\" (%lu dropped)\n", line,
			(unsigned long)keyboard_dropped());
#endif
	else
		kprintf("Self-test: keyboard FAILED (no Enter within %u ms; got \"%s\")\n",
			SELFTEST_KEYS_WAIT_MS, line);
}
#endif
