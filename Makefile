# hidhide.ko build
#
# The module MUST be built against the exact kernel the device runs
# (`uname -r` on the phone). Otherwise insmod fails with
# "Invalid module format" (vermagic mismatch).
#
# Supported build modes:
#
# 1) kleaf (Bazel/DDK, used by CI for android14+ GKI):
#    kleaf invokes `make -C <pkg> M=<pkg> O=... KERNEL_SRC=<kernel src>`
#    without an explicit goal, so `modules` must be the FIRST target.
#    Toolchain args come in via $(KBUILD_OPTIONS) (same as kleaf's
#    gen_makefiles.py template).
#
# 2) Legacy external-module build:
#    make KDIR=/path/to/kernel-source ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu-
#
# Native build on a Linux box with headers installed:
#    make

ifneq ($(KERNELRELEASE),)
# Kbuild context: kernel build system includes this file via M=
obj-m := hidhide.o
else ifeq ($(KERNEL_SRC),)
# ---- legacy mode (KERNEL_SRC not set by kleaf) ----
KDIR          ?= /lib/modules/$(shell uname -r)/build
ARCH          ?= arm64
CROSS_COMPILE ?=

.PHONY: all clean
all:
	$(MAKE) -C $(KDIR) M=$(PWD) ARCH=$(ARCH) CROSS_COMPILE=$(CROSS_COMPILE) modules
clean:
	$(MAKE) -C $(KDIR) M=$(PWD) ARCH=$(ARCH) CROSS_COMPILE=$(CROSS_COMPILE) clean
else
# ---- kleaf mode (mirrors kleaf gen_makefiles.py template) ----
# `modules` first => default goal when kleaf calls make with no target
.PHONY: modules modules_install clean compile_commands.json
modules modules_install clean compile_commands.json:
	$(MAKE) -C $(KERNEL_SRC) M=$(M) $(KBUILD_OPTIONS) \
	    $(@)
endif
