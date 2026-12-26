#include "desktop.h"

QString DesktopWindow::loginFile()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)
           + "/autostart/aurora-thermal-control.desktop";
}

bool DesktopWindow::setLogin(bool enabled, QString executable)
{
    const QString path = loginFile();
    if (!enabled)
        return !QFile::exists(path) || QFile::remove(path);
    if (!QDir::isAbsolutePath(executable) || executable.contains(QRegularExpression("[\\x00-\\x1f]"))
        || !QDir().mkpath(QFileInfo(path).absolutePath()))
        return false;

    // Desktop Entry escaping applies after the Exec argument has been quoted.
    executable.replace("\\", "\\\\").replace("\"", "\\\"").replace("$", "\\$")
        .replace(QChar(96), QString("\\") + QChar(96)).replace("%", "%%").replace("\\", "\\\\");
    const QByteArray entry = QString(
        "[Desktop Entry]\nType=Application\nName=Alienware Command Center\n"
        "Icon=aurora-r6-command-center\nExec=\"%1\" --autostart\nTerminal=false\n")
        .arg(executable).toUtf8();
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(entry) == entry.size() && file.commit();
}

DesktopWindow::DesktopWindow(bool snapshot)
{
    if (snapshot)
        return;
    tray.setIcon(qApp->windowIcon());
    tray.setToolTip(qApp->applicationDisplayName());
    menu.addAction("Show dashboard", this, &DesktopWindow::restore);
    menu.addAction("Settings", this, [this] { restore(); settingsDialog(); });
    menu.addSeparator();
    menu.addAction("Quit", qApp, &QApplication::quit);
    tray.setContextMenu(&menu);
    connect(&tray, &QSystemTrayIcon::activated, this, [this](auto reason) {
        if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick)
            restore();
    });
    tray.setVisible(preferences.value("tray", false).toBool());
}

bool DesktopWindow::startHidden() const
{
    return qApp->arguments().contains("--autostart") && tray.isVisible()
           && QSystemTrayIcon::isSystemTrayAvailable();
}

void DesktopWindow::restore()
{
    maximized ? showMaximized() : showNormal();
    raise();
    activateWindow();
}

void DesktopWindow::changeEvent(QEvent *event)
{
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::WindowStateChange && isMinimized() && tray.isVisible()
        && QSystemTrayIcon::isSystemTrayAvailable()) {
        maximized = static_cast<QWindowStateChangeEvent *>(event)->oldState().testFlag(Qt::WindowMaximized);
        QTimer::singleShot(0, this, [this] {
            if (isMinimized() && tray.isVisible() && QSystemTrayIcon::isSystemTrayAvailable())
                hide();
        });
    }
}

void DesktopWindow::settingsDialog()
{
    QDialog dialog(this);
    dialog.setWindowTitle("Settings");
    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(24, 20, 24, 20);
    layout->setSpacing(12);
    auto section = [&](QString title) {
        auto *label = new QLabel(title);
        label->setStyleSheet("color:#57e3ff; font-size:17px; font-weight:bold");
        layout->addWidget(label);
    };
    auto note = [&](QString text) {
        auto *label = new QLabel(text);
        label->setWordWrap(true);
        label->setFixedWidth(405);
        label->setStyleSheet("color:#aac9da");
        layout->addWidget(label);
    };
    section("Desktop");
    auto *login = new QCheckBox("Start Alienware Command Center at login");
    login->setChecked(QFile::exists(loginFile()));
    layout->addWidget(login);
    auto *minimize = new QCheckBox("Minimize to the system tray");
    minimize->setChecked(tray.isVisible());
    layout->addWidget(minimize);
    note(QSystemTrayIcon::isSystemTrayAvailable()
        ? "Enable both options to start in the tray. Click the alien icon to reopen the dashboard."
        : "No system tray detected. The dashboard will stay accessible from the taskbar.");
    section("Cooling");
    QProcess check;
    check.start("/usr/bin/systemctl", {"is-enabled", "aurora-r6.service"});
    const auto state = check.waitForFinished(2000) ? check.readAllStandardOutput().trimmed() : QByteArray();
    const bool enabled = state == "enabled";
    auto *boot = new QCheckBox("Restore the saved fan mode at Linux startup");
    boot->setEnabled(enabled || state == "disabled");
    boot->setChecked(enabled);
    layout->addWidget(boot);
    note(boot->isEnabled()
        ? "The service saves each verified mode. When enabled, it starts before login, after BIOS checks. Changing this requires administrator approval."
        : "Install the Aurora cooling service to manage startup. Linux cannot control fans during BIOS checks.");
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        QString executable = qEnvironmentVariable("APPIMAGE", QCoreApplication::applicationFilePath());
        if (!setLogin(login->isChecked(), executable)) {
            QMessageBox::warning(&dialog, "Settings", "Could not update " + loginFile());
            return;
        }
        preferences.setValue("tray", minimize->isChecked());
        preferences.sync();
        tray.setVisible(minimize->isChecked());
        if (boot->isChecked() == enabled) {
            dialog.accept();
            return;
        }
        // Change the next boot only. Never stop an active cooling session.
        auto *job = new QProcess(&dialog);
        buttons->setEnabled(false);
        connect(job, &QProcess::finished, &dialog, [&, job](int code, QProcess::ExitStatus status) {
            if (!code && status == QProcess::NormalExit)
                dialog.accept();
            else {
                buttons->setEnabled(true);
                QMessageBox::warning(&dialog, "Fan startup", "Could not change the boot setting.\n" +
                                     QString::fromUtf8(job->readAllStandardError()).left(300));
            }
        });
        connect(job, &QProcess::errorOccurred, &dialog, [&](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart) {
                buttons->setEnabled(true);
                QMessageBox::warning(&dialog, "Fan startup", "Could not start systemctl.");
            }
        });
        job->start("/usr/bin/systemctl", {boot->isChecked() ? "enable" : "disable", "aurora-r6.service"});
    });
    dialog.exec();
}
