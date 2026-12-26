#pragma once
#include <QtWidgets>

class DesktopWindow final : public QMainWindow
{
public:
    explicit DesktopWindow(bool snapshot);
    void settingsDialog();
    bool startHidden() const;
    static QString loginFile();
    static bool setLogin(bool enabled, QString executable);

protected:
    void changeEvent(QEvent *event) override;

private:
    void restore();
    QMenu menu;
    QSystemTrayIcon tray;
    QSettings preferences{"AuroraR6", "Desktop"};
    bool maximized = false;
};
