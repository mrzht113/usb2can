# GD32C113 IO 板：CANopen 节点

Keil 工程：`GD32C113V_EVAL.uvprojx`（ARM Compiler V5.06 / AC5，FreeRTOS RVDS 移植需要 AC5）。按 F7 编译，F8 用 J-Link 下载。

本工程与 `22_cyphal_work` 硬件、引脚、底层驱动、FreeRTOS 框架及 Flash 分区布局完全一致，仅将总线协议与 OTA 替换为 **CANopen（CANopenNode v4，CiA 301 + CiA 401 + CiA 302-3）**。

## Release、Debug 与 Bootloader 三目标一键编译

打开单个工程 `MDK-ARM/GD32C113V_EVAL.uvprojx` 即可管理全部三个目标：
- **单独切换编译/下载**：在 Keil 顶部目标下拉框选择 `Release`、`Debug` 或 `Bootloader`，按 F7 编译、F8 下载。
- **同时编译三个版本**：点击菜单 **Project → Batch Build...**（三个目标已默认勾选 `SelectedForBatchBuild`），点 **Build** 即可一次生成全部产物。

| 配置项 | `Release`（OTA 生产版） | `Debug`（独立调试版） | `Bootloader`（OTA 引导程序） |
|---|---|---|---|
| 宏定义 | `FW_RELEASE=1` | `FW_RELEASE=0` | `BOOTLOADER_BUILD` |
| IROM 地址 / 大小 | `0x08008000` / 96 KB | `0x08000000` / 128 KB | `0x08000000` / 31 KB |
| IRAM 地址 / 大小 | `0x20000000` / `0x7F00`（末尾 256 B 交接区） | `0x20000000` / `0x8000`（完整 32 KB） | `0x20000000` / `0x7F00`（末尾 256 B 交接区） |
| 优化等级 | `-O3` | `-O0`（便于单步断点） | `-O3` |
| 输出目录与文件 | `output_release/app.hex`、`app.bin` | `output_debug/app_debug.hex` | `output_boot/bootloader.hex` |
| 使用方式 | 配合 `Bootloader` 烧录，支持 CANopen OTA | 不需要 Bootloader，直接 F8 烧录调试 | 首次出厂与 `Release` 一起烧录 |

## 硬件与双路 CAN（1 Mbit/s 经典 CAN）

- **CAN0**：PA11 RX / PA12 TX，STB = PB7（拉低工作）
- **CAN1**：PB5 RX / PB6 TX（重映射），STB = PB4（关 JTAG 保留 SWD 后拉低）
- 两路均为 **经典 CAN 1 Mbit/s，采样点 86.7%**（APB1 60 MHz / 4 / 15 tq = 1 + 12 + 2）。支持双路同时接入或仅接单路（未接的一路邮箱卡满 100 ms 自动撤销，不阻塞活跃总线）。
- **软件 I2C（PB8/PB9 共用）**：
  - TCA9555（0x42）：SCL = PB9，SDA = PB8（线序画反，通过独立软件 I2C 配置兼容）
  - M24C64（0xA0）：SCL = PB8，SDA = PB9（若 `#WC` 拉高导致写保护，固件自动降级并置 `APP_F_EEPROM_WP`）
- **微秒时基**：TIMER5（1 MHz + 溢出中断合成 64 位 `micros64()`），不干扰 FreeRTOS SysTick，也不受 J-Link 断开 DWT 冻结影响。
- **调试串口**：USART0（PA9 TX，115200 8N1）。

## 节点 ID 分配规则（与 `22_cyphal_work` 一致，范围 1..127）

按优先级从高到低：
1. **P1 排针跳线**（TCA9555 P1 低 7 位，插上为 1，非 0 即采用）；
2. **M24C64 EEPROM** 中保存的节点 ID；
3. **芯片 UID 哈希**：`20 + crc16(UID) % 100`（20..119）。

## CANopen 协议与对象字典（CANopenNode v4）

- **NMT & 心跳（`0x700 + ID`）**：上电自动进入 `OPERATIONAL`（`0x05`），每 1000 ms 发送一次心跳。支持标准 NMT 启动、停止、预操作、复位通信、复位节点。
- **SDO 服务器（`0x600 + ID` / `0x580 + ID`）**：支持快速与分段传输。
- **EMCY（`0x80 + ID`）**：CAN 总线异常或 TCA9555 通讯失败时自动上报。
- **SYNC（`0x80`）**：支持同步 PDO。

### PDO 映射

- **TPDO1（`0x180 + ID`，周期 100 ms，共 8 字节）**：

| 字节 | 对象 | 类型 | 说明 |
|---|---|---|---|
| 0 | `0x6000:01` | u8 | 8 路 DI（P1 跳线，插上为 1） |
| 1 | `0x6200:01` | u8 | 8 路 DO 回读（LED1~8） |
| 2..3 | `0x6401:01` | i16 | AI 电位器（PB0 ADC，0~4095） |
| 4..5 | `0x6411:01` | i16 | AO 回读（PA4 DAC，0~4095） |
| 6 | `0x2001:01` | u8 | 状态标志（bit0 EEPROM、bit1 9555、bit2 跳线ID、bit4 EEPROM ID、bit5 EEPROM写保护） |
| 7 | `0x2001:02` | u8 | 总线活跃掩码（bit0 CAN0、bit1 CAN1） |

- **RPDO1（`0x200 + ID`，4 字节）**：

| 字节 | 对象 | 类型 | 说明 |
|---|---|---|---|
| 0 | `0x6200:01` | u8 | DO 输出命令（LED1~8 位图，1 = 亮） |
| 1..2 | `0x6411:01` | i16 | AO 输出命令（DAC0 PA4，0~4095） |
| 3 | `0x2002:00` | u8 | LED 模式（0 = 手动/DO 控制，1 = 自动显示节点 ID） |

*(注：通过 SDO 直接写 `0x6200:01` 时会自动切换到手动模式 `0x2002 = 0`。)*

### 常用对象字典

| 索引 | 名称 | 访问 | 说明 |
|---|---|---|---|
| `0x1000` | Device Type | RO | `0x000F0191`（CiA 401 Generic I/O） |
| `0x1008` | Device Name | RO | `"GD32C113_CANOPEN_IO"`（Bootloader 中为 `"GD32C113_CANOPEN_BL"`） |
| `0x1009` / `0x100A` | HW / SW Version | RO | `"1.0"` / `"1.0"`（Bootloader 中 SW 为 `"0.0"`） |
| `0x1018` | Identity | RO | Product Code `0xC113`，Serial Number = 芯片 UID CRC32 |
| `0x1F50:01` | Program Data | WO | CiA 302-3 固件数据 Domain（Bootloader 中支持 SDO 分段/块传输写入 Flash） |
| `0x1F51:01` | Program Control | RW | `0x00`/`0x80` 进 Bootloader、`0x01` 校验并启动、`0x02` 复位、`0x03` 擦除 App |
| `0x1F56:01` | Program Software ID | RO | 当前 App 镜像的 CRC32 |
| `0x1F57:01` | Flash Status ID | RO | OTA 状态/错误码（0=OK，1=下载中，3=向量表非法，4=超 96 KB，5=Flash 错，7=Debug 不支持） |
| `0x2000` | Boot Count | RO | EEPROM 记录的上电次数 |
| `0x2001:01..04` | Board Status | RO | `flags`、`busAlive`、`appSize`、`fwMode`（0=Debug, 1=Release, 2=Bootloader） |
| `0x2002` | LED Mode | RW | 0 = 手动 DO 控制，1 = 自动显示节点 ID |

## LED 指示

- **LED1~8（TCA9555 P0）**：自动模式下低 7 位显示节点 ID、最高位 1 Hz 闪；手动模式下按 DO 位图亮灭；NMT `STOPPED` 时熄灭。
- **LED9（PB1 运行灯）**：`OPERATIONAL` 1 Hz 闪；`PRE-OPERATIONAL` 0.5 Hz 慢闪；`STOPPED` 4 Hz 快闪；Bootloader 升级写入时每 256 B 翻转。
- **LED10（PB2 CAN 灯）**：CAN 收发活动时亮 20 ms。

## OTA 升级

Release 版需要配合 `../bootloader/MDK-ARM/Bootloader.uvprojx` 使用，详见 [bootloader/README.md](../bootloader/README.md)。
