# GD32C113 IO 板：Cyphal 节点

Keil 工程：`GD32C113V_EVAL.uvprojx`，AC5 编译器（FreeRTOS 的 RVDS 移植需要 AC5）。按 F7 编译，F8 用 J-Link 下载。
三块板烧同一个固件：节点 ID 按下面的规则自动区分。

**v1.5：CyIO 协议版本 2**（2026-10-01）：
- **对时**：
  - 订阅标准时间同步 `uavcan.time.Synchronization.1.0`（主题 7168，控制器每秒一条），按两步法算出控制器时间。
  - 运行灯 LED9 和 LED 自动模式的闪烁，相位按控制器时间计算，**各卡件同步闪烁**。
  - 超过 3 s 没有同步时退回本地时间。
- **接收时刻**：在 CAN 接收中断里记下（`bsp_can_frame_t.ts_us`），协议栈用它，不再用任务轮询时刻（晚 1~2 ms）。
- **版本检查**：
  - Describe 应答报版本 2。
  - Sync 里控制器的版本低于 `CYIO_VERSION_MIN` 时不执行，Diag 报配置问题，错误码 3。
- Input 标志 bit5 = 已对时；主题 1100 加了 3 个字节（见下表）。

**v1.3 起实现 CyIO 卡件协议**：
- 型号 `GDIO8`：8 DI = P1 跳线（插上为 1），8 DO = LED1~8，1 AI = 电位器，1 AO = DAC，原始值 0~32000；
- vmdpu 通过 USB2CAN 驱动这块板，协议见 `Config_Logic/docs/Cyphal卡件协议CyIO.md`，实现在 `myapp/cyphal_task.c` 的 CyIO 一节；
- 输出由谁决定：
  - 控制器 RUN、Sync 正常：执行控制器的输出；
  - 控制器停止或 Sync 超时（3 个周期，至少 500 ms，可用 SET_SYNC_TIMEOUT 改）：安全状态，默认清零，运行灯 4 Hz 快闪；
  - 从没见过控制器：LED 仍显示节点 ID；
- io_task 周期由 50 ms 改为 10 ms。

**v1.1 起带 bootloader，app 链接在 0x08008000**：
- 每块板第一次要先烧 `../bootloader/MDK-ARM/Bootloader.uvprojx`，再烧本工程；
- 以后可以用 MyOta 的"Cyphal 节点"页通过 CAN 升级，Keil 编译时会自动生成 `output/app.bin`；
- 详见 [bootloader/README.md](../bootloader/README.md)。

## 软件 I2C（9555 和 EEPROM 共用 PB8/PB9）

用 J-Link 直接操作 GPIO，把两种接法都扫了一遍：

| 器件 | SCL | SDA | 地址（8 位） | 说明 |
|---|---|---|---|---|
| TCA9555 | PB9 | PB8 | 0x42 | SCL/SDA 画反了 |
| M24C64 | PB8 | PB9 | 0xA0 | 接法正确 |

- `mydrivers_i2c.c` 仍用原来的 `MyI2C_*` 底层函数，新加了三类操作：
  - 事务层 `MyI2C_Mem_Write` / `MyI2C_Mem_Read`，寄存器或存储地址可以是 1 或 2 字节；
  - `MyI2C_Probe`：只发地址，看有没有应答；
  - `MyI2C_Recover`：总线恢复。
- 两个器件各有一份配置：`tca9555` 和 `m24c64`（在 `myapp_hardinit.c`），只是 SCL/SDA 对调。
- 访问其中一个器件时，另一个看到的是连续的 START/STOP，最多收进 1 位就被复位，不会误应答。
- **延时修复**：原来的 `Delay_us` 直接改写 SysTick，而 SysTick 是 FreeRTOS 的时基。调度器启动后，软件 I2C 每个边沿都会打乱系统节拍。
  - 现在的微秒时基是 TIMER5（1 MHz，溢出中断累加高位），见 `systick.c`，另外提供 64 位微秒时钟 `micros64()`。
  - **不要用 DWT 周期计数器**：J-Link 连接、断开时会改写 DEMCR/DWT，断开后计数器停住，时间冻结、`Delay_us` 死循环。现象是连着 J-Link 时一切正常，J-Link 一断开 CAN 就不发了。
- EEPROM 驱动 `device_m24c64.c`：
  - 按 32 字节分页写，每页写完用应答查询等待写周期结束；
  - 顺序读可以跨页。

### ⚠ EEPROM 被硬件写保护

实测结果：
- 设备地址、两个存储地址字节都有应答，**数据字节全部不应答**，读出来全是 FF。
- 这是 M24C64 在 #WC 为高电平时的行为（写保护）。
- 要把 U7 第 7 脚 #WC 接到 GND（或者接一个 GPIO，写之前拉低）才能写。

固件对这种情况的处理：
- 驱动返回 `M24C64_E_WP`；
- 状态标志置 `EEPROM写保护`，心跳健康度报 ADVISORY；
- 上电次数和节点 ID 不保存，其它功能照常运行。

## Cyphal（libcanard v5 + o1heap，经典 CAN 1 Mbit/s）

两路 CAN 作为冗余接口同时使用：CAN0（PA11/PA12，STB = PB7）和 CAN1（PB5/PB6 重映射，STB = PB4）。
- 每个传输在两路上各发一份，接收方按传输 ID 去重。
- 只接一路也能工作。
- 某一路没人应答时，发送邮箱满 100 ms 就撤销，不会拖住另一路。

| 端口 | 方向 | 内容 |
|---|---|---|
| 7509 Heartbeat | 发布，1 s | 健康度：9555 和 EEPROM 都正常才是 NOMINAL，否则 ADVISORY。厂商状态字节 = 最近 3 秒见到的其它节点数 |
| 1100 | 发布，100 ms | 15 字节（1.5 起；以前是 12 字节），见下表 |
| 7168 Synchronization | 订阅 | 控制器的时间同步（1.5 起） |
| 1101 | 订阅 | 命令，见下表 |
| 430 GetInfo | 服务 | 名称 `org.claude.gd32c113.io`，unique_id 为芯片 UID；经 bootloader 升级过的镜像带 software_image_crc |
| 435 ExecuteCommand | 服务 | BEGIN_SOFTWARE_UPDATE（65533，参数 = 文件名）：应答后交给 bootloader 升级；RESTART（65535）：复位 |

主题 1100 的 15 字节，依次为：

| 字段 | 类型 | 说明 |
|---|---|---|
| ADC | u16 | PB0 电位器 |
| DAC | u16 | |
| LED 位图 | u8 | |
| P1 输入 | u8 | 跳线，插上为 0 |
| 上电次数 | u32 | |
| 标志 | u8 | 1 EEPROM 正常、2 9555 正常、4 ID 来自跳线、8 ID 冲突、0x10 ID 存在 EEPROM、0x20 EEPROM 写保护 |
| 总线 | u8 | bit0 CAN0、bit1 CAN1 最近 1 秒有应答 |
| 对时校正 | i16 | 最近一次时间同步测得的偏差与估计值之差（µs，截到 ±32767）。数值小，说明本卡件与控制器对得准（1.5 起） |
| 对时 | u8 | bit0 已与控制器对时（1.5 起） |

主题 1101 的命令，第一个字节是目标节点（0xFF 表示全部）：

| 内容 | 作用 |
|---|---|
| 只有目标字节 | LED 回到自动模式 |
| 目标 + u8 LED 位图 | LED1~8 按位图亮灭（1 = 亮） |
| 目标 + LED 位图 + u16 DAC | 同时设置 PA4 输出，范围 0~4095 |

**节点 ID**，按优先级从高到低：
1. P1 排针跳线（插上的位为 1，取低 7 位，非 0 就用）；
2. EEPROM 里保存的 ID；
3. 由芯片 UID 算出：20 + 哈希 % 100（当前这块板是 74）。

libcanard 会监测 ID 冲突：总线上有别的节点用了同一个 ID，就自动迁到空闲 ID。迁移后的 ID 存进 EEPROM；ID 来自跳线时只报冲突标志，不保存。

> **注意：P1 跳线同时是 CyIO 的 DI 输入。** 例如跑马灯示例用 SW0 / SW1 切换方向和花样。板子上电或复位（包括 CAN 升级之后）时插着跳线，节点 ID 就会变成跳线的值。
>
> 2026-10-01 升级 1.5 时就遇到过：原来的节点 74 因为插着 SW1，变成了节点 2。所以升级工具要按新 ID 找它，控制器也会按新的节点顺序绑定模块。
>
> 要保持原来的 ID，就在复位前拔掉跳线，或者把 ID 存进 EEPROM（这块板的 EEPROM 目前被写保护）。

**LED**：
- LED1~8 自动模式下，低 7 位显示节点 ID，最高位 1 Hz 闪；
- LED9 是运行灯，1 Hz 闪；
- 1.5 起，闪烁的相位按控制器时间计算，所以与 CyIO 控制器对上时后，各卡件的运行灯和 LED 自动模式的闪烁同步。没对时的时候按本地时间；
- LED10 是 CAN 活动灯，收发帧时亮 20 ms。

**调试串口**：USART0（PA9，H1 排针），115200，启动时打印 9555、EEPROM 和节点 ID 的状态。

## 在 can_view 里看

可以用 can_view 的 Cyphal 解码，也可以用命令行工具 `usb2can/can_view/build/u2c_dump.exe`。它会把多帧传输拼回完整传输再解码心跳、IO 状态和 GetInfo：

```
u2c_dump 5                              # 抓 5 秒
u2c_dump 5 1000000 send 10644D64 FF0FE0  # 节点 100 发 1101 命令：全部板子 LED1~4 亮
u2c_dump 3 1000000 send 136BA564 E0      # 节点 100 向节点 74 请求 GetInfo（单帧，只有尾字节）
u2c_dump 5 1000000 listen                # 只听：不应答、不发送
```

命令帧 ID：主题消息为 `(优先级<<26) | (3<<21) | (主题<<8) | 源节点`，最后一个字节是尾字节（单帧为 0xE0 | 传输 ID）。

## 实测（J-Link 断开，usb2can 接在背板 CAN1 上）

- 20 秒内每秒 21 帧：状态消息 200 条、心跳 20 条，无丢失；usb2can 的 TEC、REC 都为 0。
- 命令 `FF 0F 00 08`：LED 变为 0x0F，DAC 变为 2048，从下一条状态消息里就能看到；只发 `FF`，LED 回到自动模式。
- GetInfo：应答多帧重组、CRC 正确，UID、版本、名称都对。
- 背板上只有 CAN1 有别的节点（usb2can），CAN0 这一路没人应答，所以状态消息里的总线字节是 0x02。发往 CAN0 的帧会被跳过，不影响 CAN1。
- 排查过程中遇到的线束问题：CAN1 的 CANH/CANL 接反，已由你调换。

## 文件

| 文件 | 内容 |
|---|---|
| `../main.c` | 初始化，创建 io、cyphal 两个任务 |
| `myapp/app.h` | 端口号、标志位、任务间共享的状态 |
| `myapp/io_task.c` | 9555、EEPROM（配置记录 + 跨页自检）、ADC、DAC、LED |
| `myapp/cyphal_task.c` | Cyphal 节点 |
| `myapp/bsp_can.c` | 两路 CAN 驱动 |
| `../systick.c` | TIMER5 微秒时基、`Delay_us` |
| `myapp/board.c` | 引脚、ADC、DAC、UID |
| `mydrivers/device_m24c64.c` | EEPROM 驱动 |
| `mydrivers/mydrivers_i2c.c` | 软件 I2C（原来的底层函数 + 事务层） |
| `third_party/` | libcanard v5、o1heap（MIT） |
| `boot/boot_shared.h` | app 与 bootloader 共用：Flash 布局、镜像信息页、交接区 |
| `../bootloader/` | bootloader 工程与说明 |

`myapp_hardinit.c` 里原来的测试函数（`myapp_test`、`can_net_init` 等，都是死循环）和硬件 I2C 初始化 `myapp_iic_init` 都保留了，但没有被调用。硬件 I2C 会占用 PB8/PB9，不要再调用 `myapp_iic_init`。
