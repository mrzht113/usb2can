# GD32C113 IO 板 bootloader（Cyphal 标准服务升级）

Keil 工程：`bootloader/MDK-ARM/Bootloader.uvprojx`（AC5）。编译输出 `output/bootloader.hex`，约 18 KB。

- 源码只有一个 `main_boot.c`。
- CAN 驱动（`MDK-ARM/myapp/bsp_can.c`）、TIMER5 时基（`systick.c`）、libcanard、o1heap 都和 app 共用同一份源文件。

## Flash 布局

定义在 `MDK-ARM/boot/boot_shared.h`：

| 地址 | 大小 | 内容 |
|---|---|---|
| 0x08000000 | 31 KB | bootloader |
| 0x08007C00 | 1 KB | 镜像信息页：状态（空 / 升级中 / 有效）、长度、CRC32 |
| 0x08008000 | 96 KB | app（Keil 工程 IROM 已改到这里） |
| RAM 0x20007F00 | 256 B | app 与 bootloader 之间的交接区（两个工程的 IRAM 都只到这里） |

## 第一次烧录

1. 先烧 bootloader：打开 `Bootloader.uvprojx`，按 F8。
2. 再烧 app：打开 `MDK-ARM/GD32C113V_EVAL.uvprojx`，按 F8。

注意：
- app 现在链接在 0x08008000。没有 bootloader 时 app 不会运行，因为复位后是从 0x08000000 启动的。
- 用调试器直接烧 app 时，镜像信息页是空的，bootloader 只检查向量表合理就会启动。所以开发时照常按 F8 即可。
- app 编译完会自动用 fromelf 生成 `MDK-ARM/output/app.bin`，MyOta 用的就是这个文件。

## 升级流程（Cyphal 标准服务）

1. 上位机（MyOta 或 yakut）向节点发 `uavcan.node.ExecuteCommand`（服务 435），命令为 `BEGIN_SOFTWARE_UPDATE`（65533），参数是文件名。发请求的节点就是文件服务器。
2. app 应答 SUCCESS，把"文件服务器节点 + 文件名 + 自己的节点 ID"写进交接区，200 ms 后复位。
3. bootloader 用 `uavcan.file.Read`（服务 408）向服务器读第一块（256 字节），检查向量表：栈顶在 RAM 里，入口在 app 区。
   - 检查不通过（选错了文件、文件不存在、服务器不应答）：**旧 app 不受影响**。bootloader 在心跳里报 2 秒错误后回到旧 app。
4. 检查通过：先把镜像信息页标记为"升级中"，再擦除 app 区。之后按每块 256 字节读取、写入、回读校验；每次请求超时 500 ms，最多重试 8 次。
5. 读到文件尾（最后一块不足 256 字节）后，计算整个镜像的 CRC32，写入"有效"标记，然后复位。
6. 复位后，bootloader 校验通过，跳到新 app。app 在 GetInfo 的 `software_image_crc` 字段里报告这个 CRC，上位机据此核对。

**擦除之后失败或断电**：镜像信息页停在"升级中"，bootloader 不会跳到半截的 app，而是留在升级模式，可以直接对它再发一次升级命令。

**bootloader 的 Cyphal 接口**：

| 端口 | 内容 |
|---|---|
| 7509 心跳 | mode = SOFTWARE_UPDATE（3）。健康度：升级中 NOMINAL，等待中 ADVISORY，失败 WARNING。厂商状态字节：升级进度（相对 96 KB）；失败时为 0x80 \| 错误码 |
| 430 GetInfo | 名称与 app 相同，软件版本 0.0。app 有效时带镜像 CRC |
| 435 ExecuteCommand | BEGIN_SOFTWARE_UPDATE、RESTART |

错误码：

| 错误码 | 含义 |
|---|---|
| 1 | 读文件超时 |
| 2 | 服务器报错（例如文件不存在） |
| 3 | 镜像不对（向量表检查失败） |
| 4 | 写 Flash 失败 |
| 5 | 镜像超过 96 KB |

**节点 ID**：沿用 app 交给它的 ID。没有交接信息时（比如 app 损坏），用和 app 相同的算法由芯片 UID 算出。

**LED**：
- LED9 在等待时慢闪，升级时每写一块翻转一次；
- LED10 是 CAN 活动灯。

## 实测

测试条件：usb2can 接在 CAN1 上，用 MyOta 或 `cyphal_ota`，经典 CAN 1 Mbit/s。

| 场景 | 结果 |
|---|---|
| app 1.1 → 1.2 → 1.1 | 每次约 3.4 秒（27.9 KB，约 11 KB/s），GetInfo 里的镜像 CRC 与文件一致 |
| 发一个随机内容的文件 | bootloader 报错码 3，旧 app 1.1 完好，2 秒后恢复运行 |
| 传到 20% 时上位机退出 | bootloader 重试 8 次后报 0x81（读超时），留在升级模式；再发一次升级即恢复 |
| MyOta 界面：选中节点 → 升级节点 | 界面依次显示"升级模式 / bootloader / 传输中"，最后显示"升级成功" |

排查过程中遇到的问题：CAN1 收发器的 STB 接在 PB4，而 PB4 上电默认是 JTAG 的 NJTRST 引脚，不关掉 JTAG 就拉不低。现在 `bsp_can_init` 里会先关 JTAG、保留 SWD，app 和 bootloader 都走这里。
