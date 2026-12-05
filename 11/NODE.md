# 板上协议节点（CANopen / Cyphal）

开发板除了当 USB-CAN 适配器，自己也是总线上的一个节点。协议在编译时二选一：

```bash
cmake -DNODE_PROTOCOL=cyphal  ...     # 默认
cmake -DNODE_PROTOCOL=canopen ...
cmake -DNODE_PROTOCOL=none    ...     # 只当适配器，与以前完全相同
# 可选：-DNODE_ID=10  -DNODE_BITRATE=1000000  -DNODE_DATA_BITRATE=0（0 = 经典 CAN）
```

`output/` 里的固件：

| 文件 | 内容 |
|---|---|
| `app.bin` / `app.hex` | Release，Cyphal 节点，v2.3 |
| `app_canopen.bin` / `app_canopen.hex` | Release，CANopen 节点，v2.4 |
| `app_debug.hex` | Debug（不需要 bootloader），Cyphal 节点 |

Release 固件可以直接用 USB 升级（`u2c_ota flash app.bin` 或 can_view 的“固件升级”）。

## 与适配器怎么共存（myapp/can_core.c）

节点和上位机像总线上的两个站点，共用一个 FDCAN：

- **总线归属**：
  - USB 上位机没打开通道时，节点按自己的参数打开总线，默认 1 Mbit/s 经典 CAN。
  - 上位机打开通道时，按上位机的参数（波特率、CAN FD、模式）重新打开，节点继续运行。
  - 上位机关闭通道后，切回节点参数。
- **节点发的帧**：发送成功后，带 `U2C_FRAME_SELF` 标志报给上位机，can_view 显示为“发送”。
- **上位机发的帧**：发送成功后，也交给节点处理，所以可以在 can_view 里给板上节点发命令，比如 NMT、RPDO、Cyphal 消息。
- **队列**：
  - 节点有自己的发送和接收环形队列（静态内存），不占上位机的发送信用。
  - 每个送进硬件的帧占一个“槽”，槽号写在 FDCAN 的 message marker 里，发送完成中断据此知道帧是谁发的。
- **限制**：
  - 上位机以“只听”模式打开时，节点不能发送。
  - 上位机以经典 CAN 打开时，Cyphal 节点自动改用经典 CAN 帧。
  - 总线上至少还要有一个节点应答（ACK），否则发出的帧不会完成，也不会报给上位机。

## CANopen（CANopenNode v4，节点 ID 0x10）

| 对象 / 报文 | 内容 |
|---|---|
| 心跳 0x710 | 每秒一次。上电后自己进入 OPERATIONAL（0x05） |
| TPDO1 0x190 | 每 100 ms 发送 8 字节：u32 计数器（0x2000）、i16 模拟量 1、i16 模拟量 2（0x2001.1、.2，正弦，±16000） |
| RPDO1 0x210 | 1 字节：LED（0x2002），控制板上绿色 LED（PA5） |
| SDO 0x610 / 0x590 | 服务器：可以读 0x1018 身份（产品代码 0xC542，修订号 = 固件版本，序列号来自芯片 UID）、读写 0x2002 等 |
| EMCY 0x90 | 错误状态变化时发送。例如没有节点应答时报“总线警告”，恢复后报“错误清除”（代码 0x0000） |
| NMT 0x000 | 启动、停止、预操作都能用。“复位节点”只重启 CANopen 部分，不会复位整块板子（USB 适配器要继续工作） |

对象字典在 `myapp/node/canopen/OD.c`，由 CANopenNode 例子精简而来。
- 只编了用到的功能：SDO 服务器、心跳生产者、EMCY 生产者、1 个 RPDO、1 个 TPDO。
- 协议栈用静态内存（`CO_USE_GLOBALS`）。

## Cyphal（libcanard v5，节点 ID 10）

| 主题 / 服务 | 内容 |
|---|---|
| 7509 Heartbeat | 每秒一次。厂商状态字节 = 最近 3 秒看到的其它节点数 |
| 1000 | 每 100 ms 一次：u32 计数器 + 4 个 float32 正弦值，与 can_view“Cyphal 发布”的自定义主题格式相同。经典 CAN 下是 4 帧的多帧传输 |
| 1001（订阅） | u8：0 灭、1 亮、2 翻转板上 LED |
| 430 GetInfo（服务） | 协议版本 1.0、硬件 / 软件版本、芯片 UID、名称 `org.claude.usb2can.node` |

- 内存来自 o1heap，8 KB 静态区。
- 消息按 DSDL 手工序列化。

## 资源

协议栈用 `-Os` 单独编译，其余代码仍是原来的 `-O0`。

| 固件 | Flash（app.bin） | RAM（data + bss） |
|---|---|---|
| 原来（只当适配器） | 67.7 KB | 41 KB |
| Cyphal | 81.9 KB | 52.9 KB |
| CANopen | 80.1 KB | 44.9 KB |

槽 A 为 104 KB，RAM 为 64 KB。

## 实测（开发板 + CANable 当第二个节点，1 Mbit/s）

| 协议 | 验证 | 结果 |
|---|---|---|
| Cyphal | Heartbeat 每秒 1 次、主题 1000 每 100 ms 1 次传输 | 通过，CANable 在总线上独立收到 |
| Cyphal | 上位机以节点 42 发 Heartbeat | 板上节点的厂商状态变成 1 |
| Cyphal | GetInfo 请求 | 9 帧多帧应答，CRC 正确，版本、名称正确 |
| CANopen | 心跳、TPDO1 | 每秒 1 次、每 100 ms 1 次，状态 OPERATIONAL |
| CANopen | SDO 读 0x1018:02 | 0xC542 |
| CANopen | NMT 停止 / 启动 | 停止后心跳 0x04、TPDO 停；启动后恢复 |
| CANopen | RPDO1 写 LED | SDO 读回 0x2002 = 1 |

## 踩过的坑

**芯片 UID 只能 32 位读**：
- 现象：Cyphal 第一版回答 GetInfo 时，用 `memcpy` 直接从 `UID_BASE` 复制 UID，按字节读触发了精确总线错误，板子停在 HardFault 里。
- 用 ST-Link 读到的寄存器：CFSR = 0x8200、BFAR = 0x08FFF800，正是 UID 的地址。
- 修复：UID 一律用 `volatile uint32_t` 按字读到内存里，再使用。
