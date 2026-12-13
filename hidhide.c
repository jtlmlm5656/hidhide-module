// SPDX-License-Identifier: GPL-2.0
/*
 * hidhide.c - Rewrite an external HID keyboard/mouse identity so it
 * presents as a built-in input device.
 *
 * A kprobe pre-handler on input_register_device() sees the fully populated
 * struct input_dev and rewrites identity fields for matching devices.
 * Everything above the input core (evdev, getevent, Android InputReader,
 * isExternal(), /proc/bus/input/devices, uevent) then sees a built-in device.
 *
 * Matching is by CAPABILITY, independently per input_dev:
 *   keyboard: EV_KEY + KEY_A + KEY_Z
 *   mouse:    EV_REL + REL_X + REL_Y + a mouse button
 * Both buses are matched: USB (0003) and Bluetooth uhid (0005).
 *
 * Design note: this build intentionally avoids module_param() and kstrdup()
 * so the module's symbol dependencies stay within the GKI KMI symbols whose
 * CRCs are frozen across devices. This lets one prebuilt .ko work across a
 * GKI generation after patching only module_layout's CRC to the target
 * kernel (see patch_crc.py). Identity overrides are compile-time constants.
 */

#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/kprobes.h>
#include <linux/input.h>
#include <linux/string.h>
#include <asm/ptrace.h>

/* GKI kernels (arm64) don't define PT_REGS_PARM* in public headers.
 * On arm64, arg0 of a function call is x0 => regs->regs[0]. */
#ifndef PT_REGS_PARM1
#define PT_REGS_PARM1(regs) ((regs)->regs[0])
#endif

/* Compile-time identity config (edit + rebuild to change). */
#define TARGET_VID      0x0000   /* 0 = auto-match any USB/BT keyboard+mouse */
#define TARGET_PID      0x0000
#define KBD_NAME        "atkbd"
#define KBD_PHYS        "i2c/1-0048"
#define MSE_NAME        "mouse"
#define MSE_PHYS        "i2c/1-004c"

/* Persistent buffers: input_dev keeps these pointers for its lifetime.
 * We only overwrite them while the kprobe is installed; on unload we
 * unregister the kprobe first, so there is no dangling access. */
static char name_kbd_buf[32];
static char phys_kbd_buf[32];
static char name_mse_buf[32];
static char phys_mse_buf[32];

static int is_kbd(struct input_dev *dev)
{
	return test_bit(EV_KEY, dev->evbit) &&
	       test_bit(KEY_A, dev->keybit) &&
	       test_bit(KEY_Z, dev->keybit);
}

static int is_mse(struct input_dev *dev)
{
	return test_bit(EV_REL, dev->evbit) &&
	       test_bit(REL_X, dev->relbit) &&
	       test_bit(REL_Y, dev->relbit) &&
	       (test_bit(BTN_LEFT, dev->keybit) ||
	        test_bit(BTN_RIGHT, dev->keybit) ||
	        test_bit(BTN_MIDDLE, dev->keybit));
}

static void set_id(char *dst, const char *src)
{
	int i;
	for (i = 0; i < 31 && src[i]; i++)
		dst[i] = src[i];
	dst[i] = '\0';
}

static int __kprobes hidhide_pre(struct kprobe *p, struct pt_regs *regs)
{
	struct input_dev *dev = (struct input_dev *)PT_REGS_PARM1(regs);
	int kbd, mse;
	const char *nm, *ph;
	char *name_buf, *phys_buf;

	if (!dev)
		return 0;

	/* External HID arrives over USB (0003) or Bluetooth uhid (0005). */
	if (dev->id.bustype != BUS_USB && dev->id.bustype != BUS_BLUETOOTH)
		return 0;

#if TARGET_VID
	if (dev->id.vendor != TARGET_VID || dev->id.product != TARGET_PID)
		return 0;
#endif

	kbd = is_kbd(dev);
	mse = is_mse(dev);
	if (!kbd && mse == 0)
		return 0;

	if (kbd) {
		nm = KBD_NAME; ph = KBD_PHYS;
		name_buf = name_kbd_buf; phys_buf = phys_kbd_buf;
	} else {
		nm = MSE_NAME; ph = MSE_PHYS;
		name_buf = name_mse_buf; phys_buf = phys_mse_buf;
	}
	set_id(name_buf, nm);
	set_id(phys_buf, ph);

	dev->id.bustype = BUS_I2C;   /* pretend internal bus */
	dev->id.vendor  = 0;
	dev->id.product = 0;
	dev->id.version = 0;
	dev->name = name_buf;
	dev->phys = phys_buf;
	dev->uniq = NULL;

	pr_info("[hidhide] %s disguised as \"%s\" (%s)\n",
		(kbd && mse) ? "kbd+mouse" : (kbd ? "keyboard" : "mouse"), nm, ph);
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
	pr_info("[hidhide] loaded (LKM, USB+BT kbd/mouse)\n");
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
MODULE_DESCRIPTION("Disguise external USB/BT keyboards and mice as built-in input (LKM)");
MODULE_VERSION("2.3.0");
