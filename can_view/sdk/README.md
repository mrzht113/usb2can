# CAN View 协议插件 SDK

CAN View 主程序只做**报文显示**：收帧、表格、过滤、合并、录制回放、发送。所有协议解析
（CANopen、Cyphal、DroneCAN、J1939……）都是插件，运行时从 `can_view.exe` 旁边的
`plugins/` 目录加载。任何人都可以按本 SDK 写自己的协议插件，不用改主程序、不用重新编译它。

```
can_view/              主程序（不含任何协议代码）
sdk/include/           插件头文件：canframe.h、canplugin.h、canpluginutil.h
sdk/template/          可编译的最小插件模板（示例协议）
plugins/canopen/       官方插件：CANopen（CiA 301）
plugins/cyphal/        官方插件：Cyphal/CAN
plugins/dronecan/      官方插件：DroneCAN / UAVCAN v0
plugins/j1939/         官方插件：SAE J1939
```

插件就是一个 Qt 风格的 DLL：

- 一个 `QObject` 子类，同时实现 `CanViewProtocolPlugin`；
- 加 `Q_PLUGIN_METADATA(IID CANVIEW_PLUGIN_IID)` 和 `Q_INTERFACES(CanViewProtocolPlugin)`；
- 编译成 `xxx.dll`，放进 `plugins/`。

主程序用 `QPluginLoader` 加载，按 IID 匹配接口；加载失败的 DLL 会列在“插件”菜单里，
不影响报文显示。

## 插件能做什么

插件只负责“把一帧二进制解释成人能看懂的东西”：

| 显示位置 | 由谁提供 |
|---|---|
| 帧 ID 后面的彩色标签（如 `[SDO请求] [节点 1]`） | `DecodeResult::idChips` |
| 数据列里按字段上色 | `DecodeResult::dataSpans` |
| “协议解析”列的文本 | `DecodeResult::summary` |
| 悬停在 ID / 数据 / 解析列时的详情 | `DecodeResult::details` |
| “帧 ID”列宽度 | `CanViewProtocolPlugin::idColumnWidth()` |
| 协议配置对话框里的说明 | `CanViewProtocolPlugin::description()` |
| 可选的插件配置页 | `hasConfigPage()` + `createConfigPage()` |

插件拿不到设备、发送、录制逻辑，也不能自己开主窗口。需要和总线交互的功能（比如
CANopen 的节点扫描、SDO 读写）暂时不在这个接口范围内。

## 五步写出一个插件

1. 把 `sdk/template/` 整个目录复制到 `plugins/` 下并改名（例如 `plugins/myproto/`）。
2. 修改 `myplugin.h` 里的 `id()`、`name()`、`description()`，`id` 用全小写、发布后不要改
   （配置文件用它对应协议）。
3. 在 `MyDecoder::decode()` 里判断 ID/长度，填 `summary`、`idChips`、`dataSpans`。
   `DecodeResult::valid = false` 表示“这帧不是我的协议”，界面显示 `—`。
4. 编译（两种方式任选）：

   ```bash
   # CMake：输出 build/plugins/myproto.dll
   cmake -S plugins/myproto -B plugins/myproto/build -DCMAKE_PREFIX_PATH=<Qt 安装目录>/6.8.1/mingw_64
   cmake --build plugins/myproto/build

   # 或者 qmake：输出 <构建目录>/plugins/myproto.dll
   qmake plugins/myproto/myplugin.pro && mingw32-make
   ```

5. 把 DLL 拷到 `can_view.exe` 旁边的 `plugins/`，启动程序，在工具栏“协议”下拉框里选它。
   用 `can_view --list-plugins 列表.txt` 可以确认程序看到了哪些插件。

## 头文件与接口

### canplugin.h

```cpp
struct DecodeResult {
    bool valid;                 // 帧是否符合本协议
    QVector<IdChip> idChips;    // 帧ID后面的标签：{文字, 颜色}
    QVector<ByteSpan> dataSpans;// 数据列高亮：{起始字节, 长度, 颜色, 名称}
    QString summary;            // “协议解析”列
    QStringList details;        // 悬停提示，一行一条
};

class ProtocolDecoder {
    virtual DecodeResult decode(const CanFrame &frame) const = 0;
};

class CanViewProtocolPlugin {
    virtual QString id() const = 0;          // 稳定标识，如 "canopen"
    virtual QString name() const = 0;        // 下拉框显示名
    virtual QString version() const = 0;     // 如 "1.0"
    virtual QString description() const = 0; // 协议配置里的说明
    virtual ProtocolDecoder *createDecoder() = 0; // 主程序负责 delete
    virtual int idColumnWidth() const;       // 默认 430
    virtual bool hasConfigPage() const;      // 默认 false
    virtual QWidget *createConfigPage(QWidget *parent); // 默认 nullptr
};
```

`CanFrame` 的字段见 `sdk/include/canframe.h`；`CanUtil` 里还有 `idToHex`、`dataToHex`
可用来格式化。

### canpluginutil.h

公共小工具，都是 inline，插件不用额外链接：

- `u16le(d, off)` / `u32le(d, off)`：越界返回 0，不用自己判长度；
- `hex(v, width)`、`bytesHex(d, off, len)`；
- `addSpan(r, d, start, len, color, label)`：标一段字节，同时把“字节 1-2 名称: 值”写进悬停提示；
- `tailOf()` / `tailText()`：Cyphal / DroneCAN 的尾字节；
- `Colors::Blue/Orange/...`：和主程序一致的一组标签颜色。

### canviewhost.h（需要发帧/收帧的插件）

只做解析的插件不用管这个头文件。要让插件**主动发帧、收帧**（例如 CANopen 维护/升级），
额外实现 `CanViewHostAware`：

```cpp
class MyPlugin : public QObject, public CanViewProtocolPlugin, public CanViewHostAware
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID CANVIEW_PLUGIN_IID)
    Q_INTERFACES(CanViewProtocolPlugin CanViewHostAware)
    ...
    void setCanViewHost(CanViewHost *host) override { m_host = host; }
};
```

主程序加载插件后、以及主窗口创建完成后会调用 `setCanViewHost()`。通过 host 可以拿到：

- `host->buses()`：**正在运行**的通道列表（没启动的不在里面）。每个 `CanViewBus` 有
  `name()`（已带 kbps）、`isRunning()`、`send(frame)`、`setFrameHandler(fn)`、`nowUs()`；
- `host->dialogParent()`：插件自己弹窗时的父窗口；
- `host->setBusy(true/false, 说明)`：执行长操作（OTA、连续下发）时锁住主程序的设备/发送/录制/切页，
  **但报文表格照常刷新**；操作结束必须解锁；
- `host->openPluginPage(id)`：主程序用自己的方式打开插件页（当前是窗口底部停靠页，报文表格仍可见）。

注意：

- `send()` 走主程序正常的发送路径（会出现在 CAN 视图和录制里），所以通道必须已启动；
- `setFrameHandler()` 每个总线只保留一个回调，插件销毁前记得置空；
- 收发都在界面线程，**不要**自己开线程去调用；
- 插件配置页可以从“插件”菜单直接打开，也可以从“协议配置 → 插件设置…”进入；
- `plugins/canopen/canopenpage.cpp` 是一个完整例子（读 SDO、NMT、0x1F50 升级）。

## 生命周期与线程

- 插件在程序启动时加载，**直到进程退出都不卸载**。换 DLL 之后要重启 `can_view.exe`。
- `loadAll()` 只加载还没加载过的文件；“插件 → 重新扫描插件”会加载新增的 DLL，
  不会替换同名的旧插件。
- `decode()` 在界面线程调用，可能同时被多个视图页调用（每个页面有自己的解析器实例）。
  **不要改共享状态**；需要缓存就放在解析器对象里，一页一个实例。
- `createDecoder()` 返回的新对象所有权交给主程序，用 `delete` 释放；解析器析构函数要能正常跑。

## 版本与 ABI

插件和主程序是同一进程里的 C++ 对象，必须兼容：

- **同一套编译器和 Qt 版本**（Qt 6.8.1 MinGW 64 位编译的插件只能给同样构建的主程序用；
  MSVC 和 MinGW 不能混，32 位和 64 位不能混）；
- 接口版本写在 `CANVIEW_PLUGIN_IID`（当前 `/1.0`）。改动 `DecodeResult`、`CanFrame`
  的字段或虚函数顺序属于破坏性改动，必须同时改 IID，旧插件会被明确拒绝，而不是崩溃；
- 不要修改 SDK 头文件里的结构体来“传自己的数据”。需要更多信息请提接口需求。

## 调试与排错

```bash
# 列出加载成功的插件和失败原因（GUI 程序没有控制台，所以写文件）
can_view --list-plugins plugins.txt

# 用另一套插件目录启动（设了就只扫这个目录）
set CANVIEW_PLUGIN_DIR=D:\build\my-plugins
can_view.exe

# 官方插件的解析自测（不需要硬件/界面）
build\plugin_test.exe
build\plugin_test.exe D:\some\plugins
```

常见失败（都会出现在“插件”菜单的“加载失败”里）：

| 提示 | 原因 |
|---|---|
| `不是 CAN View 协议插件（接口版本不匹配？）` | 没加 `Q_PLUGIN_METADATA` / `Q_INTERFACES`，或 IID 不一致 |
| `找不到 xxx.dll 或它的依赖` | Qt DLL 版本不对，或少了 MinGW 运行库 |
| `id "canopen" 和 canopen.dll 重复` | 同一个 id 被两个 DLL 声明，保留先加载的那个 |
| 插件不出现 | DLL 不在 `plugins/` 下、位数不对，或者程序启动后没重新扫描 |
| 解析列全是 `—` | `decode()` 返回的 `valid` 一直是 false，检查 ID 位数/长度判断 |

## 部署

```
can_view.exe
Qt6Core.dll  Qt6Gui.dll  Qt6Widgets.dll ...
platforms/qwindows.dll
plugins/canopen.dll
plugins/cyphal.dll
```

`windeployqt` 不会自动带上自己的插件，分发时把 `plugins/` 整个目录一起拷过去。
插件只需要 `Qt6Core.dll` / `Qt6Gui.dll`，如果用到 `QWidget` 配置页还需要
`Qt6Widgets.dll`。

## 配置

插件自己的设置请用自己的 `QSettings` 分组（例如 `myproto/xxx`），不要读写主程序的
`protocol/*` 键。主程序只保存“选了哪个插件 id”和高亮规则。
