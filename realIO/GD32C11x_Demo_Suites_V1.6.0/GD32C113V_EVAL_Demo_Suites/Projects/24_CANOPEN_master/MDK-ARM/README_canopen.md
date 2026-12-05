# GD32C113 IO 板：CANopen 主站（Master）

Keil 工程：`MDK-ARM/GD32C113V_EVAL.uvprojx`（ARM Compiler V5.06 / AC5，FreeRTOS + CANopenNode v4）。
与 `23_CANOPEN` 从站硬件、双路 CAN 1 Mbit/s 驱动、Flash/RAM 分区及三目标 Keil Batch Build 完全配套。

## 三目标配置（Project → Batch Build 一键编译）

| 目标 | 链接地址（IROM / IRAM） | 宏与优化 | 产物 | 说明 |
|---|---|---|---|---|
| `Release` | `0x08008000` (96 KB) / `0x7F00` | `FW_RELEASE=1`, `-O3` | `output_release/app.hex`、`app.bin` | 配合 Bootloader 运行，支持主站自身 OTA |
| `Debug` | `0x08000000` (128 KB) / `0x8000` | `FW_RELEASE=0`, `-O0` | `output_debug/app_debug.hex` | 独立调试版，直接 F8 下载运行 |
| `Bootloader` | `0x08000000` (31 KB) / `0x7F00` | `BOOTLOADER_BUILD`, `-O3` | `output_boot/bootloader.hex` | CiA 302-3 SDO 引导程序（`GD32C113_CANOPEN_MBL`） |

## 主站核心能力

- **固定主站节点 ID**：`1`（`0x01`），避免与 `23_CANOPEN` 从站（UID 哈希 `20..119`）冲突；自身每秒发布主站心跳 `0x701`。
- **动态发现从站（最多 16 个）**：自动监听 `0x701..0x77F` 心跳（3.5 s 离线超时），上线/离线/状态变化实时打印到串口。
- **自动 SDO 识别**：新从站上线后，自动通过 `CO_SDOclient` 读取 `0x1008`（设备名）、`0x1018:02`（产品码）、`0x1F56:01`（App CRC32）。
- **自动 NMT 拉起**：上电广播一次 NMT Start；运行中发现 `PRE-OP`/`BOOTUP` 的非 Bootloader 从站自动发 NMT Start（可用 `autostart off` 关闭）。
- **双向 PDO 硬件联动（默认开启 `demo on`）**：
  - **主站 → 从站（RPDO1 `0x200 + slave_id`，每 200 ms）**：
    - 主站 **P1 跳线全开**时：自动输出 8 位流水跑马灯控制所有在线从站的 LED1~8；
    - 主站 **P1 跳线非 0**时：主站 P1 跳线直接镜像控制所有在线从站的 LED1~8；
    - 主站 **PB0 电位器 ADC** 实时透传给所有在线从站的 **PA4 DAC**。
  - **从站 → 主站（TPDO1 `0x180 + slave_id`）**：实时接收所有从站 DI/DO/AI/AO/标志/总线状态，并将首个在线从站的 AI 电位器值镜像到主站本地 DAC。
- **EMCY 监控（`0x081..0x0FF`）**：捕获从站紧急报文并立即打印错误码。
- **SYNC 发生器（`0x80`）**：支持通过 `sync <period_ms>` 动态开启/关闭周期 SYNC。
- **远程接管（上位机维护/OTA 用）**：对象字典 `0x2002:00`（u8，SDO 读写）：
  - `0` = 正常运行；
  - `1` = 让出总线：暂停 demo RPDO、SYNC 和 SDO Client 轮询，不再自动 NMT 拉起从站；
    主站心跳和 SDO 服务器保持可用，写回 `0` 立即恢复。
  
  这样 can_view 等上位机可以先接管总线做 SDO/OTA，再交还主站。注意接管状态不保存在 Flash，
  主站断电重启即恢复；上位机异常退出时给主站断电重启即可。
- **主站自身 SDO 服务器 + OTA**：保留 `0x601`/`0x581` 与 `0x1F50..0x1F57`，主站板本身也可通过 CANopen OTA 升级。

## 主站 LED 指示

- **LED1~8（TCA9555 P0）**：有在线从站时，同步显示当前下发给从站的 DO 位图（便于肉眼与从站比对）；无从站在线时，LED1 与 LED8 交替慢闪表示搜索中。
- **LED9（PB1 运行灯）**：有在线从站 1 Hz 闪；无从站 0.5 Hz 慢闪。
- **LED10（PB2 CAN 灯）**：CAN 收发活动时亮 20 ms。

## USART0 交互命令行（PA9 TX / PA10 RX，115200 8N1）

```text
help                                       查看帮助
list / ls                                  查看已发现从站列表及实时 DI/DO/AI/AO/EMCY
nmt <id|all> <start|stop|preop|reset|resetcomm>
do  <id|all> <hex> [auto]                  通过 RPDO1 设置从站 LED1~8（如 do 91 55 或 do all 00 auto）
ao  <id|all> <0..4095>                     通过 RPDO1 设置从站 DAC 输出
sdor <id> <idx_hex> <sub_hex>              SDO 读取从站对象（如 sdor 91 1008 0）
sdow <id> <idx_hex> <sub_hex> <1|2|4> <val_hex>  SDO 写入从站对象（如 sdow 91 6200 1 1 0F）
demo <on|off>                              开关跑马灯 / 电位器自动联动
autostart <on|off>                         开关自动 NMT Start 拉起
sync <period_ms>                           设置 SYNC 周期（0=关闭）
ota <id>                                   通过 SDO 写 0x1F51:01=0x80 让指定从站进入 Bootloader
```
