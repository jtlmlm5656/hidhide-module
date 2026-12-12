# HIDHide Module

HIDHide 是一个面向 Android root 环境的外部 HID 设备身份伪装模块。它在
`input_register_device()` 注册阶段匹配外部 HID 输入设备，并重写其输入层身份。
内置匹配策略针对 **USB 键盘与鼠标**（按输入能力位识别），使 Android 将它们
按内置 I²C 输入设备处理。键盘和鼠标各自独立匹配：接在同一个 USB 拓展坞上的
一个键盘和一个鼠标会同时被伪装。

仓库只包含 HIDHide 模块本身，不包含外设实现、控制端、设备固件或测试设备数据。

## 功能

- LKM 实现：使用内核原生 kprobe，通过内核头文件的 `test_bit` 读取能力位，无硬编码偏移。
- 自动模式（默认）：匹配所有 `BUS_USB` 键盘（`EV_KEY` + `KEY_A` + `KEY_Z`）和鼠标
  （`EV_REL` + `REL_X/Y` + 鼠标按键），不依赖 VID/PID。
- 多设备支持：每个 `input_dev` 独立判断，同一拓展坞上的键盘和鼠标同时被伪装；
  键鼠合并在一个 `input_dev` 的复合设备同样命中。
- 双身份：键盘与鼠标默认使用不同的内置身份（`atkbd` / `i2c/1-0048` 与
  `mouse` / `i2c/1-004c`），避免同名冲突；可用参数统一手动覆盖。
- 指定模式：仅匹配配置的 VID/PID（仍需通过键鼠能力校验）。
- KernelSU WebUI：查看设备、修改目标身份并生成诊断报告。
- 启动恢复：处理模块加载前已经完成枚举的 USB 键盘和鼠标。
- 云端构建：GitHub Actions 按 AOSP 官方流程复刻目标设备 GKI 内核并编译出精确匹配的 `.ko`。

## 重要限制

这是高风险内核代码。LKM 必须针对设备正在运行的内核精确编译（vermagic 与
`CONFIG_MODVERSIONS` 符号 CRC 均需匹配），否则 `insmod` 拒绝加载。未经验证的设备可能
加载失败，严重时可能崩溃或无法启动。请先准备可恢复的启动镜像，并在测试设备上验证。

本项目用于兼容性研究和自有设备测试。不得用它规避平台规则、安全控制或第三方服务条款。

## 目录

```text
.
├── webroot/              # KernelSU WebUI
├── docs/                 # 安装和架构说明
├── scripts/              # 发布前自检
├── hidhide.c             # kprobe LKM 源码
├── load.sh               # LKM 加载器
├── service.sh            # 启动恢复与诊断
├── collect.sh            # 诊断报告生成器
└── pack.sh               # 生成可安装 ZIP
```

## 构建（推荐：GitHub Actions 云端构建）

`.github/workflows/build-lkm.yml` 会：

1. 用 AOSP `repo` 同步 `common-android16-6.12` 内核树；
2. checkout 到目标设备内核完全相同的 commit；
3. 官方 `build.sh` 全量编译（产出含 `CONFIG_MODVERSIONS` 符号 CRC 的 `Module.symvers`）；
4. 将 `KERNELRELEASE` 精确对齐设备 `uname -r`，使模块 vermagic 与设备一致；
5. 外部模块方式编译 `hidhide.ko` 并打包成可安装 ZIP。

push 后在 Actions 页等待构建完成，Artifacts 下载 `hidhide-lkm` 即可。
适配新设备时只需修改 workflow 顶部的 `KVER` / `KVER_SUFFIX` / `KCOMMIT` / `KBRANCH`。

## 本地构建

需要 Linux 环境与 Android clang：

```bash
# 前提：内核树已按上述流程 build 完成（out/ 含 Module.symvers）
make O=<内核out目录> ARCH=arm64 CC=clang LLVM=1 M=$PWD modules
```

`out` 必须与设备内核同源编译，否则 vermagic / 符号 CRC 不匹配，`insmod` 拒绝加载。

## 打包

先生成 `hidhide.ko`，再执行：

```bash
./pack.sh
```

安装与验证步骤见 [docs/INSTALL.md](docs/INSTALL.md)。

## 发布前检查

```bash
./scripts/check-release.sh
```

该检查会拒绝归档、日志、编译产物、设备镜像、绝对路径和常见密钥材料。

## 许可证

本项目采用 [GPL-2.0-only](LICENSE)。
