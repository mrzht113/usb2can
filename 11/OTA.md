# OTA 固件升级与 bootloader

## Debug / Release

用一个宏 `FW_RELEASE` 区分，由 CMake 选项控制（默认 Debug）：

| | Debug（`FW_RELEASE=0`，默认） | Release（`-DFW_RELEASE=ON`） |
|---|---|---|
| 链接地址 | 0x08000000 | 0x08004000（槽 A） |
| 烧录 | 只烧 `app_debug.hex`，直接运行 | `bootloader.hex` + `app.hex` |
| OTA | 关闭（不报告 `U2C_FEAT_OTA`，升级命令返回“不支持”） | 开启，升级文件 `app.bin` |
| 构建目录 | `build/cc` | `build/release` |

```bash
cmake -S . -B build/cc      -G Ninja -DCMAKE_BUILD_TYPE=debug_GCC_NUCLEO-C542RC -DTOOLCHAIN_FILE=GCC.14.3.1.cmake                 # Debug
cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=debug_GCC_NUCLEO-C542RC -DTOOLCHAIN_FILE=GCC.14.3.1.cmake -DFW_RELEASE=ON # Release
```

链接地址由 CMake 生成的 `usb2can_memory.ld` 决定（链接脚本里是 `INCLUDE usb2can_memory.ld`），只维护一份链接脚本；
代码里用 `#if FW_RELEASE` 区分（见 `myapp/fw_version.h`）。`11/output/` 里是当前的 4 个文件。

## Release 的两个 hex

| 文件 | 地址 | 大小 | 构建 |
|---|---|---|---|
| `bootloader.hex` | 0x08000000 | ≤ 16 KB（当前约 2.4 KB） | `bootloader/` 独立工程 |
| `app.hex` / `app.bin` | 0x08004000 | ≤ 104 KB（当前约 66 KB） | 主工程，链接到槽 A |

`app.hex` 与 `bootloader.hex` 一起用 ST-Link 烧录（出厂/首次）；之后通过 USB 用 `app.bin`（或 `app.hex`）做 OTA 升级。
Release 的 app 不能单独运行（0x08000000 必须有 bootloader）；调试时用 Debug 版。

```bash
# 需要 CubeIDE 自带的 arm-none-eabi-gcc、ninja 在 PATH 中
cmake -S bootloader -B build/bootloader -G Ninja && cmake --build build/bootloader     # -> build/bootloader/bootloader.hex
cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=debug_GCC_NUCLEO-C542RC -DTOOLCHAIN_FILE=GCC.14.3.1.cmake \
      -DFW_RELEASE=ON -DAPP_FW_VERSION=0x0201 && cmake --build build/release          # -> build/release/app.hex、app.bin

# 首次烧录
STM32_Programmer_CLI -c port=SWD -e all
STM32_Programmer_CLI -c port=SWD -w build/bootloader/bootloader.hex -v
STM32_Programmer_CLI -c port=SWD -w build/release/app.hex -v -rst
```

## Flash 分区（STM32C542RC，256 KB，双 Bank，8 KB 页）

```
Bank1 0x08000000  页 0-1   bootloader            16 KB
      0x08004000  页 2-14  槽 A：运行区          104 KB
      0x0801E000  页 15    保留（app 数据）        8 KB
Bank2 0x08020000  页 0-12  槽 B：下载区          104 KB
      0x0803A000  页 13    交换暂存页              8 KB
      0x0803C000  页 14-15 状态日志（两页轮换）   16 KB
```

app 在 Bank1 运行、写 Bank2 的槽 B，双 Bank 读写互不阻塞：下载固件时 CAN 收发照常进行。
定义在 `ota/ota_layout.h`，bootloader 与 app 共用；Release 版链接到 0x08004000（见上文 Debug / Release）。

## 升级流程

```
app（旧）                         bootloader                        app（新）
OTA_BEGIN  擦槽 B
OTA_WRITE  ×N 写槽 B（CAN 不停）
OTA_FINISH 校验 CRC32 + 向量表
           记日志 PENDING
REBOOT ─────────────────────────▶ 校验槽 B
                                  A↔B 逐页交换（每步记日志）
                                  TRIAL，试运行次数 +1
                                  启动 8 s 看门狗 ──────────────▶  喂狗
                                                                  USB 连接 3 s 后自动确认
                                                                  （或主机 OTA_CONFIRM）
                                                                  日志 IDLE / 升级成功
```

- **回滚**：新固件连续 3 次启动都没有确认（崩溃、卡死被看门狗复位），bootloader 再交换一次，恢复旧固件，结果为“已回滚”。旧固件同时保存在槽 B，新固件也不丢。
- **掉电安全**：交换的每一步都先擦目标页，再从一个仍然完好的源复制；每步完成后写一条日志。任何时刻断电，下次上电从日志记录的那一步重做即可。
- **状态日志**：每条 48 字节（3 个 Quad-Word，ECC 单元只写一次），带 CRC32；只追加，写满一页换另一页，写到一半断电的记录会被忽略。
- **bootloader 本身**：只用 LL 头文件和 CMSIS，不含 USB、RTOS、HAL 状态，出错概率低；它自己不能被 OTA 升级（避免变砖），需要 ST-Link。

## 工具

- 上位机菜单 **设备 → 固件升级 (OTA)…**：显示设备与镜像版本、进度、日志；可手动确认试运行中的固件。
- 命令行 `can_view/build/u2c_ota.exe`：`info`、`image <文件>`、`flash <文件>`（完整升级）、`upload`、`reboot`、`confirm`、`wait`。

## 已在板子上验证

| 测试 | 结果 |
|---|---|
| v2.1 → v2.2 正常升级 | 通过，3.1 s（写入约 80 KB/s） |
| 升级到不确认、不喂狗的测试固件（`-DAPP_OTA_TEST_BROKEN=ON`） | 通过：试运行 1→2→3 次后第 28 s 自动回滚 |
| 交换到第 0 页第 2 步时停机并硬复位 | 通过：bootloader 从断点续做，新固件正常启动并确认 |
| 状态日志写满换页 | 通过（217 条记录跨两页） |
| 上位机界面升级 v2.2 → v2.1 | 通过，约 4 s |
| 升级后 CAN 回归（`u2c_hwtest usb COM6`） | 全部通过 |

注意：设备运行时不要用 ST-Link 热连接读取 Flash，这会让设备暂停，USB 失去响应（复位即可恢复），测试时曾因此误判。
