# GD32C113 IO 板 CANopen Bootloader（CiA 302-3 SDO 升级）

Keil 工程：`bootloader/MDK-ARM/Bootloader.uvprojx`（AC5），编译输出 `output/bootloader.hex`。
复用主工程的 `bsp_can.c`、`systick.c`、`CO_driver.c`、`boot_shared.h` 与 `CANopenNode v4`。

## Flash 与 RAM 布局（与 `22_cyphal_work` 完全一致）

定义在 `MDK-ARM/boot/boot_shared.h`：

| 地址 | 大小 | 内容 |
|---|---|---|
| `0x08000000` | 31 KB | Bootloader |
| `0x08007C00` | 1 KB | 镜像信息页 `boot_meta_t`（状态、大小、CRC32、反码校验） |
| `0x08008000` | 96 KB | App（`Release` 目标链接在此） |
| `0x20000000` | 31.75 KB | Bootloader / Release App RAM（`0x7F00`） |
| `0x20007F00` | 256 B | RAM 交接区 `boot_handoff_t`（复位不初始化，带 CRC32） |

## 首次烧录

1. 先烧录 Bootloader：打开 `bootloader/MDK-ARM/Bootloader.uvprojx`，按 F8 下载。
2. 再烧录 App：打开 `MDK-ARM/GD32C113V_EVAL.uvprojx`，选择 **`Release`** 目标，按 F8 下载。
   - 若只想单板调试不想烧 Bootloader，可切换到 **`Debug`** 目标（链接在 `0x08000000`）直接 F8 运行。

## CiA 302-3 OTA 升级步骤

支持标准 **SDO 分段传输（Segmented）** 与高速 **SDO 块传输（Block，缓冲区 1024 B）**：

1. **从 App 进入 Bootloader**：
   - 上位机通过 SDO 写 `0x1F51:01 = 0x00`（Stop）或 `0x80`（Enter Bootloader）。
   - App 应答 SDO 成功后，将当前节点 ID 写入 `0x20007F00` 交接区，200 ms 后复位进入 Bootloader。
2. **确认进入 Bootloader**：
   - 节点沿用原节点 ID 发送 `PRE-OPERATIONAL` 心跳（`0x7F`）。
   - SDO 读 `0x1008` 返回 `"GD32C113_CANOPEN_BL"`，`0x100A` 返回 `"0.0"`，`0x2001:04` 返回 `2`。
3. **下载 `output_release/app.bin`**：
   - （可选）写 `0x1F51:01 = 0x03`（Clear）预先擦除 App 区；若省略此步，Bootloader 会在收到 `0x1F50:01` 前 8 字节并验证向量表合法后再自动擦除旧 App（**传错文件或 Debug 镜像不会破坏旧 App**）。
   - 通过 SDO 分段或块传输将 `app.bin` 写入 `0x1F50:01`（Program Data Domain）。
   - 下载完成后可读 `0x1F56:01` 核对整包 CRC32，读 `0x1F57:01` 确认为 `0`（OK）。
4. **激活并启动新固件**：
   - 写 `0x1F51:01 = 0x01`（Start）：Bootloader 复核向量表与整包 CRC32，写入 `BOOT_META_VALID`，应答 SDO 后 200 ms 复位并跳转新 App。

## 断电保护与错误码（`0x1F57:01`）

- 擦除 App 区前已将元数据页写为 `BOOT_META_PENDING`；下载中途断电或中断，重启后自动停留在 Bootloader 等待重新下载，不会跳转到损坏的半截固件。
- `0x1F57:01` 状态码：
  - `0`：OK / 就绪
  - `1`：正在接收写入
  - `2`：无有效程序
  - `3`：向量表非法（非 `0x08008000` Release 镜像）
  - `4`：文件超过 96 KB
  - `5`：Flash 擦写或回读校验失败
  - `6`：CRC32 复核失败
