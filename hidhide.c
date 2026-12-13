// SPDX-License-Identifier: GPL-2.0
/*
 * hidhide.c - Rewrite an external USB HID keyboard/mouse identity so it
 * presents as a built-in input device.
 *
 * How it works:
 *   HID drivers fill input_dev->id / ->name / ->phys BEFORE calling
 *   input_register_device(). A kprobe pre-handler on that function sees
 *   the fully populated struct, so we rewrite the identity fields for
 *   matching devices right there. Every layer above the input core
 *   (evdev, getevent, Android InputReader, InputDevice.isExternal(),
 *   /proc/bus/input/devices, uevent, ...) then sees a built-in device.
 *
 * Matching is by CAPABILITY, independently per input_dev:
 *   keyboard: EV_KEY + KEY_A + KEY_Z (alphabetic block)
 *   mouse:    EV_REL + REL_X + REL_Y + a mouse button
 *   -> a keyboard and a mouse behind the same USB dock are both rewritten.
 *
 * Build:  see Makefile (needs kernel source/headers matching the device)
 * Load:   insmod hidhide.ko [target_vid=0xXXXX] [target_pid=0xXXXX] \
 *                          [kbd_name=...] [kbd_phys=...] \
 *                          [mse_name=...] [mse_phys=...] \
 *                          [fake_name=...] [fake_phys=...]
 */

#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/kprobes.h>
#include <linux/input.h>
#include <linux/slab.h>
#include <asm/ptrace.h>

/* GKI kernels (arm64) do not define PT_REGS_PARM* in any public header.
 * On arm64, arg0 of a function call / syscall is x0 => regs->regs[0]. */
#ifndef PT_REGS_PARM1
#define PT_REGS_PARM1(regs) ((regs)->regs[0])
#endif

/* ===== defaults, all overridable as insmod params =====
 * target_vid = 0 (default): AUTO mode - disguise ANY external USB device
 * that is a keyboard or a mouse, regardless of its USB identity.
 * target_vid != 0: explicit mode, only that VID/PID is touched.
 *
 * fake_name / fake_phys: optional MANUAL identity override for BOTH types.
 * If fake_name is empty, the per-type defaults below are used instead. */
static ushort target_vid = 0;
static ushort target_pid = 0;
static char  *fake_name = "";       /* manual override (both types) */
static char  *fake_phys = "";
static char  *kbd_name  = "atkbd";  /* built-in keyboard identity */
static char  *kbd_phys  = "i2c/1-0048";
static char  *mse_name  = "mouse";  /* built-in mouse identity */
static char  *mse_phys  = "i2c/1-004c";
/* ================================================================= */

module_param(target_vid, ushort, 0444);
module_param(target_pid, ushort, 0444);
module_param(fake_name,  charp,  0444);
module_param(fake_phys,  charp,  0444);
module_param(kbd_name,   charp,  0444);
module_param(kbd_phys,   charp,  0444);
module_param(mse_name,   charp,  0444);
module_param(mse_phys,   charp,  0444);
MODULE_PARM_DESC(target_vid, "USB VID to rewrite (0=auto keyboard+mouse)");
MODULE_PARM_DESC(target_pid, "USB PID to rewrite");
MODULE_PARM_DESC(fake_name,  "Manual name override for both types (empty=auto)");
MODULE_PARM_DESC(fake_phys,  "Manual phys override for both types (empty=auto)");
MODULE_PARM_DESC(kbd_name,   "Built-in identity name for matched keyboards");
MODULE_PARM_DESC(kbd_phys,   "Built-in phys path for matched keyboards");
MODULE_PARM_DESC(mse_name,   "Built-in identity name for matched mice");
MODULE_PARM_DESC(mse_phys,   "Built-in phys path for matched mice");

/* capability tests */
static int is_usb_keyboard(struct input_dev *dev)
{
	return test_bit(EV_KEY, dev->evbit) &&
	       test_bit(KEY_A, dev->keybit) &&
	       test_bit(KEY_Z, dev->keybit);
}

static int is_usb_mouse(struct input_dev *dev)
{
	return test_bit(EV_REL, dev->evbit) &&
	       test_bit(REL_X, dev->relbit) &&
	       test_bit(REL_Y, dev->relbit) &&
	       (test_bit(BTN_LEFT, dev->keybit) ||
	        test_bit(BTN_RIGHT, dev->keybit) ||
	        test_bit(BTN_MIDDLE, dev->keybit));
}

static int __kprobes hidhide_pre(struct kprobe *p, struct pt_regs *regs)
{
	/* input_register_device(struct input_dev *dev): arm64 arg0 = x0 */
	struct input_dev *dev = (struct input_dev *)PT_REGS_PARM1(regs);
	ushort ov, op;
	int kbd, mse;
	const char *nm, *ph;
	char *name_copy, *phys_copy;

	if (!dev)
		return 0;

	/* External HID can arrive over USB (0003) or Bluetooth uhid (0005).
	 * Built-in buses (I2C/SPI/platform) never reach here with keyboard/
	 * mouse capability bits in practice, but whitelist only these two. */
	if (dev->id.bustype != BUS_USB && dev->id.bustype != BUS_BLUETOOTH)
		return 0;

	ov = dev->id.vendor;
	op = dev->id.product;

	/* explicit mode: only the configured VID/PID */
	if (target_vid &&
	    (dev->id.vendor != target_vid || dev->id.product != target_pid))
		return 0;

	/* capability gate: keyboard OR mouse; each dev judged on its own */
	kbd = is_usb_keyboard(dev);
	mse = is_usb_mouse(dev);
	if (!kbd && !mse)
		return 0;

	/* identity: manual override wins; otherwise per-type default */
	if (fake_name && fake_name[0]) {
		nm = fake_name;
		ph = (fake_phys && fake_phys[0]) ? fake_phys : kbd_phys;
	} else if (kbd) {
		nm = kbd_name;
		ph = kbd_phys;
	} else {
		nm = mse_name;
		ph = mse_phys;
	}

	/*
	 * input_dev retains these pointers after registration. Module static
	 * storage disappears on rmmod, so use small persistent heap copies to
	 * avoid dangling pointers. They intentionally live until reboot.
	 */
	name_copy = kstrdup(nm, GFP_ATOMIC);
	phys_copy = kstrdup(ph, GFP_ATOMIC);
	if (!name_copy || !phys_copy) {
		kfree(name_copy);
		kfree(phys_copy);
		return 0;
	}

	dev->id.bustype = BUS_I2C;   /* 0x18, pretend internal bus */
	dev->id.vendor  = 0;
	dev->id.product = 0;
	dev->id.version = 0;         /* USB bcdDevice leaks origin */

	/*
	 * struct input_dev { const char *name; const char *phys;
	 * const char *uniq; ... }  -- these are POINTERS, not arrays.
	 * Re-point them; writing into the old buffer (often rodata) oopses.
	 */
	dev->name = name_copy;
	dev->phys = phys_copy;
	dev->uniq = NULL;

	pr_info("[hidhide] %s %04x:%04x disguised as \"%s\" (%s, I2C)\n",
		(kbd && mse) ? "kbd+mouse" : (kbd ? "keyboard" : "mouse"),
		ov, op, nm, ph);
	return 0;
}

static struct kprobe hidhide_kp = {
	.symbol_name = "input_register_device",
	.pre_handler = hidhide_pre,
};

static int __init hidhide_init(void)
{
	int ret = register_kprobe(&hidhide_kp);

	if (ret < 0) {
		pr_err("[hidhide] kprobe register failed: %d\n", ret);
		return ret;
	}
	pr_info("[hidhide] loaded, kprobe at %p, target=usb-kbd+mouse, vid=%04x pid=%04x\n",
		hidhide_kp.addr, target_vid, target_pid);
	return 0;
}

static void __exit hidhide_exit(void)
{
	unregister_kprobe(&hidhide_kp);
	pr_info("[hidhide] unloaded\n");
}

module_init(hidhide_init);
module_exit(hidhide_exit);
MODULE_LICENSE("GPL");
MODULE_AUTHOR("HIDHide contributors");
MODULE_DESCRIPTION("Disguise external USB keyboards and mice as built-in input devices");
MODULE_VERSION("2.0.0");
