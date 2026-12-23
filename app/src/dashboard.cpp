#include "dashboard.h"
#include <cmath>
#include <QLocalSocket>

QString readValue(const QString &);
QString runCommand(const QString &, const QStringList &);

namespace
{
bool animated(const QString &name)
{
    return name == "Breathing" || name == "Pulsing" || name == "Blinking" ||
           name == "Spectrum" || name == "Rainbow";
}

QColor lightFrame(const QString &name, QColor base, int speed, qint64 ms)
{
    if (name == "Off")
        return Qt::black;
    if (!animated(name))
        return base;
    // Keep blink edges distinct and use more steps for a complete hue rotation.
    const double fastest = name == "Blinking" ? 1200. : name == "Pulsing" ? 1800. :
                           name == "Breathing" ? 3000. : 6000.;
    const double period = fastest * std::pow(4., 1. - speed / 100.);
    const double phase = std::fmod(ms / period, 1.);
    if (name == "Spectrum")
        return QColor::fromHsv((qMax(0, base.hue()) + int(360 * phase)) % 360, 255, 255);
    if (name == "Blinking")
        return phase < .5 ? base : QColor(Qt::black);
    const double wave = .5 + .5 * std::cos(6.283185307179586 * phase);
    const double level = name == "Pulsing" ? .05 + .95 * wave * wave * wave : wave;
    return QColor(qRound(base.red() * level), qRound(base.green() * level),
                  qRound(base.blue() * level));
}

const QStringList ids{"balanced", "performance", "power-saver"};
const QStringList titles{"Balanced", "Performance", "Power saver"};
const QStringList modes{"Auto", "Manual", "Fixed", "Curve"};
const QStringList labels{"Auto Curve", "60% Duty", "Max Speed"};
const QStringList paletteColors{"#214dff", "#00dcff", "#04ef70", "#b0ff00",
                                "#ffb400", "#ff2848", "#f600ef", "#842bff"};
const QString cpuPath = "/sys/devices/system/cpu/cpu0/cpufreq/";
QString controller()
{
#ifdef AURORA_TEST_DASHBOARD
    return qEnvironmentVariable("OUTPUT");
#else
    QDir bus("/sys/bus/wmi/devices");
    const auto matches = bus.entryList({"A70591CE-A997-11DA-B012-B622A1EF5492-*"}, QDir::Dirs);
    if (matches.size() != 1)
        return {};
    auto path = bus.filePath(matches.first());
    return QFileInfo(path + "/driver").symLinkTarget().endsWith("/aurora-r6-hwmon") ? path
                                                                                    : QString();
#endif
}
double number(QString s, double divisor = 1)
{
    bool ok;
    double v = s.toDouble(&ok);
    return ok && std::isfinite(v) && v >= 0 ? v / divisor : -1;
}
QString pct(double n) { return n < 0 ? "—" : QString::number(qRound(n)) + "%"; }
QString fixed(double n, int precision = 1) { return QString::number(n, 'f', precision); }
QString textField(QString source, QString pattern)
{
    return QRegularExpression(pattern).match(source).captured(1).trimmed();
}
} // namespace

Dashboard::Dashboard(QWidget *parent) : QWidget(parent), art(":/resources/aurora.png")
{
    // Render the reference's line icons as translucent glyphs on any panel.
    auto glyphs = art.toImage().convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < glyphs.height(); ++y) {
        auto *row = reinterpret_cast<QRgb *>(glyphs.scanLine(y));
        for (int x = 0; x < glyphs.width(); ++x) {
            auto pixel = row[x];
            int brightness = std::max({qRed(pixel), qGreen(pixel), qBlue(pixel)});
            int alpha = qBound(0, (brightness - 68) * 2, 255);
            row[x] = qRgba(qRed(pixel), qGreen(pixel), qBlue(pixel), alpha);
        }
    }
    icons = QPixmap::fromImage(glyphs);
    setMinimumSize(1050, 600);
    setFocusPolicy(Qt::StrongFocus);
    setFocus();
    setAttribute(Qt::WA_OpaquePaintEvent);
    rgbJob = new QProcess(this);
    lightTimer.setSingleShot(true);
    lightTimer.setTimerType(Qt::PreciseTimer);
    connect(&lightTimer, &QTimer::timeout, this, &Dashboard::advanceLighting);
    stopLight = hit({466, 534, 117, 36}, "Stop animation", [this] { stopLighting(); });
    stopLight->setEnabled(false);
    model = readValue("/sys/class/dmi/id/product_name").remove("Alienware ");
    bios = readValue("/sys/class/dmi/id/bios_version");
    cpuName = textField(readValue("/proc/cpuinfo"), "model name\\s*:\\s*([^\\n]+)");
    cpuName.remove("(R)").remove("(TM)").replace(" CPU @ ", "\n");
    maxGHz = number(readValue(cpuPath + "cpuinfo_max_freq"), 1e6);
    QString list = runCommand("powerprofilesctl", {"list"});
    for (const auto &id : ids)
        if (list.contains(id + ":"))
            profiles << id;
    pollProfile();
    auto *profileTimer = new QTimer(this);
    connect(profileTimer, &QTimer::timeout, this, &Dashboard::pollProfile);
    profileTimer->start(8000);

    hit({419, 69, 182, 54}, "Home", [this] { navigate(0); });
    hit({609, 69, 158, 54}, "AlienFX lighting", [this] { lighting(); });
    hit({776, 69, 162, 54}, "Thermals and history", [this] { details(true); });
    hit({946, 69, 196, 54}, "Performance profiles", [this] { profileMenu(); });
    hit({1150, 69, 167, 54}, "System telemetry", [this] { details(false); });
    hit({1595, 14, 49, 43}, "About the dashboard", [this] { info(); });
    for (int i = 0; i < 3; i++) {
        profileButtons[i] =
            hit({1227 + i * 140, 212, 130, 91}, titles[i], [this, i] { setProfile(ids[i]); });
        profileButtons[i]->setEnabled(profiles.contains(ids[i]));
        presetButtons[i] = hit({674 + i * 158, 584, 151, 43}, labels[i], [this, i] {
            if (preset)
                preset(i);
        });
        presetButtons[i]->setEnabled(false);
    }
    hit({284, 588, 299, 36}, "Select a lighting device or chassis zone", [this] { lighting(); });
    picker =
        hit({330, 629, 134, 134}, "Drag to change hue or saturation. Enter opens the color dialog.",
            [this] { colorPicker(); });
    picker->installEventFilter(this);
    picker->setStyleSheet(
        "QPushButton{background:transparent;border:0;}QPushButton:focus{border:1px solid #4aefff;}");
    hit({473, 674, 113, 42}, "Enter a custom color", [this] { colorPicker(); });
    hit({469, 719, 119, 31}, "Lighting effect speed", [this] {
        if (!animated(effect))
            return;
        bool ok;
        int n = QInputDialog::getInt(this, "Lighting", "Effect speed (%)", speed, 0, 100, 1, &ok);
        if (ok) {
            speed = n;
            update();
        }
    });
    for (int i = 0; i < 8; i++)
        hit({286 + i * 36, 767, 30, 28}, paletteColors[i], [this, i] {
            chosen = QColor(paletteColors[i]);
            update();
        });
    hit({283, 807, 152, 43}, "Lighting mode", [this] { chooseEffect(); });
    hit({445, 807, 136, 43}, "Apply to selected device", [this] { applyRGB(); });
    hit({1231, 589, 403, 52}, "System information", [this] { info(); });
    hit({1231, 653, 403, 52}, "Storage and sensor readings", [this] { details(false); });
    hit({1231, 717, 403, 52}, "Cooling history", [this] { details(true); });
    hit({1231, 781, 403, 52}, "Chassis controls", [this] { details(true); });

    frame.start();
    auto *timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, [this] {
        double dt = qMin(0.12, frame.restart() / 1000.);
        if (!isVisible() || window()->isMinimized())
            return;
        double k = 1 - std::exp(-dt * 11);
        for (int i = 0; i < 3; i++) {
            temp[i].step(k);
            rpm[i].step(k);
            pwm[i].step(k);
            // Visual slowdown keeps blade direction readable at typical fan speeds.
            if (rpm[i].value > 0)
                angle[i] = std::fmod(angle[i] + rpm[i].shown * dt * 0.12, 360.);
        }
        ram.step(k);
        storage.step(k);
        auto view = viewport();
        double scale = view.width() / 1671.;
        auto redraw = [&](QRectF area) {
            update(QRectF(view.x() + area.x() * scale, view.y() + area.y() * scale,
                          area.width() * scale, area.height() * scale)
                       .toAlignedRect());
        };
        if (tabIndex)
            return;
        for (int i = 0; i < 3; i++) {
            if (rpm[i].value > 0)
                redraw({670., 645. + 65 * i, 50, 50});
            if (pwm[i].value != pwm[i].shown)
                redraw({870., 658. + 65 * i, 234, 23});
        }
        if (stopLight->isEnabled() && runningEffect != "Blinking")
            redraw({93, 602, 122, 260});
        if (ram.value != ram.shown || storage.value != storage.shown)
            redraw({614, 469, 554, 19});
        for (int i = 0; i < 3; i++)
            if (temp[i].value != temp[i].shown)
                redraw({597. + i * 193, 201, 202, 202});
    });
    timer->setTimerType(Qt::PreciseTimer);
    timer->start(16);
}

QRectF Dashboard::viewport() const
{
    double scale = qMin(width() / 1671., height() / 941.);
    return {(width() - 1671 * scale) / 2, (height() - 941 * scale) / 2, 1671 * scale, 941 * scale};
}
QString Dashboard::controlDevice() const { return controller(); }
void Dashboard::setPages(QStackedWidget *stack)
{
    pages = stack;
    pages->setParent(this);
    pages->hide();
    resizeEvent(nullptr);
}
void Dashboard::navigate(int index)
{
    if (!pages)
        return;
    tabIndex = index;
    for (auto [r, b] : controls)
        if (r.y() > 124)
            b->setVisible(!index);
    if (index)
        pages->setCurrentIndex(index == 2 ? 0 : 1);
    pages->setVisible(index != 0);
    setFocus();
    update();
}
void Dashboard::resizeEvent(QResizeEvent *)
{
    auto view = viewport();
    double s = view.width() / 1671.;
    if (pages) {
        const bool compact = s < 0.82;
        if (pages->property("compact").toBool() != compact) {
            pages->setProperty("compact", compact);
            pages->setStyleSheet(compact ? R"(
             QLabel#reading{font-size:20px;}
             QLabel#section{font-size:17px;}
             QLabel#note{font-size:12px;}
             QPushButton,QPushButton#primary,QPushButton#step,QSpinBox,QComboBox{padding-top:3px;padding-bottom:3px;}
             QProgressBar{max-height:6px;min-height:6px;}
            )"
                                         : "");
        }
    }
    if (pages)
        pages->setGeometry(QRectF(view.x() + 14 * s, view.y() + 136 * s, 1643 * s, 738 * s).toRect());
    for (auto [r, b] : controls)
        b->setGeometry(
            QRectF(view.left() + r.x() * s, view.top() + r.y() * s, r.width() * s, r.height() * s)
                .toRect());
}
QPushButton *Dashboard::hit(QRect r, QString label, std::function<void()> callback)
{
    auto *b = new QPushButton(this);
    b->setAccessibleName(label);
    b->setToolTip(label);
    b->setCursor(Qt::PointingHandCursor);
    b->setStyleSheet(
        "QPushButton{background:transparent;border:0;border-radius:7px;}"
        "QPushButton:hover{background:rgba(60,205,255,32);border:1px solid #39caf5;}"
        "QPushButton:focus{border:1px solid #9eeaff;} QPushButton:pressed{background:#145978;}");
    connect(b, &QPushButton::clicked, this, callback);
    controls.append({r, b});
    return b;
}
void Dashboard::gpu(const QStringList &f)
{
    update();
    if (f.size() != 7) {
        gpuName.clear();
        temp[1].set(-1);
        gpuLoad.clear();
        return;
    }
    gpuName = f[0];
    double mem = number(f[5], 1024);
    if (mem > 0)
        gpuName += "\n" + fixed(mem, 1) + " GiB VRAM";
    temp[1].set(number(f[1]));
    gpuLoad = pct(number(f[2]));
}
void Dashboard::sample(const QString &base)
{
    update();
    connected = !base.isEmpty();
    driver = readValue("/sys/module/aurora_r6_hwmon/version");
    auto ctrl = controller();
    bool available = !ctrl.isEmpty() && QFileInfo::exists(ctrl + "/alienfx");
    if (available && !nativeAvailable && rgbDevice.isEmpty())
        selectChassis();
    nativeAvailable = available;
    QString snap = ctrl.isEmpty() ? QString() : readValue(ctrl + "/cooling_snapshot");
    mode = snap.contains("81=00 82=00")   ? "Firmware auto"
           : snap.contains("81=e0 82=e0") ? "Manual duty"
                                          : "Mode unavailable";
    activeMode = ctrl.isEmpty() ? QString() : readValue(ctrl + "/chassis_control");
    if (activeMode == "test")
        mode = "Timed test";
    else if (activeMode == "fault")
        mode = "Check recovery";
    else if (mode == "Manual duty" && modes.contains(activeMode, Qt::CaseInsensitive))
        mode = activeMode.toUpper();
    if (activeMode.isEmpty() && mode == "Firmware auto")
        activeMode = "auto";
    auto stat = readValue("/proc/stat").section('\n', 0, 0).simplified().split(' ');
    cpuLoad.clear();
    if (stat.size() >= 9) {
        qint64 total = 0;
        for (int j = 1; j <= 8; j++)
            total += stat[j].toLongLong();
        qint64 idle = stat[4].toLongLong() + stat[5].toLongLong();
        if (lastTotal && total > lastTotal)
            cpuLoad =
                pct(qBound(0., 100. * (1. - double(idle - lastIdle) / (total - lastTotal)), 100.));
        lastTotal = total;
        lastIdle = idle;
    }
    clockGHz = number(readValue(cpuPath + "scaling_cur_freq"), 1e6);
    double package = -1;
    QDir d("/sys/class/hwmon");
    for (auto name : d.entryList({"hwmon*"}, QDir::Dirs)) {
        auto p = d.filePath(name);
        auto kind = readValue(p + "/name");
        if (kind == "coretemp" || kind == "k10temp") {
            package = number(readValue(p + "/temp1_input"), 1000);
            break;
        }
    }
    auto sensor = [&](QString file, double divisor = 1.) {
        return connected ? number(readValue(base + "/" + file), divisor) : -1.;
    };
    temp[0].set(package >= 0 ? package : sensor("temp1_input", 1000));
    double ambient = sensor("temp2_input", 1000);
    temp[2].set(ambient > 0 ? ambient : -1);
    for (int i = 0; i < 3; i++) {
        rpm[i].set(sensor(QString("fan%1_input").arg(i + 1)));
        pwm[i].set(sensor(QString("pwm%1").arg(i + 1), 2.55));
    }
    auto mem = readValue("/proc/meminfo");
    totalRam = number(textField(mem, "MemTotal:\\s*(\\d+)"), 1048576);
    double avail = number(textField(mem, "MemAvailable:\\s*(\\d+)"), 1048576);
    usedRam = avail >= 0 && totalRam > 0 ? totalRam - avail : -1;
    ram.set(usedRam >= 0 ? 100. * usedRam / totalRam : -1);
    auto root = QStorageInfo::root();
    root.refresh();
    totalDisk = root.bytesTotal() / 1073741824.;
    storage.set(root.isValid() && totalDisk > 0 && root.bytesFree() >= 0
                    ? 100. * (1. - double(root.bytesFree()) / root.bytesTotal())
                    : -1);
}

void Dashboard::pollProfile()
{
    auto *p = new QProcess(this);
    connect(p, &QProcess::finished, this, [this, p](int code, QProcess::ExitStatus status) {
        profile = code == 0 && status == QProcess::NormalExit
                      ? QString::fromUtf8(p->readAllStandardOutput()).trimmed()
                      : QString();
        p->deleteLater();
        update();
    });
    connect(p, &QProcess::errorOccurred, this, [this, p](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            profile.clear();
            p->deleteLater();
        }
    });
    p->start("powerprofilesctl", {"get"});
    QTimer::singleShot(4000, p, [p] {
        if (p->state() != QProcess::NotRunning)
            p->kill();
    });
}
void Dashboard::setProfile(QString id)
{
    if (!profiles.contains(id))
        return;
    command(new QProcess(this), "powerprofilesctl", {"set", id}, [this](QString) { pollProfile(); });
}
void Dashboard::command(QProcess *job, QString program, QStringList args,
                        std::function<void(QString)> done)
{
    if (job->state() != QProcess::NotRunning)
        return;
    job->disconnect(this);
    bool temporary = job != rgbJob;
    connect(job, &QProcess::errorOccurred, this, [this, job, temporary](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) {
            QMessageBox::warning(this, "Command unavailable", job->errorString());
            if (temporary)
                job->deleteLater();
        }
    });
    connect(job, &QProcess::finished, this,
            [this, job, done, temporary](int code, QProcess::ExitStatus status) {
                auto output = QString::fromUtf8(job->readAllStandardOutput());
                auto error = QString::fromUtf8(job->readAllStandardError()).trimmed();
                if (code == 0 && status == QProcess::NormalExit)
                    done(output);
                else
                    QMessageBox::warning(
                        this, "Command failed",
                        error.isEmpty() ? "The operation was cancelled or could not be completed."
                                        : error.left(500));
                if (temporary)
                    job->deleteLater();
                update();
            });
    job->start(program, args);
}
void Dashboard::serviceStatus(QString selection, QString message, bool enabled)
{
    selected = selection;
    serviceMessage = message;
    for (auto *b : presetButtons)
        b->setEnabled(enabled);
    update();
}
void Dashboard::profileMenu()
{
    QMenu menu(this);
    for (int i = 0; i < 3; i++) {
        auto *a = menu.addAction(titles[i], this, [this, i] { setProfile(ids[i]); });
        a->setEnabled(profiles.contains(ids[i]));
        a->setCheckable(true);
        a->setChecked(profile == ids[i]);
    }
    menu.exec(QCursor::pos());
}
void Dashboard::info()
{
    QMessageBox box(this);
    box.setWindowTitle("Remade for Linux · System information");
    box.setTextFormat(Qt::PlainText);
    box.setText(
        QString("Remade for Linux\nBuilt for the Community\n\n%1\n%2\nKernel %3\nBIOS %4\nAurora "
                "driver %5\nPower profile: %6\nChassis: %7\n\n"
                "CPU temperature uses the CPU package sensor when available. System is the case "
                "ambient sensor. "
                "Fan bars show measured PWM duty. A zero RPM reading can also indicate a missing "
                "tachometer signal. "
                "Lighting colors are previews until sent to the R6 chassis or an OpenRGB device.")
            .arg(model, QSysInfo::prettyProductName(), QSysInfo::kernelVersion(), bios,
                 driver.isEmpty() ? "unavailable" : driver,
                 profile.isEmpty() ? "unavailable" : profile, mode));
    box.exec();
}
bool Dashboard::eventFilter(QObject *obj, QEvent *event)
{
    if (obj != picker)
        return QWidget::eventFilter(obj, event);
    if (event->type() == QEvent::MouseButtonRelease && dragMode) {
        dragMode = 0;
        return true;
    }
    if (event->type() != QEvent::MouseButtonPress && event->type() != QEvent::MouseMove)
        return false;
    auto *mouse = static_cast<QMouseEvent *>(event);
    auto pos = mouse->position() * 134. / picker->width() - QPointF(67, 67);
    if (event->type() == QEvent::MouseButtonPress && mouse->button() == Qt::LeftButton)
        dragMode = std::hypot(pos.x(), pos.y()) > 45 ? 1 : 2;
    if (!dragMode)
        return false;
    if (dragMode == 1) {
        double degrees = std::atan2(-pos.y(), pos.x()) * 180 / 3.14159265;
        chosen = QColor::fromHsv((qRound(degrees) + 360) % 360, 255, 255);
    } else {
        chosen =
            QColor::fromHsvF(qMax(0., double(chosen.hsvHueF())), qBound(0., (pos.x() + 32) / 64, 1.),
                             qBound(0., (32 - pos.y()) / 64, 1.));
    }
    update();
    return true;
}
void Dashboard::colorPicker()
{
    auto color = QColorDialog::getColor(chosen, this, "AlienFX · Preview color");
    if (color.isValid()) {
        chosen = color;
        update();
    }
}
void Dashboard::discover()
{
    if (rgbJob->state() != QProcess::NotRunning)
        return;
    nativeSelected = false;
    devices.clear();
    zones.clear();
    zone = -1;
    rgbDevice.clear();
    effect = "Direct";
    update();
    command(rgbJob, "openrgb", {"--list-devices"}, [this](QString output) {
        for (auto line : output.split('\n')) {
            auto match = QRegularExpression("^\\s*(\\d+):\\s+(.+)$").match(line);
            if (match.hasMatch())
                devices << line.trimmed();
        }
        rgbJob->setProperty("inventory", output);
        if (devices.isEmpty())
            QMessageBox::information(
                this, "OpenRGB",
                "No supported RGB devices were reported. Color preview remains available.");
        else
            lighting();
    });
}
void Dashboard::selectChassis()
{
    nativeSelected = true;
    rgbDevice = "Aurora R6 · All zones";
    zones = {"Zone 1", "Zone 2", "Zone 3"};
    zone = -1;
    effect = "Static";
    effects = {"Static", "Breathing", "Pulsing", "Spectrum", "Blinking", "Off"};
    update();
}

void Dashboard::startLighting()
{
    runningEffect = effect;
    lightSpeed = speed;
    baseColor = chosen;
    lightMask = zone < 0 ? 7 : 1 << zone;
    lightClock.start();
    pendingLight = true;
    stopLight->setEnabled(animated(runningEffect));
    advanceLighting();
    update();
}

void Dashboard::stopLighting()
{
    runningEffect = "Static";
    stopLight->setEnabled(false);
    pendingLight = true;
    advanceLighting();
    update();
}

void Dashboard::advanceLighting()
{
    if (sendingColor)
        return;
    lightTimer.stop();
    const auto elapsed = lastWrite.isValid() ? lastWrite.elapsed() : lightInterval;
    if (elapsed < lightInterval) {
        lightTimer.start(int(lightInterval - elapsed));
        return;
    }
    const QColor next = lightFrame(runningEffect, baseColor, lightSpeed, lightClock.elapsed());
    // Match the driver's 0–14 levels per channel to skip duplicate WMI writes.
    auto levels = [](QColor c) {
        auto level = [](int v) { return (v * 14 + 127) / 255; };
        return qRgb(level(c.red()), level(c.green()), level(c.blue()));
    };
    if (!pendingLight && levels(next) == levels(sentColor) && sentMask == lightMask) {
        lightTimer.start(25);
        return;
    }
    sendingColor = true;
    pendingLight = false;
    auto *socket = new QLocalSocket(this);
    const int mask = lightMask;
    const QString cmd = QString("rgb %1 %2").arg(mask).arg(next.name().mid(1));
    auto finish = [this, socket, cmd, next, mask](QJsonObject reply) {
        if (socket->property("done").toBool())
            return;
        socket->setProperty("done", true);
        socket->abort();
        socket->deleteLater();
        sendingColor = false;
        lastWrite.start();
        if (reply.value("sent").toString() != cmd) {
            runningEffect.clear();
            pendingLight = false;
            stopLight->setEnabled(false);
            update();
            QMessageBox::warning(this, "AlienFX", reply.value("error").toString(
                "Lighting request unconfirmed. Check the Aurora service and driver."));
            return;
        }
        lightInterval = qMax(130, reply.value("interval_ms").toInt(550));
        sentColor = next;
        sentMask = mask;
        if (pendingLight || animated(runningEffect))
            lightTimer.start(lightInterval);
        else
            QToolTip::showText(QCursor::pos(), "Sent to firmware · Check the chassis lights", this);
        update();
    };
    connect(socket, &QLocalSocket::connected, this, [socket, cmd] {
        socket->write(cmd.toLatin1() + "\n");
    });
    connect(socket, &QLocalSocket::readyRead, this, [socket, finish] {
        if (socket->canReadLine())
            finish(QJsonDocument::fromJson(socket->readLine()).object());
    });
    connect(socket, &QLocalSocket::errorOccurred, this, [finish] { finish({}); });
    QTimer::singleShot(12000, socket, [finish] { finish({}); });
#ifdef AURORA_TEST_DASHBOARD
    socket->connectToServer(qEnvironmentVariable("OUTPUT") + "/test.sock");
#else
    socket->connectToServer("/run/aurora-r6.sock");
#endif
}

void Dashboard::lighting()
{
    QMenu menu(this);
    if (nativeAvailable)
        menu.addAction("Aurora R6 chassis", this, &Dashboard::selectChassis);
    if (!rgbDevice.isEmpty()) {
        menu.addAction("All zones", this, [this] {
            zone = -1;
            update();
        });
        for (int z = 0; z < zones.size(); z++)
            menu.addAction(zones[z], this, [this, z] {
                zone = z;
                update();
            });
        menu.addSeparator();
    }
    for (auto name : devices) {
        menu.addAction(name, this, [this, name] {
            nativeSelected = false;
            rgbDevice = name;
            effect = "Direct";
            effects = {"Direct"};
            QString lines = rgbJob->property("inventory").toString().section(name, 1, 1);
            auto modes = textField(lines.section(QRegularExpression("\\n\\s*\\d+: "), 0, 0),
                                   "Modes:\\s*([^\\n]+)");
            zones.clear();
            zone = -1;
            auto zoneLine = textField(lines.section(QRegularExpression("\\n\\s*\\d+: "), 0, 0),
                                      "Zones:[ \\t]*([^\\n]+)");
            auto matches =
                QRegularExpression(R"rx('([^']+)'|"([^"]+)"|(\S+))rx").globalMatch(zoneLine);
            while (matches.hasNext()) {
                auto match = matches.next();
                zones << match.captured(match.lastCapturedIndex());
            }
            for (QString s : {"Static", "Breathing", "Spectrum", "Rainbow", "Off"})
                if (modes.contains(QRegularExpression("\\b" + s + "\\b",
                                                      QRegularExpression::CaseInsensitiveOption)))
                    effects << s;
            update();
        });
    }
    menu.addAction("Scan for OpenRGB devices", this, &Dashboard::discover);
    menu.addAction("Choose preview color", this, &Dashboard::colorPicker);
    menu.exec(QCursor::pos());
}
void Dashboard::chooseEffect()
{
    if (rgbDevice.isEmpty()) {
        lighting();
        return;
    }
    QMenu menu(this);
    for (auto s : effects)
        menu.addAction(s, this, [this, s] {
            effect = s;
            update();
        });
    menu.exec(QCursor::pos());
}
void Dashboard::applyRGB()
{
    if (nativeSelected) {
        startLighting();
        return;
    }
    if (rgbDevice.isEmpty()) {
        discover();
        return;
    }
    QString deviceName = rgbDevice.section(':', 1).trimmed();
    if (deviceName.size() < 3 || devices.filter(deviceName, Qt::CaseInsensitive).size() != 1) {
        QMessageBox::warning(this, "Lighting", "Select a uniquely named RGB device.");
        return;
    }
    QStringList args{"--device", deviceName};
    if (zone >= 0)
        args << "--zone" << QString::number(zone);
    if (effect == "Breathing" || effect == "Rainbow" || effect == "Spectrum")
        args << "--mode" << effect << "--speed" << QString::number(speed);
    else if (effect != "Direct")
        args << "--mode" << effect;
    if (effect == "Direct" || effect == "Static" || effect == "Breathing")
        args << "--color" << chosen.name().mid(1);
    command(rgbJob, "openrgb", args, [this](QString) {
        QMessageBox::information(
            this, "Lighting",
            "OpenRGB finished the request. Check the selected device for the result.");
    });
}

void Dashboard::paintEvent(QPaintEvent *event)
{
    QPainter p(this);
    p.fillRect(rect(), QColor("#010609"));
    p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform |
                     QPainter::TextAntialiasing);
    auto view = viewport();
    p.translate(view.topLeft());
    p.scale(view.width() / 1671., view.width() / 1671.);
    const QColor white("#f4faff"), cyan("#34dfff"), ice("#bfd6e6"), muted("#89afc6"),
        green("#68f477");
    auto text = [&](QRectF r, QString s, int size, QColor color = QColor("#f4faff"),
                    bool bold = false, bool center = false) {
        QFont f("Segoe UI");
        f.setPixelSize(size);
        f.setWeight(bold ? QFont::DemiBold : QFont::Normal);
        p.setFont(f);
        p.setPen(color);
        if (!s.contains('\n'))
            s = p.fontMetrics().elidedText(s, Qt::ElideRight, int(r.width()));
        p.drawText(r, (center ? Qt::AlignHCenter : Qt::AlignLeft) | Qt::AlignVCenter, s);
    };
    // Only decorative assets are sampled from the supplied artwork.
    auto sprite = [&](QRect src, QRect dst) {
        p.save();

        p.drawPixmap(dst, src.height() < 100 && src.width() < 500 ? icons : art, src);
        p.restore();
    };
    auto icon = [&](int x, int y, int w, int h, int dx, int dy) {
        sprite({x, y, w, h}, {dx, dy, w, h});
    };
    auto line = [&](int x, int y, int x2, int y2, QColor c = QColor("#164154")) {
        p.setPen(QPen(c, 1));
        p.drawLine(x, y, x2, y2);
    };
    auto box = [&](QRectF r, bool active = false, int radius = 9, bool panel = false) {
        QLinearGradient g(r.topLeft(), r.bottomLeft());
        g.setColorAt(0, active ? "#075985" : panel ? "#030e14" : "#0b202c");
        g.setColorAt(.5, active ? "#06304e" : "#020a0f");
        g.setColorAt(1, active ? "#00618a" : panel ? "#031c27" : "#04131d");
        QLinearGradient edge(r.topLeft(), r.bottomLeft());
        edge.setColorAt(0, active ? "#a7efff" : panel ? "#124254" : "#3a6378");
        edge.setColorAt(.75, active ? "#00baff" : "#0b2b39");
        edge.setColorAt(1, active ? "#7ef5ff" : panel ? "#05b9ed" : "#19455c");
        p.setPen(QPen(edge, active ? 2 : 1.3));
        p.setBrush(g);
        p.drawRoundedRect(r, radius, radius);
        if (active || panel) {
            QLinearGradient glow(r.left(), 0, r.right(), 0);
            glow.setColorAt(0, Qt::transparent);
            glow.setColorAt(.5, active ? "#cbffff" : "#23dbff");
            glow.setColorAt(1, Qt::transparent);
            p.setPen(QPen(glow, active ? 3 : 1.5));
            p.drawLine(r.bottomLeft(), r.bottomRight());
        }
    };
    auto bar = [&](QRectF r, double v, QColor c) {
        p.setPen(QPen(QColor("#295267"), 1));
        p.setBrush(QColor("#101f2b"));
        p.drawRoundedRect(r, 6, 6);
        if (v <= 0)
            return;
        r.setWidth(qBound(0., v / 100., 1.) * r.width());
        QLinearGradient g(r.topLeft(), r.bottomRight());
        g.setColorAt(0, c.darker(145));
        g.setColorAt(1, c.lighter(140));
        p.setBrush(g);
        p.setPen(QPen(c, 1));
        p.drawRoundedRect(r, 6, 6);
    };
    // Only rasterize the panels intersecting the animation's dirty region.
    auto dirty = [&](QRectF area) {
        return event->region().intersects(p.transform().mapRect(area).toAlignedRect());
    };
    if (dirty({0, 0, 1671, 132})) {
        QRadialGradient glow(851, 90, 650);
        glow.setColorAt(0, "#043247");
        glow.setColorAt(1, "#000406");
        p.fillRect(QRect(0, 0, 1671, 119), glow);
        icon(28, 10, 59, 76, 29, 10);
        icon(106, 13, 312, 63, 105, 14);
        text({487, 5, 336, 55}, model, 35, white, true, true);
        line(846, 10, 846, 63, cyan);
        icon(898, 0, 60, 69, 893, 0);
        text({970, 1, 386, 36}, "Remade for Linux", 31, cyan, true);
        text({972, 36, 390, 24}, "Built for the Community", 18, ice);
        QColor state = connected ? green : QColor("#ffae69");
        p.setBrush(state);
        p.setPen(Qt::NoPen);
        p.drawEllipse(QPoint(1377, 34), 5, 5);
        text({1393, 11, 197, 44}, connected ? "Driver connected" : "Driver offline", 18, ice);
        icon(1467, 13, 33, 33, 1602, 17);
        line(0, 116, 1671, 116);
        const QStringList nav{"Home", "AlienFX", "Thermals", "Performance", "System"};
        const QRect navIcons[] = {{478, 81, 33, 31},
                                  {627, 79, 37, 38},
                                  {799, 79, 30, 38},
                                  {962, 79, 43, 36},
                                  {1167, 79, 40, 37}};
        const int nx[] = {477, 629, 804, 965, 1170};
        p.save();
        p.translate(tabIndex == 2 ? 340 : tabIndex == 4 ? 718 : 0, 0);
        QPainterPath tab;
        tab.moveTo(418, 123);
        tab.lineTo(449, 70);
        tab.lineTo(592, 70);
        tab.lineTo(606, 123);
        tab.closeSubpath();
        QLinearGradient tg(0, 70, 0, 124);
        tg.setColorAt(0, "#084361");
        tg.setColorAt(.75, "#005582");
        tg.setColorAt(1, "#008cc1");
        p.fillPath(tab, tg);
        QLinearGradient highlight(425, 0, 605, 0);
        highlight.setColorAt(0, Qt::transparent);
        highlight.setColorAt(.5, "#c3ffff");
        highlight.setColorAt(1, Qt::transparent);
        p.setPen(QPen(highlight, 3));
        p.drawLine(425, 122, 605, 122);
        p.restore();
        for (int i = 0; i < 5; i++) {
            auto src = navIcons[i];
            sprite(src, {nx[i], 80, src.width(), src.height()});
            text({nx[i] + src.width() + 9., 74, 152, 46}, nav[i], 18, i != tabIndex ? ice : white,
                 true);
        }
    }
    if (tabIndex) {
        sprite({0, 877, 1671, 64}, {0, 877, 1671, 64});
        return;
    }
    for (QRect r : {QRect(15, 142, 560, 365), QRect(592, 142, 597, 365), QRect(1207, 142, 452, 365),
                    QRect(16, 526, 608, 350), QRect(642, 526, 546, 350), QRect(1206, 526, 453, 350)})
        if (dirty(r.adjusted(-3, -3, 3, 3)))
            box(r, false, 23, true);

    if (dirty({15, 142, 560, 365})) {
        // Model and detected hardware
        sprite({29, 145, 259, 355}, {29, 145, 259, 355});
        text({304, 162, 255, 47}, model, 32, white, true);
        text({305, 207, 250, 32}, QSysInfo::prettyProductName(), 18, ice);
        const QStringList specs{cpuName, gpuName,
                                totalRam > 0 ? fixed(totalRam) + " GiB memory" : "Memory unavailable",
                                "BIOS  " + (bios.isEmpty() ? "—" : bios)};
        const QRect devicesArt[] = {
            {312, 260, 46, 46}, {312, 325, 46, 39}, {313, 383, 47, 38}, {319, 440, 42, 40}};
        for (int i = 0; i < 4; i++) {
            auto r = devicesArt[i];
            sprite(r, r);
            QString s = specs[i];
            if (i == 1)
                s.remove("NVIDIA ");
            text({372., r.center().y() - 30., 193, 60}, s.isEmpty() ? "Unavailable" : s, 17,
                 i < 2 ? white : ice);
        }
    }
    if (dirty({592, 142, 597, 365})) {
        icon(605, 157, 21, 33, 606, 157);
        text({632, 149, 333, 48}, "System Overview", 24, white, true);
        auto gauge = [&](int i, int x, QString title, QString sub, QColor c) {
            p.save();
            p.translate(x, 302);
            double fraction = qBound(0., temp[i].shown / 100., 1.);
            QRectF ring(-83, -83, 166, 166);
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(QColor("#0a2938"), 9));
            p.drawEllipse(ring);
            p.setPen(QPen(QColor("#154458"), 2));
            p.drawEllipse(ring.adjusted(9, 9, -9, -9));
            if (fraction > 0) {
                int span = -qRound(fraction * 300 * 16);
                for (int width : {21, 14, 8}) {
                    QColor color = c;
                    color.setAlpha(width == 8 ? 255 : width == 14 ? 38 : 13);
                    p.setPen(QPen(color, width, Qt::SolidLine, Qt::RoundCap));
                    p.drawArc(ring, 240 * 16, span);
                }
                p.setPen(QPen(c.darker(130), 3));
                p.drawArc(ring.adjusted(10, 10, -10, -10), 240 * 16, span);
            }
            for (int k = 0; k <= 50; k++) {
                double a = (120. + k * 6.) * 3.14159265 / 180.;
                QPointF v(qCos(a), qSin(a));
                p.setPen(QPen(QColor("#387185"), 1));
                p.drawLine(v * 92, v * (k % 5 ? 94 : 97));
            }
            text({-72, -48, 144, 49}, temp[i].value < 0 ? "—" : fixed(temp[i].value, 0) + "°C", 35,
                 white, true, true);
            text({-67, 3, 134, 31}, title, 19, white, true, true);
            text({-64, 35, 128, 27}, sub.isEmpty() ? "—" : sub, 16, c, false, true);
            p.restore();
        };
        gauge(0, 698, "CPU", cpuLoad, QColor("#00baff"));
        gauge(1, 892, "GPU", gpuLoad, QColor("#47ef38"));
        gauge(2, 1084, "System", temp[2].value < 0 ? "—" : "Ambient", cyan);
        line(612, 408, 1168, 408);
        line(892, 420, 892, 487);
        icon(618, 423, 46, 35, 618, 427);
        icon(916, 423, 45, 36, 916, 427);
        text({674, 414, 208, 28}, "RAM", 17, ice, true);
        text({674, 440, 210, 25},
             ram.value < 0 ? "—"
                           : fixed(usedRam) + " / " + fixed(totalRam) + " GiB  ·  " + pct(ram.value),
             16);
        text({970, 414, 210, 28}, "Root filesystem", 17, ice, true);
        text({970, 440, 205, 25},
             storage.value < 0 ? "—"
                               : fixed(totalDisk, 0) + " GiB  ·  " + pct(storage.value) + " used",
             16);
        bar({620, 473, 252, 10}, ram.shown, cyan);
        bar({919, 473, 243, 10}, storage.shown, QColor("#9852ff"));
    }
    if (dirty({1207, 142, 452, 365}) || dirty({16, 526, 608, 350})) {
        icon(1227, 156, 39, 36, 1226, 155);
        text({1277, 148, 361, 48}, "Performance Profile", 24, white, true);
        QRect profileIcons[] = {{1250, 225, 50, 41}, {1358, 227, 54, 39}, {1471, 226, 48, 41}};
        for (int i = 0; i < 3; i++) {
            int x = 1227 + i * 140;
            p.save();
            if (!profiles.contains(ids[i]))
                p.setOpacity(.45);
            box({double(x), 212, 130, 91}, profile == ids[i]);
            sprite(profileIcons[i], {x + 43, 224, 44, 37});
            text({double(x), 263, 130, 32}, titles[i], 16, white, true, true);
            p.restore();
        }
        line(1226, 336, 1639, 336);
        icon(1226, 355, 40, 40, 1225, 352);
        text({1276, 346, 348, 50}, "Processor frequency", 23, white, true);
        text({1230, 405, 214, 34}, "CPU 0  ·  Current clock", 17, ice);
        text({1460, 400, 174, 40}, clockGHz < 0 ? "—" : fixed(clockGHz, 2) + " GHz", 24, cyan, true,
             true);
        bar({1231, 460, 398, 11}, clockGHz >= 0 && maxGHz > 0 ? clockGHz / maxGHz * 100 : -1, cyan);

        icon(47, 534, 36, 39, 46, 534);
        text({91, 531, 300, 42}, "AlienFX Lighting", 24, white, true);
        if (stopLight->isEnabled()) {
            text({297, 534, 159, 36}, runningEffect, 16, cyan, true, true);
            box({466, 534, 117, 36});
            text({466, 534, 117, 36}, "Stop", 16, white, true, true);
        }
        sprite({62, 581, 185, 287}, {62, 581, 185, 287});
        QPainterPath lights;
        lights.moveTo(108, 613);
        lights.lineTo(114, 738);
        lights.lineTo(110, 849);
        lights.moveTo(201, 610);
        lights.lineTo(194, 738);
        lights.lineTo(199, 849);
        lights.moveTo(114, 738);
        lights.lineTo(194, 738);
        QColor preview = chosen;
        if (stopLight->isEnabled())
            preview = runningEffect == "Blinking" && sentColor.isValid() ? sentColor :
                      lightFrame(runningEffect, baseColor, lightSpeed, lightClock.elapsed());
        for (int w : {14, 7, 3}) {
            QColor color = preview;
            color.setAlpha(w == 3 ? 255 : 25);
            p.setPen(QPen(color, w));
            p.drawPath(lights);
        }
        text({214, 702, 96, 28}, "Preview", 15, muted, false, true);
        box({284, 588, 299, 36});
        text({297, 588, 252, 36},
             rgbJob->state() != QProcess::NotRunning ? "Connecting…"
             : rgbDevice.isEmpty()                   ? "Select RGB device"
             : zone >= 0                             ? zones.value(zone)
                                                     : rgbDevice,
             16);
        text({550, 584, 30, 35}, "⌄", 20, ice, true, true);
        p.save();
        p.translate(397, 696);
        QConicalGradient wheel(0, 0, 0);
        for (int i = 0; i <= 12; i++)
            wheel.setColorAt(i / 12., QColor::fromHsv(i * 30 % 360, 255, 255));
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(wheel, 17));
        p.drawEllipse(QPoint(), 55, 55);
        double hue = qMax(0, chosen.hue()) * 3.14159265 / 180.;
        p.setPen(QPen(white, 2));
        p.drawEllipse(QPointF(55 * cos(hue), -55 * sin(hue)), 7, 7);
        QLinearGradient sv(-32, 0, 32, 0);
        sv.setColorAt(0, Qt::white);
        sv.setColorAt(1, QColor::fromHsv(qMax(0, chosen.hue()), 255, 255));
        QLinearGradient val(0, -32, 0, 32);
        val.setColorAt(0, Qt::transparent);
        val.setColorAt(1, Qt::black);
        p.fillRect(-32, -32, 64, 64, sv);
        p.fillRect(-32, -32, 64, 64, val);
        p.drawEllipse(QPointF(-32 + 64 * chosen.saturationF(), 32 - 64 * chosen.valueF()), 4, 4);
        p.restore();
        if (animated(effect))
            text({469, 719, 119, 31}, "Speed " + pct(speed), 15, ice, false, true);
        text({472, 676, 118, 36}, chosen.name().toUpper(), 16, ice, true, true);
        for (int i = 0; i < 8; i++) {
            QColor color(paletteColors[i]);
            p.setPen(QPen(chosen == color ? white : color.darker(), chosen == color ? 2 : 1));
            p.setBrush(color);
            p.drawRoundedRect(287 + i * 36, 770, 25, 22, 4, 4);
        }
        box({283, 807, 152, 43});
        text({283, 807, 152, 43}, effect + "   ⌄", 16, white, false, true);
        box({445, 807, 136, 43}, true);
        text({445, 807, 136, 43}, rgbDevice.isEmpty() ? "Find devices" : nativeSelected && animated(effect) ? "Apply effect" : "Apply color", 16, white,
             true, true);
    }
    if (dirty({642, 526, 546, 350})) {
        icon(674, 534, 35, 37, 673, 534);
        text({718, 531, 243, 42}, "Thermals & Fans", 24, white, true);
        text({948, 535, 222, 36}, mode, 16, cyan, false, true);
        for (int i = 0; i < 3; i++) {
            int x = 674 + i * 158;
            bool active = (i == 0 && selected.startsWith("curve ") && activeMode == "curve") ||
                          (i == 1 && selected == "fixed 60" && activeMode == "fixed") ||
                          (i == 2 && selected == "fixed 100" && activeMode == "fixed");
            box({double(x), 584, 151, 43}, active);
            text({double(x), 584, 151, 43}, labels[i], 17,
                 presetButtons[i]->isEnabled() ? white : muted, true, true);
        }
        const QStringList fanNames{"CPU cooler", "Front intake", "Top exhaust"};
        for (int i = 0; i < 3; i++) {
            int y = 670 + i * 65;
            p.save();
            p.translate(695, y);
            p.setPen(QPen(QColor("#27576c"), 2));
            p.setBrush(QColor("#061926"));
            p.drawEllipse(QPoint(), 21, 21);
            p.rotate(angle[i]);
            p.setPen(Qt::NoPen);
            p.setBrush(rpm[i].value > 0 ? QColor("#b3eaff") : muted);
            QPainterPath blade;
            blade.moveTo(0, -3);
            blade.cubicTo(-10, -9, -2, -20, 6, -14);
            blade.quadTo(0, -12, 3, -4);
            blade.closeSubpath();
            for (int j = 0; j < 5; j++) {
                p.drawPath(blade);
                p.rotate(72);
            }
            p.drawEllipse(QPoint(), 3, 3);
            p.restore();
            text({730, y - 24., 151, 24}, fanNames[i], 17, white, true);
            text({730, y + 1., 155, 23},
                 rpm[i].value < 0 ? "— RPM" : QLocale().toString(qRound(rpm[i].value)) + " RPM", 16,
                 ice);
            bar({875, y - 5., 223, 11}, pwm[i].shown, cyan);
            text({1105, y - 14., 62, 28}, pct(pwm[i].value), 16, ice, false, true);
        }
        line(673, 833, 1157, 833);
        text({660, 837, 510, 31}, !connected ? "Aurora driver unavailable" : serviceMessage, 15,
             muted, false, true);
    }
    if (!dirty({1206, 526, 453, 350}) && !dirty({0, 877, 1671, 64}))
        return;
    icon(1227, 536, 40, 35, 1228, 535);
    text({1277, 530, 350, 44}, "System Tools", 24, white, true);
    const QStringList tools{"System information", "Storage & sensors", "Cooling history",
                            "Chassis fan settings"};
    const QRect toolIcons[] = {
        {1256, 597, 40, 33}, {1256, 662, 40, 33}, {1256, 725, 41, 38}, {1256, 789, 40, 38}};
    for (int i = 0; i < 4; i++) {
        int y = 589 + i * 64;
        box({1231, double(y), 403, 51});
        sprite(toolIcons[i], {1251, y + 9, 36, 33});
        text({1304, double(y), 292, 51}, tools[i], 18);
        text({1593, double(y) - 2, 36, 51}, "›", 31, ice, false, true);
    }
    sprite({0, 877, 1671, 64}, {0, 877, 1671, 64});
}
