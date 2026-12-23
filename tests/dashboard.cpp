// Offscreen dashboard smoke test. Never run a system profile or RGB command.
#include "../app/src/dashboard.h"
#include "../app/src/fanpanel.h"
#include <QtTest/QTest>
#include <cassert>

QString readValue(const QString &) { return {}; }
QString runCommand(const QString &, const QStringList &)
{
    return "balanced:\nperformance:\npower-saver:";
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QTemporaryDir dir;
    if (!dir.isValid())
        return 1;
    qputenv("PATH", dir.path().toUtf8());
    auto stub = [&](QString name, QByteArray body) {
        QFile f(dir.filePath(name));
        if (!f.open(QIODevice::WriteOnly))
            qFatal("fixture");
        f.write("#!/bin/sh\n" + body);
        f.setPermissions(QFile::ReadOwner | QFile::ExeOwner);
    };
    qputenv("OUTPUT", dir.path().toUtf8());
    stub("powerprofilesctl",
         R"(if [ "$1" = "get" ]; then echo balanced; else echo "$@" > "$OUTPUT/profile"; fi)");
    stub("openrgb", R"(if [ "$1" = "--list-devices" ]; then
        echo "0: Test Chassis"
        echo "  Modes: [Direct] Static Breathing"
        echo "  Zones: 'Side Panel' Logo"
    else echo "$@" > "$OUTPUT/rgb"; fi)");
    Dashboard view;
    view.resize(1350, 765);
    int page = -1;
    view.details = [&](bool thermal) { page = thermal; };
    view.show();
    view.sample({});
    QTest::qWait(100);
    auto button = [&](QString title) {
        for (auto *b : view.findChildren<QPushButton *>())
            if (b->accessibleName().startsWith(title))
                return b;
        qFatal("Missing button");
    };
    auto click = [&](QString label) { QTest::mouseClick(button(label), Qt::LeftButton); };
    auto check = [](bool ok) {
        if (!ok)
            qFatal("Dashboard check failed");
    };
    check(!button("Max Speed")->isEnabled());
    FanPanel controls;
    controls.resize(535, 456);
    controls.show();
    view.openControl = [&](int mode) { controls.select(mode); };
    view.openControl(0);
    check(controls.request() == "auto");
    view.openControl(1);
    check(controls.request() == "manual 60 60");
    for (auto *slider : controls.findChildren<QSlider *>())
        if (slider->accessibleName() == "Top exhaust speed")
            slider->setValue(2);
    check(controls.request() == "manual 60 75");
    view.openControl(2);
    check(controls.request() == "fixed 60");
    view.openControl(3);
    check(controls.request() == "curve 51 59 68 38 42 46");
    for (auto *s : controls.findChildren<QSpinBox *>())
        if (s->accessibleName() == "CPU step 2")
            s->setValue(51);
    check(controls.request().isEmpty());
    for (auto *b : controls.findChildren<QPushButton *>())
        if (b->text().startsWith("Apply"))
            check(!b->isEnabled());
    controls.close();
    int preset = -1;
    view.preset = [&](int index) { preset = index; };
    view.serviceStatus("auto", "", true);
    click("Auto Curve");
    check(preset == 0);
    click("60% Duty");
    check(preset == 1);
    click("Max Speed");
    check(preset == 2);
    click("Thermals");
    check(page == 1);
    click("System telemetry");
    check(page == 0);
    click("Cooling history");
    check(page == 1);
    click("Balanced");
    QTest::qWait(200);
    auto output = [&](QString file) {
        QFile f(dir.filePath(file));
        if (!f.open(QIODevice::ReadOnly))
            qFatal("No output");
        return f.readAll().trimmed();
    };
    check(output("profile") == "set balanced");
    auto *wheel = button("Drag to change");
    QTest::mouseClick(wheel, Qt::LeftButton, Qt::NoModifier,
                      QPoint(wheel->width() - 9, wheel->height() / 2));
    click("#ff2848");
    auto selectFirst = []() {
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        if (!menu)
            qFatal("Missing menu");
        QTest::keyClick(menu, Qt::Key_Down);
        QTest::keyClick(menu, Qt::Key_Return);
    };
    QTimer::singleShot(150, selectFirst);
    click("Apply to selected");
    QTest::qWait(350);
    QTimer::singleShot(150, []() {
        if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
            box->accept();
    });
    click("Apply to selected");
    QTest::qWait(350);
    check(output("rgb") == "--device Test Chassis --color ff2848");
    qInfo() << "Dashboard smoke test passed";
}
