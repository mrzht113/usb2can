# U2C v2 协议：原生 USB 传输

U2C v2 把 U2C 协议从 CDC 虚拟串口搬到厂商自定义 USB 接口上，目标是高吞吐、低延迟，并且为以后升级到
USB 2.0 高速（HS）和 USB 3.x（SuperSpeed）打好基础。定义在 `u2c2_proto.h`，固件与上位机共用；
命令载荷（位时序、打开、状态、状态码）与 v1 相同，见 `u2c_proto.h` 和 `U2C_PROTOCOL.md`。

## 1. 与 v1 的区别

| | v1（CDC） | v2（原生 USB） |
|---|---|---|
| USB 类 | CDC-ACM 虚拟串口 | 厂商类，1 对批量端点 |
| 命令 | 与数据混在同一字节流 | EP0 控制请求，和数据完全分开 |
| 分包 | SOF + 长度 + CRC16，软件找包头 | 一次批量传输 = 一批记录，以短包/ZLP 结束；USB 自带 CRC 和重传 |
| 对齐 | 无 | 记录 4 字节对齐，可直接 DMA、按结构体访问 |
| 流控 | 在途帧数上限 | 发送事件带回剩余信用 |
| 主机读取 | 串口驱动单缓冲 | 同时挂多个批量读请求（RAW_IO） |
| 驱动 | usbser.inf | WinUSB，MS OS 2.0 描述符自动绑定，无需 INF |
| 实测（全速 USB，1M/4M 回环） | 64B CANFD 1499 帧/秒，8B CAN 3249 帧/秒 | 64B CANFD 4484 帧/秒，8B CAN 7418 帧/秒（总线上限） |

## 2. USB 描述符

| 项目 | 值 |
|---|---|
| VID / PID | `1209:0001`（pid.codes 开源 VID 的测试 PID，仅用于开发；量产需自有 VID/PID） |
| bcdUSB | 2.01（带 BOS） |
| 接口 | 类 0xFF / 子类 0x55 / 协议 0x02 |
| 端点 | EP1 OUT 批量（主机→设备），EP1 IN 批量（设备→主机） |
| 包长 | FS 64，HS 512；协议本身不依赖包长 |
| BOS | MS OS 2.0 平台能力，厂商码 `0x20` |
| MS OS 2.0 | CompatibleID `WINUSB`，`DeviceInterfaceGUIDs = {6E1B7C2A-3F4D-4C8B-9A1E-2D5F7B9C0A13}` |

Windows 8.1 及以上插上即自动加载 WinUSB；上位机按接口 GUID 枚举设备，序列号取自设备路径（芯片 UID）。
Linux / macOS 可直接用 libusb 访问。

## 3. 控制请求（命令）

`bmRequestType` 为 `0xC1`（IN）或 `0x41`（OUT），接收者是接口，`wIndex` = 接口号 0，`wValue` = 通道号。

| bRequest | 方向 | 名称 | 数据 |
|---|---|---|---|
| 0x01 | IN | GET_INFO | `u2c2_info_t`（80 字节） |
| 0x02 | OUT | SET_BITTIMING | `u2c_bittiming_req_t` |
| 0x03 | IN | GET_BITTIMING | `u2c_bittiming_result_t`（实际分频、时间段、波特率、采样点） |
| 0x04 | OUT | OPEN | `u2c_open_req_t` |
| 0x05 | OUT | CLOSE | 无 |
| 0x06 | IN | GET_STATUS | `u2c_status_t` |
| 0x07 | IN | GET_RESULT | `u2c2_result_t`：序号、请求、状态码、忙标志 |
| 0x08 | OUT | SET_STREAM | `u2c2_stream_t`：IN 传输大小、合并延迟、状态周期 |
| 0x09 | IN | GET_TIME | `uint64_t` 设备微秒时间 |
| 0x30 | IN | OTA_INFO | `u2c2_ota_info_t`：升级状态、上次结果、bootloader 版本、升级区大小、写入粒度 |
| 0x31 | OUT | OTA_BEGIN | `u2c2_ota_begin_t`（大小、CRC32、版本），擦除下载区 |
| 0x32 | OUT | OTA_WRITE | `u2c2_ota_write_t`（偏移）+ 数据，16 字节对齐，每次最多 240 字节 |
| 0x33 | OUT | OTA_FINISH | 校验整个镜像，标记为待安装 |
| 0x34 | OUT | OTA_CONFIRM | 确认正在试运行的新固件 |
| 0x35 | OUT | REBOOT | 回复结果后约 200 ms 复位，bootloader 随后安装 |
| 0x40 | OUT | SET_BUS_CONFIG | 预留：`u2c2_bus_hdr_t`（总线类型、通道、长度）+ 总线参数，RS485 为 `u2c2_rs485_phy_t` |
| 0x41 | IN | GET_BUS_CONFIG | 预留：同上 |
| 0x7E | OUT | ENTER_BOOTLOADER | 预留（升级请用 OTA_*） |

**命令是异步的。** 控制请求在 USB 中断里处理，而打开通道等操作不能在中断里做，所以：

1. OUT 请求只做长度校验就立即完成，格式错误或上一条还在执行时 STALL；
2. 命令由设备任务执行，`GET_RESULT.sequence` 加 1、`busy` 置 1；
3. 主机先读一次 `GET_RESULT` 记下序号，发命令后轮询到 `sequence` 等于期望值且 `busy == 0`，再看 `status`。

IN 请求只读取状态，在中断里直接应答。

## 4. 批量记录

每条记录以 4 字节头开始，长度是 4 的倍数：

| 偏移 | 长度 | 字段 |
|---|---|---|
| 0 | 1 | type |
| 1 | 1 | channel |
| 2 | 2 | length（整条记录，含头） |

| type | 名称 | 方向 | 长度 |
|---|---|---|---|
| 0x01 | FRAME | 双向 | 16 + 数据，补齐到 4 的倍数（8 字节帧 24，64 字节帧 80） |
| 0x02 | TX_EVENT | 设备→主机 | 16 |
| 0x03 | STATUS | 设备→主机 | 32 |
| 0x04 | TIME_SYNC | 设备→主机 | 16 |
| 0x05 | BUS_ERROR | 设备→主机 | 20（协议 2.1 起，功能位 `U2C_FEAT_BUS_ERRORS`） |
| 0x7F | PAD | — | 任意，忽略 |

未知类型的记录按 `length` 跳过，所以以后新增记录类型不影响老上位机。

**FRAME**：`id`（4）、`flags`（1，同 v1：扩展、远程、FD、BRS、ESI、SELF）、`dlc`（1）、`handle`（2）、`timestamp_us`（4），然后是数据。

`SELF`（0x20）只出现在设备发往上位机的帧里：这是板上协议节点（CANopen / Cyphal，见固件 NODE.md）自己发到总线上的帧，已经发送成功，上位机按“发送”方向显示。上位机自己发的帧照常用 TX_EVENT 确认，同时也会交给板上节点，就像总线上的另一个站点收到一样。
主机发送时 `handle` 由主机分配（16 位），设备在 TX_EVENT 中原样返回；接收帧的 `handle` 为 0。

**TX_EVENT**：`handle`（2）、`status`（1，同 v1 的 `U2C_TX_*`）、保留（1）、`timestamp_us`（4）、`credits`（2，该通道剩余发送槽位）、保留（2）。

**STATUS**：记录头 + `u2c_status_t`（28 字节）。通道打开后按 `status_period_ms` 周期上报，总线状态变化时立即上报。

**TIME_SYNC**：保留（4）+ `time_us`（8，64 位设备时间），与 STATUS 一起发出。帧里只带 32 位时间戳以节省带宽，
主机用它校准高 32 位。

**BUS_ERROR**（错误帧）：控制器检测到的协议错误（FDCAN 的 PEA / PED 中断）。

| 偏移 | 长度 | 字段 |
|---|---|---|
| 4 | 1 | `code`：1 填充、2 格式、3 应答、4 位1、5 位0、6 CRC（`U2C_ERR_*`） |
| 5 | 1 | `flags`：0x01 发送时、0x02 接收时、0x04 数据段、0x08 合并了不同类型的错误、0x10 错误计数有遗漏 |
| 6 | 1 | `state`：错误后的总线状态 `U2C_BUS_*` |
| 7 | 1 | `tec` |
| 8 | 1 | `rec` |
| 9 | 1 | 保留 |
| 10 | 2 | `count`：这条记录合并的错误次数 |
| 12 | 4 | `timestamp_us`：第一次错误的时间 |
| 16 | 4 | `total`：通道打开以来的错误总数 |

- 挨得近的错误合并成一条：两条记录至少间隔 10 ms（`CAN_CORE_BUS_ERROR_MIN_US`），期间的错误累加到 `count`，剩下的最迟随下一次 100 ms 轮询发出。
  总线上没有别的节点应答时，每次重发都会出应答错误，每秒几千次，合并后最多每秒 100 条记录。
- “发送时”：TEC 增加，或者是应答错误、位错误（只有发送方能检测到）；“接收时”：REC 增加。
- 只在上位机打开通道后上报；U2C v1（CDC）不上报。老上位机按 `length` 跳过这种记录。

## 5. 传输规则

- **一次传输 = 一批完整记录**，记录不跨传输。设备的 IN 传输以短包或 ZLP 结束；主机的 OUT 传输同样
  （WinUSB 设 `SHORT_PACKET_TERMINATE`）。因此 FS 64、HS 512、SS 1024 的包长对协议完全透明。
- **传输大小**：设备在 INFO 中报告 `max_in_transfer` / `max_out_transfer`（当前 2048），主机按此打包；
  `SET_STREAM.in_transfer_size` 可以改小。
- **合并延迟**：`in_latency_us = 0` 时，有事件就立即发出（最低延迟）；设为几百微秒到几毫秒，
  设备会等更多事件凑成大传输（最高吞吐）。
- **主机读取**：同时挂 4 个 `max_in_transfer` 大小的读请求（`RAW_IO`），设备在上一个传输完成后马上就有下一个可写。
- **流控**：主机在途帧数不超过 `tx_credits`（INFO），收到 TX_EVENT 才补发，设备发送队列不会溢出。

## 6. 典型交互

```
主机                                           设备
GET_INFO                     ──────────▶
                             ◀──────────       u2c2_info_t（版本、时钟、信用、传输大小、序列号）
启动批量 IN 读线程（4 个请求）
CLOSE / SET_STREAM / SET_BITTIMING / OPEN ───▶  （每条都轮询 GET_RESULT 到完成）
GET_BITTIMING                ──────────▶
                             ◀──────────       实际位时序
批量 OUT [FRAME h=1][FRAME h=2]  ───────▶
                             ◀──────────       批量 IN [FRAME][TX_EVENT h=1][TX_EVENT h=2][STATUS][TIME_SYNC]
CLOSE                        ──────────▶
```

## 7. 升级到 USB 2.0 高速 / USB 3.x

协议层不需要修改，改动都在两端的传输实现里：

| 部分 | 需要做的 |
|---|---|
| 固件描述符 | 使用 HS 框架（已写好，包长 512）；SS 还需加 SuperSpeed 端点伴随描述符（bMaxBurst） |
| 固件 USB 层 | 只替换 `usb_vendor.c` 下面的设备控制器驱动；读、写、配置状态接口不变 |
| 传输大小 | 增大 USBX 端点缓冲区（或改为类自有缓冲区 + DMA），INFO 报告更大的 `max_in_transfer`（如 16–64 KB） |
| 多通道 | 记录头已有 `channel`，`channel_count` 由 INFO 报告，主机按通道显示 |
| 主机 | `WinUsbLink` 已按 INFO 的传输大小挂读请求；Linux/macOS 增加一个 libusb 实现即可 |
| 固件升级 | 实现 bootloader 后置 `U2C_FEAT_BOOTLOADER`，处理 `ENTER_BOOTLOADER` |

RS485 / EtherCAT 目前只有上位机配置界面。设备支持后报告 `U2C_FEAT_RS485` / `U2C_FEAT_ETHERCAT`，
上位机据此启用“下发到设备”。RS485 在设备上只负责物理层（`u2c2_rs485_phy_t`），Modbus RTU 与私有协议的组帧、
解析、轮询由上位机完成，这样协议改动不需要升级固件。

固件升级（OTA）的 bootloader、分区、回滚与掉电保护见 `usb2can/11/OTA.md`。OTA 数据走 EP0 控制传输，
不占用 CAN 数据的批量端点，升级期间 CAN 收发不受影响。

v1 固件仍保留（`APP_MODE_U2C`），需要免驱串口或给第三方工具使用时可以切回。
