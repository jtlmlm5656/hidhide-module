# 架构说明

## 注册阶段重写

Linux 输入驱动在调用 `input_register_device()` 前已经填好 `input_dev`。HIDHide 在这一点
执行前置回调，确认设备满足目标条件，然后修改：

- `id.bustype`
- `id.vendor`
- `id.product`
- `id.version`
- `name`
- `phys`
- `uniq`

因此 evdev、Android InputReader 和 `/proc/bus/input/devices` 看到的是修改后的身份。
模块不修改键鼠事件数据、时序或报告内容，只改身份字段。

## 匹配策略（键盘 + 鼠标）

匹配基于输入能力位，而非固定 VID/PID：

- **键盘**：`EV_KEY` 且 `KEY_A` 与 `KEY_Z` 同时置位（字母区齐全，排除电源键/遥控器）。
- **鼠标**：`EV_REL` 且 `REL_X`/`REL_Y` 置位，并至少有一个鼠标按键
  （`BTN_LEFT`/`BTN_RIGHT`/`BTN_MIDDLE`）。

每个 `input_dev` 在回调里**独立**做上述判断。USB 拓展坞上的键盘和鼠标内核会分别注册为
两个 `input_dev`，因此两者都会命中并被伪装；若某个复合 HID 把键鼠能力放在同一个
`input_dev` 里，也可由"键或鼠"的或逻辑命中。显式 VID/PID 模式只是额外收紧 USB 身份，
能力校验仍然生效。

## 双身份

键盘和鼠标默认使用不同的内置身份，避免拓展坞下两个设备同名：

- 键盘：`atkbd` / `i2c/1-0048`
- 鼠标：`mouse` / `i2c/1-004c`

LKM 支持以下参数定制身份：

- `fake_name` / `fake_phys`：手动统一覆盖，两类设备共用同一身份；
- `kbd_name` / `kbd_phys` / `mse_name` / `mse_phys`：分别定制键盘、鼠标身份。

## 实现（双引擎）

**KPM**（`kpm/hidhide_kpm.c`）通过 KernelPatch `hook_wrap1` 安装 inline hook，
运行时经 kallsyms 解析 `input_register_device`，并按 arm64 `struct input_dev`
头部已知偏移读取能力位。无 vermagic 与符号 CRC 绑定，在装有 KernelPatch 引擎的
设备上通用。

**LKM**（`hidhide.c`）使用内核 kprobe 挂接 `input_register_device()`，并通过目标
内核头文件访问结构字段与能力位测试宏（`test_bit`）。它不使用硬编码字段偏移，
依赖 GKI 同 KMI 代内的符号 CRC 冻结；内核在 MODVERSIONS 下忽略 vermagic 版本
前缀（`kernel/module/version.c: same_magic`），因此一代 GKI 一个构建即可覆盖
该代全部设备。仓库通过 `.github/workflows/build-lkm.yml` 的 AOSP 官方流程矩阵
编译各代产物。

## 字符串生命周期

输入设备注册后会长期保存 `name` 和 `phys` 指针。不能让这些指针指向可能在卸载时释放的
模块静态数据。LKM 会为每次成功重写分配不可变副本，并让其存活至设备重启。
这是有意的小额、有限内存保留，用来避免卸载后的悬空指针。

## 启动顺序

`post-fs-data.sh` 尽早加载模块。若加载失败，`service.sh` 会在服务阶段重试。
对于模块加载前已经枚举的 USB 键鼠，服务脚本会按能力位识别它们，并通过 USB
`authorized` 节点触发重新枚举，再由钩子处理。同一拓展坞上的多个设备会在一轮扫描中全部处理。
