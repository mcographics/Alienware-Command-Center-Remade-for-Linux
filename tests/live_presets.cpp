// Opt-in hardware verification. Never included in ctest.
#include "../app/src/dashboard.h"
#include "../app/src/fanpanel.h"
#include <QtTest/QTest>
#include <unistd.h>

QString readValue(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(f.readAll()).trimmed();
}
QString runCommand(const QString &, const QStringList &) { return {}; }

int main(int argc, char **argv)
{
    if (argc != 2 || QString(argv[1]) != "--run-chassis-verification" || !getuid())
        return 2;
    QApplication app(argc, argv);
    Dashboard d;
    FanPanel panel;
    const QString ctrl = d.controlDevice();
    QStringList folders = QDir(ctrl + "/hwmon").entryList({"hwmon*"}, QDir::Dirs);
    if (ctrl.isEmpty() || folders.size() != 1)
        return 2;
    QString hw = ctrl + "/hwmon/" + folders[0];
    bool ready = false;
    QString selected, message;
    panel.changed = [&](QString mode, QString text, bool ok) {
        d.serviceStatus(mode, text, ok);
        ready = ok;
        selected = mode;
        message = text;
    };
    d.preset = [&](int i) { panel.preset(i); };
    d.show();
    d.sample(hw);
    auto verify = [&](QString wanted) {
        QElapsedTimer timer;
        timer.start();
        while (!ready && timer.elapsed() < 15000)
            QTest::qWait(50);
        auto snapshot = readValue(ctrl + "/cooling_snapshot");
        auto front = readValue(hw + "/fan2_input").toInt();
        auto top = readValue(hw + "/fan3_input").toInt();
        qInfo().noquote() << QDateTime::currentDateTime().toString(Qt::ISODate) << "uid" << getuid()
                          << selected << snapshot << "RPM" << front << top << message;
        if (!ready || (!wanted.isEmpty() &&
                       (selected != wanted || !snapshot.startsWith("80=00 81=e0 82=e0 36=ff") ||
                        front < 200 || top < 200)))
            return false;
        if (wanted == "fixed 75")
            return snapshot.endsWith("37=bf 38=bf");
        if (wanted == "fixed 100")
            return snapshot.endsWith("37=ff 38=ff");
        return true;
    };
    panel.sample(ctrl, hw);
    if (!verify({}) || !selected.startsWith("adaptive "))
        return 1;
    const QStringList names{"75% Duty", "Max Speed", "Adaptive Auto"};
    const QStringList expected{"fixed 75", "fixed 100", selected};
    for (int i = 0; i < 3; i++) {
        QPushButton *button = nullptr;
        for (auto *b : d.findChildren<QPushButton *>())
            if (b->accessibleName() == names[i])
                button = b;
        if (!button || !button->isEnabled())
            return 1;
        QTest::mouseClick(button, Qt::LeftButton);
        if (!verify(expected[i]))
            return 1;
    }
    return 0;
}
