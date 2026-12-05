# U2C 协议 v1.0

U2C（USB-to-CAN）是 usb2can 项目的自研二进制协议，用于上位机 CAN View 与 STM32 USB2CAN 固件之间通信。
协议常量与结构体定义在 `u2c_proto.h`，固件和上位机共用同一个头文件。

设计目标：

- **与 USB 传输方式无关**：协议是自带帧头和 CRC 的数据包，可以跑在任何字节流或批量端点上。
  现在走 USB CDC 虚拟串口（Windows 10+ 免驱），以后换 HS USB 或厂商自定义类批量端点，协议不变。
- **能力协商**：上位机先读设备信息，按设备报告的通道数、时钟、特性位、最大包长工作，不写死任何硬件参数。
- **向前兼容**：字段只追加、不修改；主版本号变化才表示不兼容。
- **可确认的发送**：每一帧都有发送结果（成功时附设备时间戳），不再是"写进串口就算发送"。

## 1. 数据包

所有多字节字段均为小端。

| 偏移 | 长度 | 字段 | 说明 |
|---|---|---|---|
| 0 | 1 | SOF | 固定 `0xA5` |
| 1 | 1 | type | 包类型，见第 2 节 |
| 2 | 1 | seq | 主机命令的序号；设备应答原样带回；设备主动上报的事件使用设备自己的计数 |
| 3 | 1 | flags | 保留，填 0 |
| 4 | 2 | len | 载荷长度，最大 1024（设备在 INFO 中报告自己的上限） |
| 6 | len | payload | 载荷 |
| 6+len | 2 | crc | CRC-16/CCITT-FALSE（多项式 0x1021，初值 0xFFFF），校验范围 `type` 到载荷末尾 |

接收方按 SOF 找包头，CRC 错误时丢弃 1 个字节后重新寻找 SOF。
校验值：对 ASCII `123456789` 的 CRC 为 `0x29B1`。

## 2. 包类型

### 主机 → 设备

| type | 名称 | 载荷 | 应答 |
|---|---|---|---|
| 0x01 | GET_INFO | 无 | INFO |
| 0x02 | SET_BITTIMING | `u2c_bittiming_req_t` | ACK + `u2c_bittiming_result_t` |
| 0x03 | OPEN | `u2c_open_req_t` | ACK |
| 0x04 | CLOSE | `u2c_channel_req_t` | ACK |
| 0x05 | GET_STATUS | `u2c_channel_req_t` | STATUS |
| 0x10 | TX_FRAMES | 若干帧记录 | 每帧一个 TX_EVENT（失败总是上报，成功需在 OPEN 时开启） |
| 0x7E | ENTER_BOOTLOADER | 预留，用于固件升级 | 目前回 ACK(UNSUPPORTED) |
| 0x7F | PING | 任意 | PONG，载荷原样返回 |

### 设备 → 主机

| type | 名称 | 载荷 |
|---|---|---|
| 0x80 | ACK | `u2c_ack_t`（被应答的命令、状态码）+ 命令相关数据 |
| 0x81 | INFO | `u2c_info_t` |
| 0x90 | RX_FRAMES | 若干帧记录 |
| 0x91 | TX_EVENTS | 若干 `u2c_tx_event_t` |
| 0x92 | STATUS | `u2c_status_t`，通道打开后每秒一次，总线状态变化时立即上报 |
| 0xFF | PONG | 同 PING |

ACK 状态码：0 成功，1 不支持，2 参数无效，3 状态不允许（如通道打开时改波特率），4 通道号无效，5 硬件错误，6 长度错误。

## 3. 帧记录

RX_FRAMES 和 TX_FRAMES 的载荷是连续排列的帧记录，每条是 12 字节的 `u2c_frame_t` 加数据：

| 偏移 | 长度 | 字段 | 说明 |
|---|---|---|---|
| 0 | 4 | id | 11 位或 29 位 ID |
| 4 | 1 | flags | bit0 扩展帧，bit1 远程帧，bit2 CAN FD，bit3 BRS，bit4 ESI，bit5 SELF（仅设备→上位机：板上协议节点自己发出的帧，上位机按“发送”显示） |
| 5 | 1 | channel | 通道号 |
| 6 | 1 | dlc | 0–15，CAN FD 按标准映射到 0–64 字节 |
| 7 | 1 | handle | 发送时由主机分配，TX_EVENT 中原样返回；接收帧为 0 |
| 8 | 4 | timestamp_us | 设备微秒时间戳；主机发送时填 0 |
| 12 | n | data | n = dlc 对应的字节数，远程帧没有数据 |

一个包可以装多条记录，设备会把队列中积压的帧打包成尽量少的 USB 传输。

## 4. 发送与流控

1. 主机为每帧分配 1–255 的 handle，放进 TX_FRAMES。
2. 设备把帧放入发送队列（深度见 INFO.tx_queue_depth）。硬件 FIFO 有空位时写入 FDCAN，
   并把 handle 作为 message marker 一起写入。
3. 帧在总线上被应答后，FDCAN 发送事件 FIFO 返回 marker，设备回一条 `TX_EVENT(status=SENT, timestamp)`。
4. 失败时回对应状态：1 队列满，2 通道未打开，3 帧无效，4 被中止（关闭或总线关闭），5 只听模式。

主机同时在途的帧数不超过 `tx_queue_depth / 2`，其余帧在主机侧排队，收到 TX_EVENT 后再补发。
总线上没有其它节点应答时，帧会被硬件不断重发，既不会报成功也不会丢失，STATUS 会显示被动错误、TEC 128。

## 5. 位时序

`SET_BITTIMING` 有两种用法：

- **按波特率**（推荐）：给出 `nominal_bitrate`、`data_bitrate`（0 表示仅经典 CAN）和采样点（千分比，0 表示默认 875/750），
  由设备根据自己的 CAN 时钟计算分频和时间段，ACK 中返回实际参数。时钟无法精确整除时返回 INVALID_PARAM。
- **原始参数**（`flags` 置 `U2C_BT_RAW`）：直接给出 prescaler/seg1/seg2/sjw，适合需要精确控制的场合。

由设备计算的好处是：换了不同晶振或不同 MCU 的硬件，上位机不用改。

## 6. 时间戳

设备用 DWT 周期计数器扩展出 64 位计数，上报其中 32 位微秒值（约 71 分钟回绕一次）。
上位机检测回绕，扩展成 64 位。接收帧、发送确认和状态使用同一个时钟，可以直接相减计算间隔。

## 7. 典型交互

```
主机                                   设备
GET_INFO            ─────────────▶
                    ◀─────────────     INFO（版本、通道、时钟、特性、序列号）
CLOSE ch0           ─────────────▶     （防止上次异常退出时通道未关）
                    ◀─────────────     ACK
SET_BITTIMING 500k/87.5% 2M/75% ──▶
                    ◀─────────────     ACK + 实际位时序
OPEN ch0 FD|TX_EVENTS ───────────▶
                    ◀─────────────     ACK
TX_FRAMES [h=1][h=2] ────────────▶
                    ◀─────────────     RX_FRAMES / TX_EVENTS(h=1 SENT, h=2 SENT) / STATUS（每秒）
CLOSE ch0           ─────────────▶
                    ◀─────────────     ACK
```

## 8. 兼容与升级

- **版本号**：`proto_version = 主版本 << 8 | 次版本`。上位机只接受相同主版本；次版本升级只会追加字段或新增包类型。
- **载荷长度**：接收方必须接受比自己已知结构更长的载荷（忽略多出部分），也要能处理更短的载荷（缺失字段按 0 处理）。
- **未知包类型**：上位机忽略；设备回 ACK(UNSUPPORTED)。
- **特性位**：新能力（如硬件过滤、多通道、bootloader）通过 `features` 声明，上位机据此启用对应功能。

### 硬件升级路线

| 升级 | 固件改动 | 上位机改动 |
|---|---|---|
| 换 MCU / 晶振 | 重新实现 `u2c.c` 中的 FDCAN 部分，INFO 报告新时钟 | 无 |
| 多通道 | `U2C_CHANNELS` 与各通道 FDCAN 句柄 | 设备列表按 `channel_count` 显示多个通道 |
| HS USB / 厂商类批量端点 | 只重写 `usb_link.c`（读、写、连接状态） | 新增一个 `ByteTransport` 子类（如 WinUSB），协议层不变 |
| 更大吞吐 | 提高 `U2C_DEV_MAX_PAYLOAD`，INFO 报告新值 | 自动按 `max_payload` 打包 |
| 固件在线升级 | 实现 bootloader，置 `U2C_FEAT_BOOTLOADER`，处理 `ENTER_BOOTLOADER` | 增加升级界面 |

量产时应申请自己的 USB VID/PID。当前固件沿用 CANable 的 16D0:117E，上位机通过 GET_INFO 握手识别设备，不依赖 VID/PID。
