# usb2can

USB2CAN / GD32C113 CANopen 相关工程合集。

## 目录

| 目录 | 内容 |
|---|---|
| `can_view/` | Qt 6 CAN 上位机：报文显示、录制/回放、插件式协议解析（CANopen / Cyphal / DroneCAN / J1939），以及 CANopen 维护页（SDO、CiA 302-3 OTA、主站交接、RPDO/SYNC 跑马灯）。详见 `can_view/README.md`。 |
| `can_view/sdk/` | 第三方协议插件 SDK（`canplugin.h`、`canviewhost.h`、模板工程）。 |
| `realIO/` | GD32C113V EVAL 固件工程：CANopen 从站 / 主站、Bootloader、OTA。Keil MDK 工程在各自 `MDK-ARM/` 下。 |
| `11/` | STM32C5 USB2CAN 固件（CMake + STM32Cube 驱动）。 |
| `protocol/` | 协议相关文档/说明。 |

## 构建提示

- `can_view`：Qt 6.8 + CMake（Ninja）或 qmake，编译产物在 `build/`（已忽略）。
- `realIO` 固件：Keil MDK（ARMCC AC5），三目标 `Release` / `Debug` / `Bootloader`。
- `11`：CMake + arm-none-eabi / STM32Cube 工具链。

仓库只包含源码与文档；`*.bin`、`*.hex`、`*.elf`、构建目录等已在 `.gitignore` 中排除。
