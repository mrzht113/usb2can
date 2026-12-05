#pragma once

#include "canplugin.h"
#include "canviewhost.h"

#include <QString>
#include <QStringList>
#include <QVector>

#include <memory>

class QPluginLoader;

// 协议插件管理器：扫描 can_view.exe 旁边的 plugins/（以及环境变量 CANVIEW_PLUGIN_DIR
// 指定的目录），用 QPluginLoader 加载所有实现了 CanViewProtocolPlugin 的 DLL。
//
// 插件只在启动时加载、直到进程退出都不卸载：解析器对象和配置页都可能还活着，
// 卸载 DLL 会把它们变成野指针。所以换插件 DLL 后要重启程序。
class PluginManager
{
public:
    struct Entry
    {
        QString id;             // 插件自报的稳定标识，如 "canopen"
        QString name;           // 显示名
        QString version;
        QString description;
        QString filePath;
        CanViewProtocolPlugin *iface = nullptr;
        QObject *object = nullptr;   // 插件实例，用来查询其它接口（CanViewHostAware）
        bool hasConfigPage = false;
        bool hostAware = false;
        int idColumnWidth = 430;
    };

    static PluginManager &instance();

    // 主程序创建好自己之后调用：把 CanViewHost 交给已加载的、需要总线访问的插件
    void setHost(CanViewHost *host);
    CanViewHost *host() const { return m_host; }

    // 扫描并加载尚未加载的插件，返回本次新加载的数量。errors() 每次调用时重置。
    int loadAll();
    const QVector<Entry> &entries() const { return m_entries; }
    const QStringList &errors() const { return m_errors; }

    // 实际扫描的目录：默认是 exe 旁的 plugins/；设了环境变量 CANVIEW_PLUGIN_DIR 就只扫它
    static QStringList searchDirs();

    const Entry *find(const QString &id) const;
    // 找不到时返回空字符串
    QString nameFor(const QString &id) const;
    // 找不到或 id 为空时返回 nullptr，否则返回新的解析器（所有权交给调用方）
    std::unique_ptr<ProtocolDecoder> createDecoder(const QString &id) const;

private:
    PluginManager() = default;
    PluginManager(const PluginManager &) = delete;
    PluginManager &operator=(const PluginManager &) = delete;

    bool loadFile(const QString &path, QString *error);

    QVector<Entry> m_entries;
    QStringList m_errors;
    QStringList m_loadedPaths;
    QVector<QPluginLoader *> m_loaders;
    CanViewHost *m_host = nullptr;
};
