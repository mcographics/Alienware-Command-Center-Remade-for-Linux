#include "../app/src/desktop.h"
#include <QtTest/QTest>

int main(int argc, char **argv)
{
    QTemporaryDir root;
    if (!root.isValid())
        return 1;
    qputenv("XDG_CONFIG_HOME", root.path().toUtf8());
    QApplication app(argc, argv);
    app.setWindowIcon(app.style()->standardIcon(QStyle::SP_ComputerIcon));
    auto check = [](bool ok) {
        if (!ok)
            qFatal("Desktop integration check failed");
    };
    QFile file(DesktopWindow::loginFile());
    check(file.fileName().startsWith(root.path() + "/"));
    check(!DesktopWindow::setLogin(true, "relative"));
    check(!DesktopWindow::setLogin(true, "/tmp/app\nHidden=true"));
    check(DesktopWindow::setLogin(true, "/tmp/Aurora 100%.AppImage"));
    check(file.open(QIODevice::ReadOnly));
    check(file.readAll().contains("Exec=\"/tmp/Aurora 100%%.AppImage\" --autostart\n"));
    file.close();
    check(DesktopWindow::setLogin(false, {}) && !file.exists());
    QSettings prefs("AuroraR6", "Desktop");
    prefs.setValue("tray", true);
    DesktopWindow window(false);
    const bool available = QSystemTrayIcon::isSystemTrayAvailable();
    check(window.startHidden() == available);
    window.show();
    QTest::qWait(150);
    window.showMinimized();
    QTest::qWait(300);
    check(window.isHidden() == available);
    if (available) {
        for (auto *widget : QApplication::topLevelWidgets()) {
            auto *menu = qobject_cast<QMenu *>(widget);
            if (menu && !menu->actions().isEmpty() && menu->actions().first()->text() == "Show dashboard")
                menu->actions().first()->trigger();
        }
        check(window.isVisible() && !window.isMinimized());
    }
    qInfo() << "Tray available:" << available;
}
