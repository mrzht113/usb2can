# CAN View

USB2CAN 上位机，界面风格参考周立功 ZCANPRO。基础功能是**报文显示**：收帧、表格、过滤、
合并、录制回放、发送都不依赖协议；CANopen、Cyphal、DroneCAN、J1939 等解析是独立插件，
放在 `plugins/` 下由主程序运行时加载。

## 功能

- **设备管理**：虚拟设备（无需硬件，模拟周期报文）、USB2CAN 自研固件（U2C v2 原生 USB / U2C v1 串口）、SLCAN 串口适配器（需 Qt SerialPort 模块）
- **U2C v2**：WinUSB 批量端点，免 INF 自动识别；多请求并发读取、信用流控，全速 USB 下 64 字节 CANFD 约 4500 帧/秒。协议见 `../protocol/U2C2_PROTOCOL.md`
- **U2C 设备**：设备按波特率和采样点自动计算位时序；每帧都有发送确认和设备微秒时间戳；上报总线状态（TEC/REC、被动错误、总线关闭）。协议见 `../protocol/U2C_PROTOCOL.md`
- **固件升级 (OTA)**：设备菜单“固件升级 (OTA)…”或启动参数 `--ota`。显示设备状态、镜像版本 / CRC、进度和日志；升级时先关掉占用设备的 U2C v2 通道。新固件先试运行、确认后生效，启动失败自动回滚。命令行 `build/u2c_ota.exe info | image <文件> | flash <文件> | upload | reboot | confirm | wait`。
- **协议解析插件**：所有协议解析都来自 `plugins/` 下的 DLL（CANopen、Cyphal/CAN、DroneCAN、J1939 各一个）。
  - 不装插件时程序照常显示报文，只是“协议解析”列没有内容。
  - 插件自己提供帧 ID 标签、数据字段着色、解析文本、悬停详情，可声明配置页。
  - 第三方按 `sdk/README.md` 开发，把 DLL 丢进 `can_view.exe` 旁的 `plugins/` 就能用。
  - “插件”菜单里有已加载列表、加载失败原因、打开插件目录、重新扫描。
  - 自定义高亮规则仍由主程序提供（`protocol/rules`），与插件无关。
- **总线配置**（工具栏“总线配置”）：
  - RS485：波特率/校验/停止位/终端电阻/DE 切换延时；原始收发（按超时、长度或结束符分帧）、Modbus RTU（主站轮询表，实时显示请求帧和 CRC）、私有协议（帧头/长度/校验/帧尾，生成示例帧并可粘贴报文测试解析）
  - EtherCAT：主站（网卡、周期、DC、目标状态、从站拓扑）与从站（身份、同步模式、SyncManager、PDO 映射，过程数据长度自动计算并检查地址重叠）
  - 配置自动保存，可导入/导出 JSON。目前只在上位机编辑，设备端尚未实现；U2C v2 已预留下发命令
- **多设备**：
  - 用“添加设备”可以同时打开多个设备，每个设备是一个通道（通道 0、1、2…）。
  - 设备列表选中哪个通道，“启动 / 停止 / 设备设置 / 关闭设备”就作用于哪个；双击设备行修改设置，右键有快捷菜单。
  - “全部启动 / 全部停止”一次操作所有通道。
  - 所有通道的报文显示在同一个视图里，用“源通道”列区分。
  - 发送面板先选通道再发送。
  - 同一个硬件（串口或 U2C v2 设备）不能被两个通道同时打开。
- **按通道查看**：
  - 中间常驻两页：“CAN视图（全部）”和“驱动报文（全部）”，驱动报文每行标出通道号。
  - 在设备列表双击某个设备，或右键选“打开 CAN 视图 / 打开驱动报文”，会为该通道新开一页：
    - CAN 视图只显示这个通道的帧；
    - 驱动报文显示驱动与设备之间收发的原始数据：SLCAN 的 ASCII 命令行、U2C 的二进制包、U2C v2 的 USB 批量传输。页名分别是“串口报文”或“USB报文”。
  - 通道自己的页可以关闭，关闭设备时一起关掉。
  - ID 过滤、方向、协议、合并显示作用于所有 CAN 视图。“清空”只清当前页；当前页是“全部”时清空所有页和计数。“保存数据”保存当前页。
- **定时发送**（发送面板的“定时发送”页）：
  - 一张帧列表，每行有自己的通道、帧ID、标准 / 扩展帧、CAN / CANFD / CANFD 加速、数据和周期（1 ms 起）。
  - “开始定时发送”后各行按自己的周期循环发送，直到“停止”。运行中修改某一行，立即生效。
  - 通道没启动的行会跳过，并显示“通道未启动”；通道启动后自动开始发。
  - 列表自动保存，下次打开沿用。
- **Cyphal 发布**（发送面板的“Cyphal 发布”页）：由上位机按 Cyphal/CAN v1.0 编码，从所选通道（例如开发板）发到总线：
  - Heartbeat：`uavcan.node.Heartbeat.1.0`，主题 7509，每秒 1 次，健康、模式、厂商状态可以设置。
  - 自定义主题：默认主题 1000、每 100 ms 一次。载荷为 u32 计数 + float32×4 正弦值，共 20 字节。
    - 经典 CAN 下是 4 帧的多帧传输（末帧带 CRC-16）。
    - CAN FD 下是单帧。
  - 节点 ID、优先级可以设置。通道是 CANFD 时自动用 CAN FD 帧（带 BRS）。
  - 帧格式与 libcanard v3 相同，节点 42 的 Heartbeat 的 CAN ID 为 `0x107D552A`。
- **USB 热插拔**（U2C v2、U2C v1、SLCAN）：
  - 运行中拔出设备：通道立即停止，设备列表显示“已断开，等待插回”。
  - 插回后按原配置自动重新启动。连续 10 次自动重连失败时停止重试，改为手动启动。
  - 设备管理对话框开着时，端口列表会随插拔自动刷新。
- **通道参数**：CAN / CANFD，仲裁域 10k~1M，数据域 1M~5M，正常 / 只听 / 回环模式
- **CAN 视图**：序号、系统时间、时间标识、源通道、方向、帧ID、帧类型、帧格式、CAN类型、长度、数据
- **实时 / 合并显示**：合并模式下按 ID 聚合，显示次数和周期
- **显示控制**：暂停显示、自动滚动、清空、ID 过滤（`123, 200-2FF`）、方向过滤
- **普通发送**：标准 / 扩展帧，数据 / 远程帧，CAN / CANFD / CANFD 加速；可设发送次数和间隔，支持 ID 递增、数据递增
- **保存数据**：导出当前显示的数据为 CSV（带 BOM，Excel 可直接打开）
- **录制 / 回放**（工具栏“录制”，底部“录制 / 回放”页）：
  - 录制：所有通道收发的帧（含错误帧、发送失败）写进 `.canrec` 文件，默认放在“文档\CAN View 录制”。暂停显示时照常录制。
    - 文件是一个 SQLite 数据库：`frames` 表一帧一行，`meta` 表记录创建时间和各通道的设备、波特率、模式。可以用 DB Browser for SQLite 或 `sqlite3` 直接查询。
    - 写库在后台线程，每 200 ms 一个事务；录制时用 WAL，停止时合并成一个文件。实测 2 万帧写入约 60 ms。
    - 时间轴：各通道的设备时间戳对齐到上位机时钟，帧间隔保持设备的微秒精度；设备重启、时间戳跳变超过 0.5 s 时自动重新对齐。
  - 回放：打开 `.canrec`，播放 / 暂停 / 停止，拖动进度条跳转，速度 0.1x ~ 100x 或“尽快”，可以循环。
    - 可以只回放接收帧或只回放发送帧。
    - 输出“只显示”：放进 CAN 视图，“时间标识”列是录制时间（从开始录制算起）。
    - 输出“发送到通道 N”：按原来的时间间隔从该通道发到总线上，视图里显示设备实际发出的帧；错误帧和发送失败的帧不发，CAN FD 帧不发到经典 CAN 通道。
    - 边回放边录制也可以（例如回放到总线的同时录下总线上的反应）。
  - 命令行：`can_view --virtual|--u2c2 [--bitrate N] [--listen] --start [--protocol canopen] [--ota] --record [文件]`；`can_view --play 文件 [--play-to 通道]`；`can_view --list-plugins [文件]`。
- 状态栏显示收发计数和接收速率

## 构建

需要 Qt 5.14+ 或 Qt 6（Widgets、Sql，可选 SerialPort）。录制 / 回放用 Qt 自带的 SQLite 驱动：
直接从 build 目录运行时，要把 `Qt6Sql.dll` 和 `plugins/sqldrivers/qsqlite.dll`（放到 `build/sqldrivers/`）拷过来，或者用 `windeployqt` 部署。

```bash
# CMake：同时编译主程序和 plugins/ 下的 4 个协议插件
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH=<Qt 安装目录>/6.8.1/mingw_64
cmake --build build
# 产物：build/can_view.exe、build/plugin_test.exe、build/plugins/*.dll
```

也可以直接用 Qt Creator 打开根目录的 `can_view.pro`（SUBDIRS：app + 4 个插件，DLL 自动放到
构建目录的 `plugins/`）或 `CMakeLists.txt`。

**部署**：`can_view.exe` 和 `plugins/` 目录必须在一起，插件按文件名扫描 `*.dll`。
确认插件是否加载：`can_view --list-plugins plugins.txt`（输出 `OK` / `FAIL` 行）。

**自测**（不需要硬件和界面）：

```bash
build/plugin_test.exe            # 用 build/plugins
build/plugin_test.exe <目录>      # 用指定插件目录
build/rec_test.exe               # 录制 / 回放，2 万帧
```

`plugin_test` 会逐一加载插件，用已知报文核对 CANopen SDO/NMT/心跳、Cyphal Heartbeat、
DroneCAN NodeStatus、J1939 EEC1 的解析结果。

## CANopen 维护 / OTA

有两条路，协议逻辑是同一份（`src/canopen/`）：

**GUI**：打开通道（1 Mbit/s）→ 菜单“插件 → CANopen (CiA 301)”（或 `--plugin-page canopen`）。
维护页停靠在窗口底部（和“发送 / 录制 / 回放”同一排），报文表格仍在上面：

- 选通道、节点号 →“读取设备”看设备名/版本/CRC；选 `app.bin` →“开始升级”；
- “主站交接”：检测主站心跳（`0x701`）→“主站接管”写主站 `0x2002:00=1`，暂停它的
  demo RPDO / SYNC / SDO 轮询；“交还主站”写 0 恢复。主站在线时，OTA 和跑马灯会要求先接管；
- “跑马灯”按节点列表发 RPDO1（`0x200+ID`），DO 位循环，只用于调试；
- “SYNC 同步”勾选后：先把各节点 RPDO1 改成同步型（`0x1400:02=1`），每步给所有节点发
  **同一 DO 位图**，再发一帧 SYNC（`0x80`），三块板在同一个 SYNC 沿更新 DO；停止时恢复
  `0x1400:02=254`（事件驱动）。总线上只能有一个 SYNC 生产者，主站在线时先“主站接管”；
- 执行 OTA 或跑马灯时，**设备 / 发送 / 录制 / 切页 / 菜单 / 工具栏全部锁住，窗口和停靠页也关不掉**；
  但中间的报文表格照常刷新，SDO / RPDO 帧（方向、ID 标签、数据）实时可见，可以滚动查看；
- 升级结束后自动解锁并刷新设备信息。

**命令行**：`build/canopen_ota.exe`（源码 `tests/canopen_ota.cpp`），适合脚本和批量：

```bash
# 扫描心跳并读每个节点的设备名/版本（会逐个发 SDO，主站忙时少用）
build/canopen_ota.exe scan --bitrate 1000000

# 读身份：0x1000 / 0x1008 / 0x100A / 0x1018 / 0x1F56 / 0x1F57
build/canopen_ota.exe info --node 92

# 完整升级：静默指定节点 -> 0x1F51=0 进 bootloader -> 0x1F51=3 擦除
#           -> 分段写 0x1F50 -> 读 0x1F56 比对 CRC -> 0x1F51=1 启动 -> 恢复现场
build/canopen_ota.exe update --node 92 --image app.bin --mute 74,91 --quiet 600

# RPDO 跑马灯：给每个节点发 RPDO1（0x200+ID），DO 位图循环，节点间错开 2 位
build/canopen_ota.exe marquee --nodes 74,91,92 --interval 120 [--seconds 600]
```

`marquee` 会独占 U2C 设备，跑的时候 `can_view` 连不上；不加 `--seconds` 就一直跑，
Ctrl+C 停止。节点 74 之前停在 bootloader，就是用上面的 `update --node 74` 恢复成应用的。

- 只支持 GD32C113 CANopen 从站这套语义（`0x1F50` Domain、`0x1F51` Program Control、
  `0x1F56` 镜像 CRC、`0x1F57` 状态；应用名 `*_IO`，bootloader 名 `*_BL`）。
- 进 bootloader 后先发 `0x1F51=3`（Clear）再下载：上一次没传完、Flash 报错时可以直接重来。
  代价是旧 app 立即被擦除（镜像的 SP/PC/大小在本地已经校验过）。
- `--mute` 是 best-effort：台架上的 74/91 节点不响应 NMT 预运行，不静默也能升级，
  但同一时刻必须只有一个 SDO 客户端（原主站要停掉 SDO 轮询）。
- 分段下载的最后一段必须置 `c=1`，否则 bootloader 会一直停在“正在接收”且不生成 CRC。
- 实测：27100 字节镜像完整流程 5.9 s（进 BL、擦除、下载约 3.2 s、启动、应用重新上线）。
- **通道波特率必须和从站一致**：台架是 1 Mbit/s；如果开成 500 k，总线上没有应答，
  USB 写会卡住，表现为“点了没反应”。通道下拉框里已经标了 kbps。
- `spam` 是诊断命令（连续发同一帧），用于观察目标端 CAN 收帧路径，正常升级不用。

## 协议插件

插件接口在 `sdk/include/`，第三方开发文档见 [sdk/README.md](sdk/README.md)，可编译的最小
示例在 `sdk/template/`。要点：

- 插件是 Qt 插件 DLL，实现 `CanViewProtocolPlugin`，编译后放进 `can_view.exe` 旁边的 `plugins/`；
- 主程序启动时用 `QPluginLoader` 加载，按 `CANVIEW_PLUGIN_IID` 匹配接口，失败会列在“插件”菜单；
- 插件与主程序要用同一套 Qt 版本和编译器（当前 Qt 6.8.1 / MinGW 13.1 64 位）；
- 环境变量 `CANVIEW_PLUGIN_DIR` 可以指定另一套插件目录（设了就只扫它，方便开发调试）。

## U2C 硬件联调

`u2c_hwtest` 把 U2C 设备和另一个 SLCAN 适配器接在同一条总线上，双向收发并核对内容、发送确认、流控、延迟和总线状态：

```bash
build/u2c_hwtest.exe usb COM6    # U2C v2（WinUSB）
build/u2c_hwtest.exe COM5 COM6   # U2C v1（CDC 串口）
```

最后一项是内部回环吞吐测试（1M/4M，64 字节 CANFD 与 8 字节 CAN）。

## 目录

源码按功能分子目录。`#include` 只写文件名，CMakeLists.txt（`CAN_VIEW_SRC_DIRS`）和
`app/can_view.pro`（`INCLUDEPATH`）把各子目录都加进了 include 路径；`sdk/include` 是对外
发布的插件 SDK，主程序和插件共用。

```
sdk/
  include/
    canframe.h              CAN 帧结构（主程序和插件共用的数据类型）
    canplugin.h             插件接口：CanViewProtocolPlugin、ProtocolDecoder、DecodeResult
    canpluginutil.h         解析器常用工具：小端取数、十六进制文本、字节段高亮、尾字节
  template/                 最小插件模板（CMakeLists.txt + myplugin.pro）
  README.md                 插件开发文档

plugins/                    协议插件（独立 DLL，输出到 <构建目录>/plugins/）
  canopen/canopenplugin.*   CANopen（CiA 301）：NMT、SYNC、EMCY、PDO、SDO、心跳、LSS
  cyphal/cyphalplugin.*     Cyphal/CAN（UAVCAN v1）
  dronecan/dronecanplugin.* DroneCAN / UAVCAN v0
  j1939/j1939plugin.*       SAE J1939

src/
  app/        main.cpp、mainwindow.*        主窗口
  plugin/     pluginmanager.*               插件扫描、加载、校验、错误收集
  device/     设备与传输
    candevice.h             设备抽象接口
    virtualdevice.*         虚拟仿真设备
    slcandevice.*           SLCAN 串口设备
    u2cdevice.*             U2C 协议设备（发送流控、确认、时间戳扩展）
    bytetransport.h         传输层接口；serialtransport.* 为 CDC 虚拟串口实现
    u2c2device.*            U2C v2 设备（WinUSB 批量、信用流控、时间同步）
    u2c2command.*           U2C v2 控制命令
    winusblink.*            WinUSB 枚举、控制传输、多请求批量读线程
    otaclient.*             USB2CAN 固件升级
  decode/     与具体协议无关的解码配置
    cyphal.*                Cyphal 发送端编码（“Cyphal 发布”面板用）
    protocolconfig.*        选中的协议插件 id、高亮规则
  canopen/    CANopen 维护工具（只给 canopen_ota.exe 用，不链进主程序）
    sdo_client.*            SDO 客户端：快速 / 分段上传下载、中止码
    canopen_ota.*           NMT 静默、进 bootloader、0x1F50 下载、CRC 校验、启动、恢复
  view/       帧显示
    frametablemodel.*       帧列表模型（实时 / 合并），按插件解析当前行
    framefilterproxy.*      显示过滤
    framedelegate.*         协议标签、数据分段着色
    canviewpage.*           一页 CAN 视图（全部或单个通道）
    channelselector.*       通道选择
    seriallogwidget.*       串口日志
  send/       发送
    sendwidget.*            普通发送面板
    periodicsendwidget.*    周期发送
    cyphalpublishwidget.*   Cyphal 主题发布
  bus/        RS485 / EtherCAT
    busconfig.*             配置模型：校验、JSON、Modbus 与私有协议组帧/解析
    busconfigdialog.*       总线配置对话框；rs485configwidget.*、ethercatconfigwidget.* 为两个配置页
  dialogs/    其它对话框
    devicemanagerdialog.*   设备管理
    protocolconfigdialog.*  协议插件选择、高亮规则、插件配置页入口
    otadialog.*             固件升级
  record/     录制与回放
    recordfile.*            .canrec 文件格式（SQLite 表结构、标志位打包）
    framerecorder.*         后台线程写库
    frameplayer.*           按时间回放、跳转、变速
    recordwidget.*          “录制 / 回放”面板
tests/
  canopen_ota.cpp           CANopen 维护 / OTA 命令行（scan / info / update / spam）
  plugin_test.cpp           插件加载 + 协议解析自测
  rec_test.cpp              录制 / 回放自测
  u2c_hwtest.cpp            U2C 硬件联调程序
  u2c_ota.cpp               固件升级命令行
  u2c_dump.cpp              抓包 + Cyphal 解码
```

USB 升级到 HS / USB 3.x 时，U2C v2 协议不变：设备报告更大的传输大小，`WinUsbLink` 自动按此挂读请求。
Linux / macOS 支持只需增加一个与 `WinUsbLink` 接口相同的 libusb 实现。

要接入别的 USB2CAN 协议，继承 `CanDevice`，实现 `open/close/send`，收到帧时发出 `framesReceived` 信号，再在 `DeviceManagerDialog` 和 `MainWindow::createDevice` 里注册这个设备。

要接入别的 CAN 应用层协议，不要改主程序：按 `sdk/README.md` 写一个协议插件 DLL。
