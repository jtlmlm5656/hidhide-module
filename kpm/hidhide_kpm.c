// SPDX-License-Identifier: GPL-2.0
/*
 * hidhide_kpm.c - KernelPatch Module (KPM) version of HIDHide.
 *
 * Hook input_register_device() and rewrite the identity of external USB
 * keyboards and mice. Each input_dev is classified independently by its
 * capability bits, so a dock exposing one keyboard and one mouse yields
 * two input_devs and both are rewritten in the same registration storm.
 * Devices present themselves as builtin I2C input devices.
 * As a KPM, symbols are resolved at load time via kallsyms: one binary,
 * no vermagic binding.
 *
 * v2.0: match by keyboard/mouse capabilities, not by hard-coded VID/PID.
 *   auto mode (vid=0, default): any BUS_USB input_dev that is a keyboard
 *     (EV_KEY letters) or a mouse (EV_REL + buttons) is rewritten.
 *   explicit mode (vid=0xXXXX pid=0xYYYY): only that device is touched.
 *   dual identity: keyboards and mice get distinct builtin identities
 *     (atkbd / i2c/1-0048 and mouse / i2c/1-004c) so both devices on one
 *     dock never collide. name=/phys= still override both uniformly,
 *     kbd_name=/kbd_phys=/mse_name=/mse_phys= override per kind.
 *
 * Hardened build:
 *   - signature strings (hook target, log formats) are XOR-obfuscated so
 *     `strings` / casual static analysis reveals nothing
 *   - module description is deliberately innocuous
 *   - build with: strip --strip-unneeded (drops local symbol names while
 *     keeping relocations resolvable)
 *
 * Load:   ksud kpm load hidhide.kpm "vid=0 pid=0"
 * Reconf: ksud kpm control hidhide "vid=... name=..."
 * Unload: ksud kpm unload hidhide
 */

#include <compiler.h>
#include <kpmodule.h>
#include <linux/printk.h>
#include <common.h>
#include <kputils.h>
#include <linux/string.h>
#include <hook.h>

KPM_NAME("hidhide");
KPM_VERSION("2.2.0");
KPM_LICENSE("GPL v2");
KPM_AUTHOR("HIDHide contributors");
KPM_DESCRIPTION("input device compatibility layer");

/* ------------------------------------------------------------------ *
 * struct input_dev layout (arm64; the head of the struct, up to and
 * including absbit, has been stable for many kernel generations):
 *   +0    const char *name
 *   +8    const char *phys
 *   +16   const char *uniq
 *   +24   struct input_id id { u16 bustype; u16 vendor; u16 product; u16 version; }
 *   +32   unsigned long propbits[1]   (INPUT_PROP_CNT = 0x20)
 *   +40   unsigned long evbit[1]      (EV_CNT = 0x20)
 *   +48   unsigned long keybit[12]    (KEY_CNT = 0x300, 96 bytes)
 *   +144  unsigned long relbit[1]
 *   +152  unsigned long absbit[1]     (ABS_CNT = 0x40)
 * ------------------------------------------------------------------ */
#define OFF_NAME        0
#define OFF_PHYS        8
#define OFF_UNIQ        16
#define OFF_ID_BUSTYPE  24
#define OFF_ID_VENDOR   26
#define OFF_ID_PRODUCT  28
#define OFF_ID_VERSION  30
#define OFF_KEYBIT_W0   48              /* letters: KEY_A(30) KEY_Z(44) */
#define OFF_KEYBIT_W4   (48 + 4 * 8)    /* buttons: BTN_LEFT/RIGHT/MIDDLE */
#define OFF_RELBIT      144             /* REL_X(0) REL_Y(1) */
#define OFF_ABSBIT      152             /* bounds sentinel: covers all reads */

#define KEY_A_MASK      (1ULL << 30)
#define KEY_Z_MASK      (1ULL << 44)
#define BTN_LRM_MASK    0x70000ULL      /* word4 bits 16..18 = 0x110..0x112 */
#define REL_XY_MASK     3ULL            /* REL_X | REL_Y */

#define BUS_USB_VAL     0x03
#define BUS_I2C_VAL     0x18

/* ---- runtime config (set via load args / ctl0) ---- */
static uint16_t target_vid = 0;         /* 0 = auto: use the built-in capability matcher */
static uint16_t target_pid = 0;
static char fake_name[64];              /* manual override, applies to both kinds */
static char fake_phys[64];
static char kbd_name[64];               /* per-kind identities, XOR-filled at init */
static char kbd_phys[64];
static char mse_name[64];
static char mse_phys[64];
static char *(*kernel_kstrdup)(const char *src, unsigned int flags);

/* ---- XOR-obfuscated signature strings (key 0x5A) ---- */
#define XK 0x5A
static const unsigned char enc_sym[] = { 0x33, 0x34, 0x2a, 0x2f, 0x2e, 0x05, 0x28, 0x3f, 0x3d, 0x33, 0x29, 0x2e, 0x3f, 0x28, 0x05, 0x3e, 0x3f, 0x2c, 0x33, 0x39, 0x3f };
static const unsigned char enc_hit[] = { 0x01, 0x32, 0x33, 0x3e, 0x32, 0x33, 0x3e, 0x3f, 0x07, 0x7a, 0x7f, 0x6a, 0x6e, 0x22, 0x60, 0x7f, 0x6a, 0x6e, 0x22, 0x7a, 0x77, 0x64, 0x7a, 0x7f, 0x29, 0x7a, 0x01, 0x7f, 0x29, 0x07, 0x50 };
static const unsigned char enc_init[] = { 0x01, 0x32, 0x33, 0x3e, 0x32, 0x33, 0x3e, 0x3f, 0x07, 0x7a, 0x28, 0x3f, 0x3b, 0x3e, 0x23, 0x7a, 0x2e, 0x3b, 0x28, 0x3d, 0x3f, 0x2e, 0x67, 0x2f, 0x29, 0x38, 0x77, 0x31, 0x38, 0x3e, 0x71, 0x37, 0x35, 0x2f, 0x29, 0x3f, 0x7a, 0x2c, 0x33, 0x3e, 0x67, 0x7f, 0x6a, 0x6e, 0x22, 0x7a, 0x2a, 0x33, 0x3e, 0x67, 0x7f, 0x6a, 0x6e, 0x22, 0x50 };
static const unsigned char enc_ctl[] = { 0x01, 0x32, 0x33, 0x3e, 0x32, 0x33, 0x3e, 0x3f, 0x07, 0x7a, 0x39, 0x3c, 0x3d, 0x7a, 0x2c, 0x33, 0x3e, 0x67, 0x7f, 0x6a, 0x6e, 0x22, 0x7a, 0x2a, 0x33, 0x3e, 0x67, 0x7f, 0x6a, 0x6e, 0x22, 0x7a, 0x34, 0x3b, 0x37, 0x3f, 0x67, 0x7f, 0x29, 0x7a, 0x2a, 0x32, 0x23, 0x29, 0x67, 0x7f, 0x29, 0x50 };
static const unsigned char enc_nosym[] = { 0x01, 0x32, 0x32, 0x07, 0x7a, 0x29, 0x23, 0x37, 0x7a, 0x34, 0x35, 0x2e, 0x7a, 0x3c, 0x35, 0x2f, 0x34, 0x3e, 0x50 };
static const unsigned char enc_herr[] = { 0x01, 0x32, 0x32, 0x07, 0x7a, 0x32, 0x35, 0x35, 0x31, 0x7a, 0x3f, 0x28, 0x28, 0x7a, 0x7f, 0x3e, 0x50 };
static const unsigned char enc_exit[] = { 0x01, 0x32, 0x32, 0x07, 0x7a, 0x35, 0x3c, 0x3c, 0x50 };
static const unsigned char enc_kbdname[] = { 0x3b, 0x2e, 0x31, 0x38, 0x3e };
static const unsigned char enc_msename[] = { 0x37, 0x35, 0x2f, 0x29, 0x3f };
static const unsigned char enc_kbdphys[] = { 0x33, 0x68, 0x39, 0x75, 0x6b, 0x77, 0x6a, 0x6a, 0x6e, 0x62 };
static const unsigned char enc_msephys[] = { 0x33, 0x68, 0x39, 0x75, 0x6b, 0x77, 0x6a, 0x6a, 0x6e, 0x39 };
static const unsigned char enc_kind_kbd[] = { 0x31, 0x3f, 0x23, 0x38, 0x35, 0x3b, 0x28, 0x3e };
static const unsigned char enc_kind_mse[] = { 0x37, 0x35, 0x2f, 0x29, 0x3f };
static const unsigned char enc_dup[] = { 0x31, 0x29, 0x2e, 0x28, 0x3e, 0x2f, 0x2a };

static void xdec(char *dst, const unsigned char *src, int len)
{
	int i;
	for (i = 0; i < len; i++)
		dst[i] = src[i] ^ XK;
	dst[i] = 0;
}

static unsigned long parse_num(const char *s)
{
	unsigned long v = 0;
	int base = 10;
	if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
		base = 16;
		s += 2;
	}
	while (*s) {
		char c = *s;
		int d;
		if (c >= '0' && c <= '9') d = c - '0';
		else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
		else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
		else break;
		if (d >= base) break;
		v = v * base + d;
		s++;
	}
	return v;
}

static void copy_val(char *dst, int dstlen, const char *s)
{
	int i = 0;
	while (*s && *s != ' ' && *s != '\n' && i < dstlen - 1)
		dst[i++] = *s++;
	dst[i] = 0;
}

/*
 * input_dev keeps these pointers after registration. KPM executable/data
 * memory is released when the module is unloaded, so pointing at the module's
 * static buffers would leave dangling pointers. Allocate immutable copies
 * outside KPM module storage instead. They deliberately live until reboot;
 * registrations are rare and each pair is at most 128 bytes.
 */
static char *persistent_copy(const char *src)
{
	if (!kernel_kstrdup)
		return 0;
	/* flags=0 requests a non-reclaiming allocation suitable for this hook. */
	return kernel_kstrdup(src, 0);
}

/* args format: "vid=0 pid=0 [name=x phys=x kbd_name=x kbd_phys=x mse_name=x mse_phys=x]" */
static void parse_args(const char *args)
{
	const char *p = args;
	if (!p) return;
	while (*p) {
		while (*p == ' ') p++;
		if (!*p) break;
		if (!strncmp(p, "vid=", 4))            target_vid = (uint16_t)parse_num(p + 4);
		else if (!strncmp(p, "pid=", 4))       target_pid = (uint16_t)parse_num(p + 4);
		else if (!strncmp(p, "name=", 5))      copy_val(fake_name, sizeof(fake_name), p + 5);
		else if (!strncmp(p, "phys=", 5))      copy_val(fake_phys, sizeof(fake_phys), p + 5);
		else if (!strncmp(p, "kbd_name=", 9))  copy_val(kbd_name, sizeof(kbd_name), p + 9);
		else if (!strncmp(p, "kbd_phys=", 9))  copy_val(kbd_phys, sizeof(kbd_phys), p + 9);
		else if (!strncmp(p, "mse_name=", 9))  copy_val(mse_name, sizeof(mse_name), p + 9);
		else if (!strncmp(p, "mse_phys=", 9))  copy_val(mse_phys, sizeof(mse_phys), p + 9);
		while (*p && *p != ' ') p++;
	}
}

/* keyboard test: EV_KEY letter caps KEY_A + KEY_Z (rejects power buttons etc.) */
static int is_keyboard(uintptr_t dev)
{
	uint64_t keyw0 = *(volatile uint64_t *)(dev + OFF_KEYBIT_W0);
	return (keyw0 & KEY_A_MASK) && (keyw0 & KEY_Z_MASK);
}

/* mouse test: relative axes X/Y plus at least one standard mouse button */
static int is_mouse(uintptr_t dev)
{
	uint64_t rel  = *(volatile uint64_t *)(dev + OFF_RELBIT);
	uint64_t keyw4 = *(volatile uint64_t *)(dev + OFF_KEYBIT_W4);
	return (rel & REL_XY_MASK) && (keyw4 & BTN_LRM_MASK);
}

/* before-callback of hook_wrap1 on input_register_device(dev) */
static void before_input_register(hook_fargs1_t *fargs, void *udata)
{
	uintptr_t dev = (uintptr_t)fargs->args[0];
	uint16_t bustype, vendor, product;
	int kbd;
	char fbuf[64];
	const char *nm, *ph;
	char *name_copy, *phys_copy;

	(void)udata;
	if (!dev || (dev & 7) || is_bad_address((void *)dev) ||
	    is_bad_address((void *)(dev + OFF_ABSBIT)))
		return;

	bustype = *(volatile uint16_t *)(dev + OFF_ID_BUSTYPE);
	if (bustype != BUS_USB_VAL)
		return;

	vendor  = *(volatile uint16_t *)(dev + OFF_ID_VENDOR);
	product = *(volatile uint16_t *)(dev + OFF_ID_PRODUCT);

	/* explicit mode: only the configured device */
	if (target_vid && (vendor != target_vid || product != target_pid))
		return;

	/* auto mode (and explicit sanity): keyboard or mouse, judged independently */
	kbd = is_keyboard(dev);
	if (!kbd && !is_mouse(dev))
		return;

	/* identity selection: manual override wins, else per-kind builtin */
	if (fake_name[0]) {
		nm = fake_name;
		ph = fake_phys[0] ? fake_phys : mse_phys;
	} else {
		nm = kbd ? kbd_name : mse_name;
		ph = kbd ? kbd_phys : mse_phys;
	}

	name_copy = persistent_copy(nm);
	if (!name_copy)
		return;
	phys_copy = persistent_copy(ph);
	if (!phys_copy)
		return;

	*(uint16_t *)(dev + OFF_ID_BUSTYPE) = BUS_I2C_VAL;
	*(uint16_t *)(dev + OFF_ID_VENDOR)  = 0;
	*(uint16_t *)(dev + OFF_ID_PRODUCT) = 0;
	*(uint16_t *)(dev + OFF_ID_VERSION) = 0;  /* USB bcdDevice leaks origin; I2C devices are 0 */

	/* name/phys/uniq are pointers: re-point, never write into them */
	*(const char **)(dev + OFF_NAME) = name_copy;
	*(const char **)(dev + OFF_PHYS) = phys_copy;
	*(const char **)(dev + OFF_UNIQ) = 0;

	xdec(fbuf, enc_hit, sizeof(enc_hit));
	xdec(fbuf + 32, kbd ? enc_kind_kbd : enc_kind_mse,
	     kbd ? sizeof(enc_kind_kbd) : sizeof(enc_kind_mse));
	printk(fbuf, vendor, product, name_copy, fbuf + 32);
}

static void *input_register_device_addr = 0;

static long hidhide_init(const char *args, const char *event, void *__user reserved)
{
	hook_err_t err;
	char sym[24];
	char dup_sym[8];
	char fbuf[96];

	(void)reserved;
	/* fill obfuscated defaults before args may override them */
	if (!kbd_name[0])
		xdec(kbd_name, enc_kbdname, sizeof(enc_kbdname));
	if (!kbd_phys[0])
		xdec(kbd_phys, enc_kbdphys, sizeof(enc_kbdphys));
	if (!mse_name[0])
		xdec(mse_name, enc_msename, sizeof(enc_msename));
	if (!mse_phys[0])
		xdec(mse_phys, enc_msephys, sizeof(enc_msephys));

	parse_args(args);
	xdec(dup_sym, enc_dup, sizeof(enc_dup));
	kernel_kstrdup = (void *)kallsyms_lookup_name(dup_sym);
	if (!kernel_kstrdup) {
		xdec(fbuf, enc_nosym, sizeof(enc_nosym));
		printk(fbuf);
		return -1;
	}

	xdec(sym, enc_sym, sizeof(enc_sym));
	input_register_device_addr = (void *)kallsyms_lookup_name(sym);
	if (!input_register_device_addr) {
		xdec(fbuf, enc_nosym, sizeof(enc_nosym));
		printk(fbuf);
		return -1;
	}

	err = hook_wrap1(input_register_device_addr, before_input_register, 0, 0);
	if (err != HOOK_NO_ERR) {
		xdec(fbuf, enc_herr, sizeof(enc_herr));
		printk(fbuf, err);
		return err;
	}

	xdec(fbuf, enc_init, sizeof(enc_init));
	printk(fbuf, target_vid, target_pid);
	return 0;
}

/* runtime reconfigure: ksud kpm control hidhide "vid=... pid=... name=... phys=..." */
static long hidhide_ctl0(const char *args, char *__user out_msg, int outlen)
{
	char fbuf[64];

	parse_args(args);
	xdec(fbuf, enc_ctl, sizeof(enc_ctl));
	printk(fbuf, target_vid, target_pid,
	       fake_name[0] ? fake_name : kbd_name,
	       fake_phys[0] ? fake_phys : kbd_phys);
	if (out_msg && outlen >= 3)
		compat_copy_to_user(out_msg, "ok\n", 3);
	return 0;
}

static long hidhide_exit(void *__user reserved)
{
	char fbuf[16];

	(void)reserved;
	if (input_register_device_addr)
		hook_unwrap(input_register_device_addr, before_input_register, 0);
	xdec(fbuf, enc_exit, sizeof(enc_exit));
	printk(fbuf);
	return 0;
}

KPM_INIT(hidhide_init);
KPM_CTL0(hidhide_ctl0);
KPM_EXIT(hidhide_exit);
