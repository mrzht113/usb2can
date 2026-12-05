#include "mainwindow.h"
#include "pluginmanager.h"

#include <QApplication>
#include <QFile>
#include <QFont>
#include <QTextStream>

// 仿 ZCANPRO 的浅色风格：白底表格、浅灰工具区、蓝色选中
static const char *kStyleSheet = R"(
QMainWindow, QDialog { background: #f3f5f8; }
QMenuBar { background: #ffffff; border-bottom: 1px solid #d9dee6; }
QMenuBar::item { padding: 4px 10px; background: transparent; }
QMenuBar::item:selected { background: #e3edfb; color: #1e6fd9; }
QMenu { background: #ffffff; border: 1px solid #c9d1dc; }
QMenu::item { padding: 5px 24px 5px 24px; }
QMenu::item:selected { background: #1e6fd9; color: #ffffff; }

QToolBar#mainToolBar {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #ffffff, stop:1 #eaeef4);
    border-bottom: 1px solid #cfd6e0; spacing: 2px; padding: 2px 4px;
}
QToolBar#mainToolBar QToolButton { padding: 3px 6px; border: 1px solid transparent; border-radius: 3px; min-width: 52px; }
QToolBar#mainToolBar QToolButton:hover { background: #e3edfb; border-color: #9cc0ef; }
QToolBar#mainToolBar QToolButton:checked { background: #d2e3fa; border-color: #6fa3e6; }
QToolBar#mainToolBar QToolButton:disabled { color: #a0a6ae; }

QTabWidget::pane { border: 1px solid #cfd6e0; background: #ffffff; top: -1px; }
QTabBar::tab { background: #e6eaf0; border: 1px solid #cfd6e0; padding: 5px 16px; margin-right: 2px;
               border-top-left-radius: 3px; border-top-right-radius: 3px; }
QTabBar::tab:selected { background: #ffffff; color: #1e6fd9; border-bottom-color: #ffffff; }

QTableView { background: #ffffff; alternate-background-color: #f5f8fc; gridline-color: #e3e7ed;
             selection-background-color: #cfe2fb; selection-color: #000000; border: none; }
QHeaderView::section { background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #fbfcfd, stop:1 #e9edf2);
                       border: none; border-right: 1px solid #d3d9e1; border-bottom: 1px solid #c3cbd6;
                       padding: 4px; font-weight: bold; color: #333; }

QDockWidget::title { background: #e6eaf0; padding: 4px 8px; border-bottom: 1px solid #cfd6e0; }
QTreeWidget { background: #ffffff; border: none; }
QTreeWidget::item { height: 22px; }
QTreeWidget::item:selected { background: #cfe2fb; color: #000; }

QGroupBox { border: 1px solid #cfd6e0; border-radius: 4px; margin-top: 10px; padding-top: 6px; background: #ffffff; }
QGroupBox::title { subcontrol-origin: margin; left: 10px; padding: 0 4px; color: #1e6fd9; }

QLineEdit, QComboBox { background: #ffffff; border: 1px solid #c3cbd6; border-radius: 2px; padding: 2px 4px; min-height: 20px; }
QComboBox QAbstractItemView { background: #ffffff; border: 1px solid #c3cbd6; selection-background-color: #cfe2fb; selection-color: #000000; outline: none; }
QLineEdit:focus, QComboBox:focus { border-color: #1e6fd9; }
QLineEdit:disabled, QComboBox:disabled { background: #f0f2f5; color: #999; }

QPushButton { background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #ffffff, stop:1 #e8ecf1);
              border: 1px solid #b9c2ce; border-radius: 3px; padding: 4px 18px; min-height: 18px; }
QPushButton:hover { border-color: #1e6fd9; }
QPushButton:pressed { background: #dbe5f2; }
QPushButton:disabled { color: #a0a6ae; background: #f0f2f5; border-color: #d3d9e1; }
QPushButton#primaryButton { background: #1e6fd9; color: #ffffff; border-color: #1a5fbb; }
QPushButton#primaryButton:hover { background: #2b7de6; }
QPushButton#primaryButton:disabled { background: #9bbbe6; border-color: #9bbbe6; }

QLabel#hintLabel { color: #7a828c; }
QStatusBar { background: #e6eaf0; border-top: 1px solid #cfd6e0; }
QStatusBar QLabel { padding: 0 8px; border-left: 1px solid #cfd6e0; }
)";

int main(int argc, char *argv[])
{
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    QApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
    QApplication::setAttribute(Qt::AA_UseHighDpiPixmaps);
#endif
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("CAN View"));
    QApplication::setOrganizationName(QStringLiteral("usb2can"));
    QApplication::setStyle(QStringLiteral("Fusion"));

    QFont font(QStringLiteral("Microsoft YaHei UI"), 9);
    app.setFont(font);
    app.setStyleSheet(QString::fromUtf8(kStyleSheet));

    // 协议插件：启动时扫描 exe 旁的 plugins/。失败不影响报文显示，只是“协议”里没有那一项。
    PluginManager &plugins = PluginManager::instance();
    plugins.loadAll();

    // 命令行列出插件（方便确认部署）：can_view --list-plugins [输出文件]
    // Windows 下 exe 是 GUI 子系统，没有控制台时写 stdout 看不到，所以可以给一个文件名。
    const QStringList args = app.arguments();
    const int listIndex = args.indexOf(QStringLiteral("--list-plugins"));
    if (listIndex >= 0) {
        QString text;
        QTextStream out(&text);
        for (const PluginManager::Entry &p : plugins.entries())
            out << "OK\t" << p.id << '\t' << p.name << '\t' << p.version << '\t' << p.filePath << '\n';
        for (const QString &error : plugins.errors())
            out << "FAIL\t" << error << '\n';
        out.flush();

        const bool hasFile = listIndex + 1 < args.size() && !args.at(listIndex + 1).startsWith(QStringLiteral("--"));
        if (hasFile) {
            QFile file(args.at(listIndex + 1));
            if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                QTextStream fileStream(&file);
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
                fileStream.setCodec("UTF-8");
#endif
                fileStream << text;
            }
        } else {
            QTextStream console(stdout);
            console << text;
            console.flush();
        }
        return 0;
    }

    MainWindow w;
    w.show();
    w.openFromArguments(app.arguments().mid(1));
    return app.exec();
}
