# Changelog

## 2.1.0

- 移除 KPM 实现，只保留 kprobe LKM（钩子目标与键鼠匹配逻辑完全不变）。
- LKM 通过内核头文件 `test_bit` 读取能力位，无硬编码结构偏移。
- 新增 GitHub Actions `build-lkm.yml`：按 AOSP 官方流程复刻目标设备 GKI 内核
  （common-android16-6.12 @ 指定 commit），全量编译获取 `Module.symvers`，
  对齐 `KERNELRELEASE` 后编译出 vermagic 精确匹配的 `hidhide.ko` 并打包 ZIP。
- 加载器、安装钩子、诊断报告与 WebUI 同步清理为 LKM-only。

## 2.0.0

- 匹配目标从 USB 多点触摸改为 **USB 键盘与鼠标**（按输入能力位识别，不依赖 VID/PID）。
- 每个 `input_dev` 独立判断，同一拓展坞上的键盘和鼠标会同时被伪装；键鼠复合设备同样命中。
- 键盘与鼠标默认使用不同的内置身份（`atkbd`/`i2c/1-0048` 与 `mouse`/`i2c/1-004c`），可用参数分别定制或统一覆盖。
- `service.sh` 启动恢复逻辑改为识别并重新枚举残留的 USB 键鼠。
- 诊断报告按"键鼠是否都变为内置"给出 PASS / PARTIAL / REVIEW 结论。
- WebUI、README、架构与安装文档同步更新。

## 1.5.0

- 首个独立开源仓库版本。
- KPM 与 LKM 为注册后的设备名称分配持久副本，避免模块卸载后产生悬空指针。
- 诊断报告默认隐藏输入设备唯一标识，并增加分享前审阅提示。
- 打包产物统一写入 `dist/` 并生成可直接校验的 SHA-256 文件。
- 增加发布卫生检查、CI、安装说明、安全策略和贡献指南。
