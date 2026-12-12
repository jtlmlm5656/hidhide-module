# HIDHide Module

HIDHide 是一个面向 Android root 环境的外部 HID 设备身份伪装模块。它在
`input_register_device()` 注册阶段匹配外部 HID 输入设备，并重写其输入层身份。
内置匹配策略针对 **USB 键盘与鼠标**（按输入能力位识别），使 Android 将它们
按内置 I²C 输入设备处理。键盘和鼠标各自独立匹配：接在同一个 USB 拓展坞上的
一个键盘和一个鼠标会同时被伪装。

仓库只包含 HIDHide 模块本身，不包含外设实现、控制端、设备固件或测试设备数据。

## 功能

- **双引擎，刷入即用**：
  - KPM（`kpm/`）：通过 KernelPatch inline hook 工作，无 vermagic、无符号 CRC
    绑定，在装有 KernelPatch 引擎（APatch / SukiSU / KPatch-Next）的设备上通用。
  - LKM（`hidhide.c`）：使用内核原生 kprobe，通过内核头文件的 `test_bit` 读取
    能力位，无硬编码偏移；按 GKI 内核代际矩阵编译，覆盖无 KPatch 引擎的设备。
- 自动模式（默认）：匹配所有 `BUS_USB` 键盘（`EV_KEY` + `KEY_A` + `KEY_Z`）和鼠标
  （`EV_REL` + `REL_X/Y` + 鼠标按键），不依赖 VID/PID。
- 多设备支持：每个 `input_dev` 独立判断，同一拓展坞上的键盘和鼠标同时被伪装；
  键鼠合并在一个 `input_dev` 的复合设备同样命中。
- 双身份：键盘与鼠标默认使用不同的内置身份（`atkbd` / `i2c/1-0048` 与
  `mouse` / `i2c/1-004c`），避免同名冲突；可用参数统一手动覆盖。
- 指定模式：仅匹配配置的 VID/PID（仍需通过键鼠能力校验）。
- KernelSU WebUI：查看设备、修改目标身份并生成诊断报告。
- 启动恢复：处理模块加载前已经完成枚举的 USB 键盘和鼠标。
- 云端构建：GitHub Actions 一键产出 KPM + LKM 矩阵的通用安装包
  `HIDHide-Universal.zip`。

## 重要限制

这是高风险内核代码。LKM 依赖 GKI KMI 代内符号 CRC 冻结（内核在 MODVERSIONS
下忽略 vermagic 版本前缀，见 `kernel/module/version.c: same_magic`），跨代或
非 GKI 厂商内核需要重新编译；CRC 不匹配时 `insmod` 安全报错。KPM 依赖
arm64 上 `struct input_dev` 头部字段布局与 KernelPatch ABI。未经验证的设备
可能加载失败，严重时可能崩溃或无法启动。请先准备可恢复的启动镜像，并在测试
设备上验证。

本项目用于兼容性研究和自有设备测试。不得用它规避平台规则、安全控制或第三方服务条款。

## 目录

```text
.
├── kpm/                  # KernelPatch Module 源码与 Makefile
├── webroot/              # KernelSU WebUI
├── docs/                 # 安装和架构说明
├── scripts/              # 发布前自检
├── hidhide.c             # kprobe LKM 源码
├── load.sh               # 双引擎加载器（KPM 优先，LKM 兜底）
├── service.sh            # 启动恢复与诊断
├── collect.sh            # 诊断报告生成器
└── pack.sh               # 生成可安装 ZIP
```

## 构建（推荐：GitHub Actions 云端构建）

`.github/workflows/build-lkm.yml` 一条流水线完成全部产物：

1. **KPM**：拉取固定 commit 的 [KernelPatch](https://github.com/bmax121/KernelPatch)
   源码 + ARM 裸机工具链，编译 `kpm/hidhide.kpm`；
2. **LKM 矩阵**：用 AOSP `repo` 同步 5 代 GKI 内核
   （`common-android13-5.10` / `common-android13-5.15` / `common-android14-6.1` /
   `common-android15-6.6` / `common-android16-6.12`），全量编译取得
   `Module.symvers`，外部模块方式编译出 `ko/hidhide-<gen>.ko`；
3. **打包**：汇总为含 KPM + 全部 LKM 的 `HIDHide-Universal.zip`。

push 后在 Actions 页等待构建完成，Artifacts 下载 `HIDHide-Universal` 即可。
适配新 GKI 代际时在矩阵中加一行即可；非 GKI 设备需按其内核源码单独编译 `.ko`
（见下）。

## 本地构建

```bash
# KPM：需要 KernelPatch 源码与 aarch64-none-elf 工具链
git clone https://github.com/bmax121/KernelPatch.git KernelPatch
make -C kpm KP_DIR=$PWD/KernelPatch TARGET_COMPILE=/path/to/aarch64-none-elf-

# LKM：需要与目标设备同源的内核 out/（含 Module.symvers）
make O=<内核out目录> ARCH=arm64 CC=clang LLVM=1 M=$PWD modules
```

## 打包

```bash
./pack.sh    # 自动包含 kpm/hidhide.kpm、hidhide.ko 或 ko/ 矩阵（存在即打包）
```

输出位于 `dist/HIDHide-KSU.zip`，同时生成 SHA-256 文件。

安装与验证步骤见 [docs/INSTALL.md](docs/INSTALL.md)。

## 发布前检查

```bash
./scripts/check-release.sh
```

该检查会拒绝归档、日志、编译产物、设备镜像、绝对路径和常见密钥材料。

## 许可证

本项目采用 [GPL-2.0-only](LICENSE)。KernelPatch 是独立的上游项目，请遵守其许可证。
