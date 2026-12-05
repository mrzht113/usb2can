#include "pluginmanager.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QPluginLoader>

#include <algorithm>

PluginManager &PluginManager::instance()
{
    // 故意不析构：QPluginLoader 销毁时可能卸载插件，而那时界面对象还没释放
    static PluginManager *manager = new PluginManager;
    return *manager;
}

QStringList PluginManager::searchDirs()
{
    // 环境变量设了就只扫它（多个目录用系统分隔符隔开），方便开发和隔离测试；
    // 没设就用 exe 旁的 plugins/
    QStringList dirs;
    const QString env = qEnvironmentVariable("CANVIEW_PLUGIN_DIR");
    for (const QString &p : env.split(QDir::listSeparator(), Qt::SkipEmptyParts)) {
        const QString dir = QDir::cleanPath(p.trimmed());
        if (!dir.isEmpty() && !dirs.contains(dir))
            dirs << dir;
    }
    if (dirs.isEmpty())
        dirs << QDir::cleanPath(QCoreApplication::applicationDirPath() + QStringLiteral("/plugins"));
    return dirs;
}

int PluginManager::loadAll()
{
    m_errors.clear();
    int loaded = 0;

#if defined(Q_OS_WIN)
    const QStringList filters{QStringLiteral("*.dll")};
#elif defined(Q_OS_MAC)
    const QStringList filters{QStringLiteral("*.dylib"), QStringLiteral("*.so")};
#else
    const QStringList filters{QStringLiteral("*.so")};
#endif

    for (const QString &dirPath : searchDirs()) {
        const QDir dir(dirPath);
        if (!dir.exists())
            continue;
        const QFileInfoList files = dir.entryInfoList(filters, QDir::Files, QDir::Name);
        for (const QFileInfo &file : files) {
            const QString path = file.canonicalFilePath();
            if (m_loadedPaths.contains(path))
                continue;
            QString error;
            if (loadFile(path, &error)) {
                m_loadedPaths << path;
                ++loaded;
            } else {
                m_errors << error;
            }
        }
    }

    std::sort(m_entries.begin(), m_entries.end(), [](const Entry &a, const Entry &b) {
        return QString::compare(a.name, b.name, Qt::CaseInsensitive) < 0;
    });
    return loaded;
}

bool PluginManager::loadFile(const QString &path, QString *error)
{
    const QString fileName = QFileInfo(path).fileName();
    auto *loader = new QPluginLoader(path);
    QObject *object = loader->instance();   // 同时完成装载和实例化
    if (!object) {
        *error = QStringLiteral("%1：%2").arg(fileName, loader->errorString());
        delete loader;
        return false;
    }

    auto *iface = qobject_cast<CanViewProtocolPlugin *>(object);
    if (!iface) {
        *error = QStringLiteral("%1：不是 CAN View 协议插件（接口版本不匹配？）").arg(fileName);
        loader->unload();
        delete loader;
        return false;
    }

    Entry entry;
    entry.id = iface->id().trimmed();
    entry.name = iface->name().trimmed();
    entry.version = iface->version().trimmed();
    entry.description = iface->description();
    entry.filePath = path;
    entry.iface = iface;
    entry.object = object;
    entry.hasConfigPage = iface->hasConfigPage();
    entry.idColumnWidth = qBound(100, iface->idColumnWidth(), 2000);

    // 需要总线访问的插件（如 CANopen 维护）实现 CanViewHostAware；主程序可能还没创建好
    if (auto *aware = qobject_cast<CanViewHostAware *>(object)) {
        entry.hostAware = true;
        aware->setCanViewHost(m_host);
    }

    if (entry.id.isEmpty()) {
        *error = QStringLiteral("%1：插件没有声明 id()").arg(fileName);
        loader->unload();
        delete loader;
        return false;
    }
    if (entry.name.isEmpty())
        entry.name = entry.id;
    if (const Entry *other = find(entry.id)) {
        *error = QStringLiteral("%1：id \"%2\" 和 %3 重复，已忽略")
                     .arg(fileName, entry.id, QFileInfo(other->filePath).fileName());
        loader->unload();
        delete loader;
        return false;
    }

    // 不让 Qt 在 loader 析构时卸载（管理器本身也不析构，这里只是双保险）
    loader->setLoadHints(QLibrary::PreventUnloadHint);
    m_loaders.append(loader);
    m_entries.append(entry);
    return true;
}

void PluginManager::setHost(CanViewHost *host)
{
    m_host = host;
    if (!m_host)
        return;
    for (const Entry &e : m_entries) {
        if (!e.object || !e.hostAware)
            continue;
        if (auto *aware = qobject_cast<CanViewHostAware *>(e.object))
            aware->setCanViewHost(m_host);
    }
}

const PluginManager::Entry *PluginManager::find(const QString &id) const{
    if (id.isEmpty())
        return nullptr;
    for (const Entry &e : m_entries)
        if (e.id == id)
            return &e;
    return nullptr;
}

QString PluginManager::nameFor(const QString &id) const
{
    const Entry *e = find(id);
    return e ? e->name : QString();
}

std::unique_ptr<ProtocolDecoder> PluginManager::createDecoder(const QString &id) const
{
    const Entry *e = find(id);
    if (!e || !e->iface)
        return nullptr;
    return std::unique_ptr<ProtocolDecoder>(e->iface->createDecoder());
}
