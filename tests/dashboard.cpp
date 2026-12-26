// Offscreen dashboard smoke test. Never run a system profile or RGB command.
#include "../app/src/dashboard.h"
#include "../app/src/vrtemperature.h"
#include "../app/src/fanpanel.h"
#include <QtTest/QTest>
#include <cassert>
#include <QLocalServer>
#include <QLocalSocket>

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
    bool settingsOpened = false;
    view.openSettings = [&] { settingsOpened = true; };
    click("Settings");
    check(settingsOpened);
    const QString chip = dir.filePath("hwmon/hwmon3");
    const QString zone = dir.filePath("thermal/thermal_zone1");
    check(QDir().mkpath(chip) && QDir().mkpath(zone));
    auto sensor = [&](QString path, QByteArray value) {
        QFile file(path);
        check(file.open(QIODevice::WriteOnly) && file.write(value) == value.size());
    };
    sensor(chip + "/temp1_label", "VRAM");
    sensor(chip + "/temp1_input", "62000");
    check(!VrTemperature::scan(dir.path()).hottest);
    sensor(chip + "/temp1_label", "CPU VRM");
    check(VrTemperature::scan(dir.path()).hottest == 62000);
    sensor(zone + "/type", "VR_MOS");
    sensor(zone + "/temp", "70500");
    check(VrTemperature::scan(dir.path()).hottest == 70500);
    sensor(chip + "/temp1_fault", "1");
    sensor(zone + "/temp", "N/A");
    check(!VrTemperature::scan(dir.path()).hottest);
    check(!button("Max Speed")->isEnabled());
    QSettings::setPath(QSettings::NativeFormat,QSettings::UserScope,dir.path());
    FanPanel controls;
    controls.resize(535, 456);
    controls.show();
    view.openControl = [&](int mode) { controls.select(mode); };
    view.openControl(0);
    check(controls.request() == "adaptive 45");

    QSlider *targetSlider = nullptr;

    for (auto *slider : controls.findChildren<QSlider *>())
        if (slider->accessibleName() == "CPU temperature target")
            targetSlider = slider;

    check(targetSlider != nullptr);
    check(targetSlider->minimum() == 38);
    check(targetSlider->maximum() == 60);

    for (int target : {38, 45, 50, 60}) {
        targetSlider->setValue(target);
        check(controls.request() ==
              QString("adaptive %1").arg(target));
    }

    for (int target : {38, 45, 50}) {
        bool found = false;

        for (auto *button : controls.findChildren<QPushButton *>()) {
            if (button->text() == QString::number(target) + "°C") {
                button->click();
                found = true;
                break;
            }
        }

        check(found);
        check(controls.request() ==
              QString("adaptive %1").arg(target));
    }

    targetSlider->setValue(45);
    view.openControl(1);
    check(controls.request() == "manual 50 50");
    for (auto *slider : controls.findChildren<QSlider *>())
        if (slider->accessibleName() == "Top exhaust speed")
            slider->setValue(3);
    check(controls.request() == "manual 50 75");
    view.openControl(2);
    check(controls.request() == "fixed 50");
    view.openControl(3);
    check(controls.request() == "curve 51 59 68 38 42 46");
    QApplication::processEvents();
    QComboBox *fan=nullptr, *slot=nullptr;
    for (auto *box: controls.findChildren<QComboBox*>()) {
        if (box->accessibleName()=="Curve fan") fan=box;
        if (box->accessibleName()=="Curve preset") slot=box;
    }
    check(fan && slot && slot->count()==3);
    auto action=[&](QString label) {
        for (auto *b:controls.findChildren<QPushButton*>())
            if (b->text()==label) { b->click(); return; }
        qFatal("Missing preset button");
    };
    fan->setCurrentIndex(1);
    auto *plot=controls.findChild<QWidget*>("curvePlot");
    check(plot && plot->isVisible());
    QPoint start(43+qRound((plot->width()-64)*36./65),plot->height()-23-qRound((plot->height()-36)*15./55));
    QTest::mousePress(plot,Qt::LeftButton,Qt::NoModifier,start);
    QTest::mouseMove(plot,start-QPoint(30,0));
    QTest::mouseRelease(plot,Qt::LeftButton,Qt::NoModifier,start-QPoint(30,0));
    check(controls.request().count(' ')==12);
    fan->setCurrentIndex(2);
    auto *gpu=controls.findChild<QCheckBox*>();
    gpu->setChecked(true);
    QStringList saved;
    for (int i=0;i<3;++i) {
        slot->setCurrentIndex(i);
        for (auto *s:controls.findChildren<QSpinBox*>())
            if (s->accessibleName()=="GPU step 1") s->setValue(51+i);
        saved<<controls.request();
        check(saved.last().count(' ')==15);
        action("Save");
    }
    check(saved[0]!=saved[1] && saved[1]!=saved[2]);
    for (int i=0;i<3;++i) {
        slot->setCurrentIndex(i);
        action("Load");
        check(controls.request()==saved[i]);
    }
    fan->setCurrentIndex(0);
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
    click("Adaptive Auto");
    check(preset == 0);
    click("50% Duty");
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
    check(!button("Apply to selected")->isEnabled());
    QLocalServer server;
    check(server.listen(dir.filePath("test.sock")));
    QList<QByteArray> sent;
    QObject::connect(&server, &QLocalServer::newConnection, [&] {
        auto *client = server.nextPendingConnection();
        QObject::connect(client, &QLocalSocket::readyRead, client, [&, client] {
            if (!client->canReadLine())
                return;
            sent << client->readLine().trimmed();
            client->write("{\"sent\":\"" + sent.last() + "\"}\n");
        });
        QObject::connect(client, &QLocalSocket::disconnected, client, &QObject::deleteLater);
    });
    check(QFile(dir.filePath("alienfx")).open(QIODevice::WriteOnly));
    view.sample({});
    auto select = [&](QString buttonName, QString item) {
        QTimer::singleShot(20, [item] {
            auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            if (menu)
                for (auto *action : menu->actions())
                    if (action->text() == item) {
                        action->trigger();
                        menu->close();
                        return;
                    }
            qFatal("Missing menu item");
        });
        click(buttonName);
    };
    select("Select a lighting", "Zone 2");
    click("Apply to selected");
    QTest::qWait(650);
    check(sent.size() == 1 && sent.first() == "rgb 2 ff2848");
    sent.clear();
    select("Select a lighting", "All zones");
    for (QString name : {"Breathing", "Pulsing", "Blinking", "Spectrum"}) {
        select("Lighting mode", name);
        click("Apply to selected");
        check(button("Stop animation")->isEnabled());
        QTest::qWait(1900);
        check(sent.size() >= 2 && sent.first() != sent.last());
        for (const auto &cmd : sent)
            check(cmd.startsWith("rgb 7 ") && cmd.size() == 12);
        click("Stop animation");
        QTest::qWait(700);
        check(sent.last() == "rgb 7 ff2848");
        sent.clear();
    }
    qInfo() << "Dashboard smoke test passed";
}
