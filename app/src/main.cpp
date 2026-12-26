#include "desktop.h"
#include "updater.h"
#include "dashboard.h"
#include "fanpanel.h"
#include "vrtemperature.h"
#include <QApplication>
#include <QChart>
#include <QChartView>
#include <QColor>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHash>
#include <QHeaderView>
#include <QLabel>
#include <QLineSeries>
#include <QMainWindow>
#include <QPainter>
#include <QProcess>
#include <QProgressBar>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSet>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QValueAxis>

QString readValue(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(file.readAll()).trimmed();
}

QString runCommand(const QString &program, const QStringList &args)
{
    QProcess process;
    process.start(program, args);

    if (!process.waitForFinished(2000)) {
        process.kill();
        process.waitForFinished();
        return {};
    }

    return QString::fromUtf8(process.readAllStandardOutput()).trimmed();
}

QString resolveDeviceName(const QString &base, const QString &driver)
{
    static QHash<QString, QString> cache;

    QString key = QFileInfo(base).canonicalFilePath();

    if (cache.contains(key))
        return cache.value(key);

    QString result = driver;

    if (driver == "coretemp" || driver == "k10temp") {
        QString cpu = readValue("/proc/cpuinfo");

        QRegularExpression re("model name\\s*:\\s*([^\\n]+)");

        auto match = re.match(cpu);

        if (match.hasMatch()) {
            result = match.captured(1).trimmed();
            result.remove("(R)");
            result.remove("(TM)");
            result = result.simplified();
        }
    }

    else if (driver == "drivetemp") {

        QString path = QFileInfo(base + "/device").canonicalFilePath();

        QDir block(path + "/block");

        auto disks = block.entryList(QDir::Dirs | QDir::NoDotAndDotDot);

        if (!disks.isEmpty()) {

            QString disk = disks.first();

            QString model = runCommand("lsblk", {"-d", "-n", "-o", "MODEL", "/dev/" + disk});

            if (!model.isEmpty())
                result = model.simplified();
        }
    } else if (driver == "nvme") {
        QString path = QFileInfo(base + "/device").canonicalFilePath();

        QRegularExpression re("/(nvme[0-9]+)(?:/|$)");

        auto match = re.match(path);

        if (match.hasMatch()) {
            QString model = readValue("/sys/class/nvme/" + match.captured(1) + "/model");

            if (!model.isEmpty())
                result = model;
        }
    } else if (driver == "nvidia") {
        QString gpu = runCommand("nvidia-smi", {"--query-gpu=name", "--format=csv,noheader"});

        if (!gpu.isEmpty() && !gpu.contains('\n'))
            result = gpu;
    } else if (driver.startsWith("iwlwifi")) {
        QString path = QFileInfo(base + "/device").canonicalFilePath();

        QRegularExpression re("([0-9a-fA-F]{4}:[0-9a-fA-F]{2}:"
                              "[0-9a-fA-F]{2}\\.[0-7])");

        auto matches = re.globalMatch(path);
        QString pci;

        while (matches.hasNext())
            pci = matches.next().captured(1);

        if (!pci.isEmpty()) {
            QString info = runCommand("lspci", {"-s", pci});

            int pos = info.indexOf(": ");

            if (pos >= 0)
                result = info.mid(pos + 2).trimmed();
        }
    } else if (driver == "acpitz") {
        result = "ACPI Thermal Zone";
    } else if (driver == "aurora_r6") {
        result = "Alienware Aurora R6 Cooling Controller";
    }

    if (!key.isEmpty())
        cache.insert(key, result);

    return result;
}

QString findDriver()
{
    QDir dir("/sys/class/hwmon");
    for (const auto &entry : dir.entryList({"hwmon*"}, QDir::Dirs)) {
        QString path = dir.filePath(entry);
        if (readValue(path + "/name") == "aurora_r6")
            return path;
    }
    return {};
}

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    app.setApplicationVersion(AURORA_VERSION);
    app.setDesktopFileName("remade-for-linux");
    app.setWindowIcon(QIcon(":/resources/alien-head.png"));

    app.setStyle("Fusion");
    app.setStyleSheet(readValue(":/resources/neon.qss"));
    app.setApplicationDisplayName("Alienware Command Center");
    DesktopWindow window(app.arguments().contains("--snapshot"));
    const bool hidden = window.startHidden();
    std::unique_ptr<QSplashScreen> splash;
    if (!hidden && !app.arguments().contains("--snapshot")) {
        QPixmap logo(548, 188);
        logo.fill(QColor("#020d15"));
        QPainter paint(&logo);
        paint.setPen(QPen(QColor("#1689af"), 2));
        paint.drawRect(logo.rect().adjusted(1, 1, -2, -2));
        paint.drawPixmap(QRect(28, 26, 296, 60), QPixmap(":/resources/aurora.png"),
                         QRect(106, 13, 312, 63));
        paint.setPen(QColor("#3ce4ff"));
        paint.setFont(QFont("Segoe UI", 21, QFont::DemiBold));
        paint.drawText(30, 125, "Remade for Linux");
        paint.setPen(QColor("#e1f6ff"));
        paint.setFont(QFont("Segoe UI", 13));
        paint.drawText(31, 158, "Built for the Community");
        paint.drawPixmap(QRect(403, 14, 117, 160), QPixmap(":/resources/aurora.png"),
                         QRect(29, 145, 259, 355));
        paint.end();
        splash = std::make_unique<QSplashScreen>(logo);
        splash->show();
        app.processEvents();
    }
    window.setWindowTitle(app.applicationDisplayName());
    auto *pages = new QStackedWidget;
    auto *home = new Dashboard;
    home->openSettings = [&window] { window.settingsDialog(); };
    if (!app.arguments().contains("--snapshot")) {
        auto *updates = new Updater(&window);
        home->checkUpdates = [updates] { updates->check(true); };
    }
    window.setCentralWidget(home);
    auto available = app.primaryScreen()->availableGeometry().size();
    // Match the reference's content area, leaving room for window decorations.
    const QSize preferred(1494, 842);
    window.resize(preferred.scaled(preferred.boundedTo(available - QSize(16, 40)),
                                   Qt::KeepAspectRatio));

    auto *central = new QWidget;
    auto *layout = new QVBoxLayout(central);
    layout->setContentsMargins(2, 2, 2, 2);
    layout->setSpacing(14);
    auto *escape = new QShortcut(QKeySequence(Qt::Key_Escape), &window);
    QObject::connect(escape, &QShortcut::activated, home, [home] { home->navigate(0); });
    auto *status = new QLabel;
    auto *thermal = new QWidget;
    thermal->setObjectName("thermalPage");
    auto *thermalLayout = new QVBoxLayout(thermal);
    thermalLayout->setContentsMargins(2, 2, 2, 2);
    thermalLayout->setSpacing(9);
    auto *fanPanel = new FanPanel;
    home->preset = [fanPanel](int index) { fanPanel->preset(index); };
    fanPanel->changed = [home](QString cmd, QString message, bool available) {
        home->serviceStatus(cmd, message, available);
    };
    auto *grid = new QGridLayout;
    grid->setSpacing(12);
    for (int i = 0; i < 5; i++)
        grid->setColumnStretch(i, 1);

    QLabel *rpm[3];
    QLabel *duty[3];
    QProgressBar *bars[3];
    QLabel *temps[2];

    QString names[] = {"CPU COOLER", "FRONT INTAKE", "TOP EXHAUST"};

    for (int i = 0; i < 3; ++i) {
        auto *card = new QFrame;
        card->setObjectName("card");
        auto *box = new QVBoxLayout(card);
        box->setContentsMargins(14, 9, 14, 9);
        box->setSpacing(3);

        auto *fanHeading = new QHBoxLayout;
        fanHeading->addWidget(new QLabel(names[i]));
        box->addLayout(fanHeading);

        rpm[i] = new QLabel("-- RPM");
        rpm[i]->setObjectName("reading");
        box->addWidget(rpm[i]);

        duty[i] = new QLabel("--");
        duty[i]->setObjectName("live");
        fanHeading->addWidget(duty[i], 1, Qt::AlignRight);

        bars[i] = new QProgressBar;
        bars[i]->setRange(0, 100);
        bars[i]->setTextVisible(false);
        box->addWidget(bars[i]);

        grid->addWidget(card, 0, i);
    }

    for (int i = 0; i < 2; ++i) {
        auto *card = new QFrame;
        card->setObjectName("card");
        auto *box = new QVBoxLayout(card);
        box->setContentsMargins(14, 9, 14, 9);
        box->setSpacing(3);

        box->addWidget(new QLabel(i == 0 ? "CPU (FIRMWARE)" : "CASE AMBIENT"));

        temps[i] = new QLabel("-- °C");
        temps[i]->setObjectName("reading");
        box->addWidget(temps[i]);
        grid->addWidget(card, 0, 3 + i);
    }

    auto *gpuCard = new QFrame;
    gpuCard->setObjectName("card");

    auto *gpuLayout = new QVBoxLayout(gpuCard);

    gpuLayout->addWidget(new QLabel("GPU TEMPERATURE"));

    auto *gpuName = new QLabel("Detecting NVIDIA GPU...");
    gpuLayout->addWidget(gpuName);

    auto *gpuTemp = new QLabel("-- °C");
    gpuTemp->setObjectName("reading");
    gpuLayout->addWidget(gpuTemp);

    auto *gpuDetails = new QLabel("Waiting for telemetry...");
    gpuDetails->setWordWrap(true);
    gpuLayout->addWidget(gpuDetails);

    auto *gpuProcess = new QProcess(&window);

    QObject::connect(
        gpuProcess, &QProcess::finished, &window, [=](int code, QProcess::ExitStatus status) {
            QString output = QString::fromUtf8(gpuProcess->readAllStandardOutput()).trimmed();

            QStringList fields = output.section('\n', 0, 0).split(',');

            if (code != 0 || status != QProcess::NormalExit || fields.size() != 7) {

                home->gpu({});
                gpuTemp->setText("-- °C");
                gpuDetails->setText("Telemetry unavailable");
                return;
            }

            for (auto &field : fields)
                field = field.trimmed();

            home->gpu(fields);
            gpuName->setText(fields[0]);
            gpuTemp->setText(fields[1] + " °C");

            bool usedOk, totalOk;

            double used = fields[4].toDouble(&usedOk);
            double total = fields[5].toDouble(&totalOk);

            QString vram = usedOk && totalOk ? QString("%1 / %2 GiB")
                                                   .arg(used / 1024.0, 0, 'f', 1)
                                                   .arg(total / 1024.0, 0, 'f', 1)
                                             : QString("Unavailable");

            gpuDetails->setText(QString("Utilisation: %1%  |  Fan: %2%  |  "
                                        "VRAM: %3  |  Power: %4 W")
                                    .arg(fields[2], fields[3], vram, fields[6]));

            bool ok;
            double temp = fields[1].toDouble(&ok);

            gpuTemp->setStyleSheet(!ok          ? "color: #E5EAF0;"
                                   : temp >= 90 ? "color: #FF6666;"
                                   : temp >= 80 ? "color: #FFB454;"
                                                : "color: #55C8FF;");
        });

    QObject::connect(gpuProcess, &QProcess::errorOccurred, &window, [=](QProcess::ProcessError) {
        home->gpu({});
        gpuTemp->setText("-- °C");
        gpuDetails->setText("NVIDIA telemetry unavailable");
    });

    auto *gpuTimer = new QTimer(&window);

    auto refreshGPU = [=]() {
        if (gpuProcess->state() != QProcess::NotRunning)
            return;

        gpuProcess->start("nvidia-smi", {"--query-gpu=name,temperature.gpu,"
                                         "utilization.gpu,fan.speed,"
                                         "memory.used,memory.total,power.draw",
                                         "--format=csv,noheader,nounits"});
    };

    QObject::connect(gpuTimer, &QTimer::timeout, &window, refreshGPU);

    gpuTimer->start(2000);
    refreshGPU();

    auto *cpuCard = new QFrame;
    cpuCard->setObjectName("card");

    auto *cpuLayout = new QVBoxLayout(cpuCard);
    cpuLayout->addWidget(new QLabel("CPU TEMPERATURE"));

    auto *cpuReading = new QLabel("-- °C");
    cpuReading->setObjectName("reading");
    cpuLayout->addWidget(cpuReading);

    auto *cpuDetails = new QLabel;
    cpuDetails->setWordWrap(true);
    cpuLayout->addWidget(cpuDetails);

    auto *specs = new QHBoxLayout;
    specs->addWidget(cpuCard, 4);
    specs->addWidget(gpuCard, 4);

    auto *ramCard = new QFrame;
    ramCard->setObjectName("card");

    auto *ramLayout = new QVBoxLayout(ramCard);
    ramLayout->addWidget(new QLabel("RAM TEMPERATURE"));

    auto *ramReading = new QLabel("Unavailable");
    ramReading->setObjectName("reading");
    ramLayout->addWidget(ramReading);
    ramLayout->addWidget(new QLabel("VR TEMPERATURE"));
    auto *vrReading = new QLabel("Unavailable");
    vrReading->setObjectName("reading");
    ramLayout->addWidget(vrReading);

    specs->addWidget(ramCard, 3);
    for (auto *card : {cpuCard, gpuCard, ramCard})
        card->layout()->setContentsMargins(20, 18, 20, 18);
    layout->addLayout(specs);

    auto *drives = new QFrame;
    drives->setObjectName("card");
    auto *driveLayout = new QVBoxLayout(drives);
    driveLayout->setContentsMargins(18, 14, 18, 18);
    auto *driveHeader = new QHBoxLayout;
    auto *sensorTitle = new QLabel("Storage sensors");
    sensorTitle->setObjectName("section");
    driveHeader->addWidget(sensorTitle, 1);
    driveHeader->addWidget(status);
    driveLayout->addLayout(driveHeader);
    layout->addWidget(drives, 1);
    auto *table = new QTableWidget;
    table->setColumnCount(3);
    table->setHorizontalHeaderLabels({"Device", "Primary Sensor", "Additional Sensors"});
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table->verticalHeader()->hide();
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setMinimumHeight(220);
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    table->setAlternatingRowColors(true);
    table->setShowGrid(false);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    driveLayout->addWidget(table);
    thermalLayout->addLayout(grid);
    auto *columns = new QHBoxLayout;
    columns->setSpacing(14);
    columns->addWidget(fanPanel, 5);
    auto *history = new QFrame;
    history->setObjectName("card");
    auto *historyLayout = new QVBoxLayout(history);
    historyLayout->setContentsMargins(16, 14, 16, 14);
    auto *historyTitle = new QHBoxLayout;
    auto *chartTitle = new QLabel("Cooling history");
    chartTitle->setObjectName("section");
    historyTitle->addWidget(chartTitle, 1);
    historyTitle->addWidget(new QLabel("Last 120 s   "));
    auto *quick = new QPushButton("Fan presets  ▾");
    QObject::connect(quick, &QPushButton::clicked, fanPanel, [fanPanel] {
        QMenu menu(fanPanel);
        const QStringList labels{"Adaptive Auto", "50% Duty", "Max Speed"};
        for (int i = 0; i < 3; i++)
            menu.addAction(labels[i], fanPanel, [fanPanel, i] { fanPanel->preset(i); });
        menu.exec(QCursor::pos());
    });
    historyTitle->addWidget(quick);
    historyLayout->addLayout(historyTitle);
    columns->addWidget(history, 7);
    thermalLayout->addLayout(columns, 1);

    auto *chart = new QChart;
    chart->setMargins(QMargins(0, 0, 0, 0));
    chart->setTheme(QChart::ChartThemeDark);
    chart->setBackgroundVisible(false);
    chart->legend()->setAlignment(Qt::AlignBottom);
    chart->legend()->setLabelColor(QColor("#bfe9fa"));

    QLineSeries *series[3];

    QColor colors[] = {QColor("#55C8FF"), QColor("#56D69A"), QColor("#FFB454")};

    auto *axisX = new QValueAxis;
    axisX->setRange(0, 120);
    axisX->setTitleText("Seconds");

    auto *axisY = new QValueAxis;
    axisY->setRange(0, 6000);
    axisY->setTitleText("RPM");

    chart->addAxis(axisX, Qt::AlignBottom);
    chart->addAxis(axisY, Qt::AlignLeft);

    for (int i = 0; i < 3; ++i) {
        series[i] = new QLineSeries;
        series[i]->setName(names[i]);
        series[i]->setPen(QPen(colors[i], 2.5));
        chart->addSeries(series[i]);
        series[i]->attachAxis(axisX);
        series[i]->attachAxis(axisY);
    }

    for (auto *axis : {axisX, axisY}) {
        axis->setGridLineColor(QColor("#164051"));
        axis->setLabelsColor(QColor("#a3c5db"));
        axis->setLinePenColor(QColor("#19607c"));
        axis->setTitleBrush(QColor("#acdbea"));
        axis->setLabelFormat("%.0f");
    }
    auto *chartView = new QChartView(chart);
    chartView->setRenderHint(QPainter::Antialiasing);
    chartView->setMinimumHeight(202);
    chartView->setBackgroundBrush(Qt::transparent);
    chartView->setStyleSheet("background:transparent; border:0;");
    historyLayout->addWidget(chartView, 1);
    int elapsed = 0;
    auto wrap = [&](QWidget *child) {
        auto *scroll = new QScrollArea;
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidget(child);
        pages->addWidget(scroll);
    };
    wrap(thermal);
    wrap(central);
    home->setPages(pages);
    home->details = [=](bool cooling) { home->navigate(cooling ? 2 : 4); };
    home->openControl = [=](int choice) {
        fanPanel->select(choice);
        home->navigate(2);
    };
    auto refresh = [&]() {
        table->setUpdatesEnabled(false);
        table->setRowCount(0);
        double nvmeMaximum = 0;
        table->setWordWrap(true);

        QDir hwmon("/sys/class/hwmon");
        QSet<QString> seen;
        cpuReading->setText("-- °C");
        cpuDetails->clear();
        ramReading->setText("Unavailable");

        const auto vr = VrTemperature::scan();
        vrReading->setText(vr.hottest ? QString("%1 °C").arg(*vr.hottest / 1000., 0, 'f', 1)
                                      : QString("Unavailable"));
        vrReading->setToolTip(vr.hottest ? "Highest labelled voltage regulator temperature\n" +
                                               vr.sources.join("\n")
                                         : "No readable voltage regulator temperature reported by Linux.");
        QStringList ramReadings;

        QString rootSource = runCommand("findmnt", {"-n", "-o", "SOURCE", "/"});

        rootSource = rootSource.section('[', 0, 0);

        QString rootDisk = runCommand("lsblk", {"-ndo", "PKNAME", rootSource});

        if (rootDisk.isEmpty())
            rootDisk = QFileInfo(rootSource).fileName();

        for (const auto &entry : hwmon.entryList({"hwmon*"}, QDir::Dirs)) {

            QString base = hwmon.filePath(entry);
            QString device = readValue(base + "/name");

            if (device == "aurora_r6" || device.startsWith("iwlwifi"))
                continue;

            QString hardwarePath = QFileInfo(base).canonicalFilePath();

            if (hardwarePath.contains(QRegularExpression("/usb[0-9]+/")))
                continue;

            QString identity = QFileInfo(base).canonicalFilePath();

            if (identity.isEmpty())
                identity = base;

            if (seen.contains(identity))
                continue;

            seen.insert(identity);

            QStringList readings;
            QSet<QString> sensorKeys;

            int severity = 0;

            QDir sensors(base);

            for (const auto &file : sensors.entryList({"temp*_input"}, QDir::Files)) {

                bool ok;
                double temp = readValue(base + "/" + file).toDouble(&ok);

                if (!ok)
                    continue;

                temp /= 1000.0;
                if (device == "nvme") {
                    if (!(temp > 0 && temp <= 150))
                        continue;
                    nvmeMaximum = qMax(nvmeMaximum, temp);
                }

                QString prefix = file;
                prefix.chop(6);

                QString label = readValue(base + "/" + prefix + "_label");

                if (label.isEmpty())
                    label = prefix;

                if (sensorKeys.contains(label))
                    label += " (" + prefix + ")";

                sensorKeys.insert(label);

                QString reading = QString("%1: %2 °C").arg(label).arg(temp, 0, 'f', 1);

                if (label == "Composite" || label.startsWith("Package"))
                    readings.prepend(reading);
                else
                    readings.append(reading);

                bool limitOk;
                double limit = readValue(base + "/" + prefix + "_crit").toDouble(&limitOk) / 1000.0;

                if (limitOk && limit > 0) {
                    if (temp >= limit)
                        severity = 2;
                    else if (temp >= limit - 10)
                        severity = qMax(severity, 1);
                }
            }

            if (readings.isEmpty() && device == "nvme")
                readings.append("Unavailable");
            if (readings.isEmpty())
                continue;

            if (device == "coretemp" || device == "k10temp") {

                cpuReading->setText(readings.first().section(": ", -1));

                cpuDetails->setText(resolveDeviceName(base, device) + "\n" +
                                    readings.mid(1).join("  |  "));

                continue;
            }

            if (device == "jc42" || device == "spd5118" || device == "ts5111") {

                ramReadings.append(readings);
                ramReading->setText(ramReadings.join("  |  "));

                continue;
            }

            if (device != "nvme" && device != "drivetemp")
                continue;

            QString devicePath = QFileInfo(base + "/device").canonicalFilePath();

            QString diskName;

            QRegularExpression nvmePattern("/(nvme[0-9]+)(?:/|$)");

            auto nvmeMatch = nvmePattern.match(devicePath);

            if (nvmeMatch.hasMatch()) {
                diskName = nvmeMatch.captured(1);
                readings.append(readValue("/sys/class/nvme/" + diskName + "/address"));
                for (const auto &field : {QString("max"), QString("crit")}) {
                    bool ok;
                    double limit = readValue(base + "/temp1_" + field).toDouble(&ok) / 1000.;
                    if (ok && limit > 0)
                        readings.append(QString("%1 %2 °C").arg(field).arg(limit, 0, 'f', 1));
                }
            } else {
                QDir block(devicePath + "/block");

                auto disks = block.entryList(QDir::Dirs | QDir::NoDotAndDotDot);

                if (!disks.isEmpty())
                    diskName = disks.first();
            }

            if (device == "drivetemp") {

                if (diskName.isEmpty())
                    continue;

                QString transport =
                    runCommand("lsblk", {"-d", "-n", "-o", "TRAN", "/dev/" + diskName});

                if (transport != "sata" && transport != "ata")
                    continue;
            }

            bool systemDrive =
                !diskName.isEmpty() &&
                (rootDisk == diskName || (device == "nvme" && rootDisk.startsWith(diskName + "n")));

            int row = systemDrive ? 0 : table->rowCount();

            table->insertRow(row);

            table->setItem(
                row, 0,
                new QTableWidgetItem((systemDrive ? QString("System Drive — ") : QString()) +
                                     resolveDeviceName(base, device)));

            auto *primary = new QTableWidgetItem(readings.takeFirst());

            auto *additional =
                new QTableWidgetItem(readings.isEmpty() ? QString("—") : readings.join("  |  "));

            QColor color = severity == 2   ? QColor("#FF6666")
                           : severity == 1 ? QColor("#FFB454")
                                           : QColor("#E5EAF0");

            primary->setForeground(color);
            additional->setForeground(color);

            table->setItem(row, 1, primary);
            table->setItem(row, 2, additional);
        }

        int summary = table->rowCount();
        table->insertRow(summary);
        table->setItem(summary, 0, new QTableWidgetItem("NVMe Maximum Temperature"));
        table->setItem(summary, 1, new QTableWidgetItem(
            nvmeMaximum > 0 ? QString("%1 °C").arg(nvmeMaximum, 0, 'f', 1) : "Unavailable"));
        table->resizeRowsToContents();
        table->setUpdatesEnabled(true);

        elapsed += 2;
        double peak = 6000;

        QString path = findDriver();
        home->sample(path);
        fanPanel->sample(home->controlDevice(), path);

        status->setText(path.isEmpty() ? "Driver: Disconnected" : "Driver: Connected");

        status->setStyleSheet(path.isEmpty() ? "color: #FF6666;" : "color: #56D69A;");

        for (int i = 0; i < 3; ++i) {
            QString n = QString::number(i + 1);
            QString speed, pwm;

            if (!path.isEmpty()) {
                speed = readValue(path + "/fan" + n + "_input");
                pwm = readValue(path + "/pwm" + n);
            }

            bool speedOk, pwmOk;
            int speedValue = speed.toInt(&speedOk);
            int pwmValue = pwm.toInt(&pwmOk);
            int percent = qBound(0, qRound(pwmValue * 100.0 / 255.0), 100);

            rpm[i]->setText(speedOk ? QString("%1 RPM").arg(speedValue) : "-- RPM");

            duty[i]->setText(pwmOk ? QString("%1%").arg(percent) : "--");

            if (pwmOk) {
                auto *animation = bars[i]->findChild<QPropertyAnimation *>();
                if (!animation) {
                    animation = new QPropertyAnimation(bars[i], "value", bars[i]);
                    animation->setDuration(260);
                    animation->setEasingCurve(QEasingCurve::OutCubic);
                }
                if (bars[i]->value() < 0)
                    bars[i]->setValue(percent);
                else if (bars[i]->value() != percent) {
                    animation->stop();
                    animation->setStartValue(bars[i]->value());
                    animation->setEndValue(percent);
                    animation->start();
                }
            } else
                bars[i]->reset();

            if (speedOk)
                series[i]->append(elapsed, speedValue);

            while (series[i]->count() && series[i]->at(0).x() < elapsed - 120)
                series[i]->remove(0);

            for (const auto &point : series[i]->points())
                peak = qMax(peak, point.y() * 1.1);
        }

        axisX->setRange(qMax(0, elapsed - 120), qMax(120, elapsed));
        axisY->setRange(0, peak);

        for (int i = 0; i < 2; ++i) {
            QString value;
            if (!path.isEmpty())
                value = readValue(path + QString("/temp%1_input").arg(i + 1));

            bool ok;
            double temperature = value.toDouble(&ok);

            temps[i]->setText(ok ? QString("%1 °C").arg(temperature / 1000.0, 0, 'f', 1) : "-- °C");
        }
    };

    QTimer timer;
    QObject::connect(&timer, &QTimer::timeout, refresh);
    timer.start(2000);

    refresh();
    if (app.arguments().contains("--snapshot"))
        window.resize(app.arguments().contains("--compact") ? QSize(1050, 600) : QSize(1510, 850));
    if (!hidden)
        window.show();
    if (splash) {
        splash->finish(&window);
        splash.reset();
    }
    if (app.arguments().contains("--snapshot")) {
        QTimer::singleShot(3500, &window, [&] {
            window.grab().save("dashboard-preview.png");
            home->openControl(1);
            QTimer::singleShot(500, &window, [&] {
                window.grab().save("sensors-preview.png");
                fanPanel->select(3);
                QTimer::singleShot(200, &window, [&] {
                    window.grab().save("curve-preview.png");
                    home->details(false);
                    QTimer::singleShot(200, &window, [&] {
                        window.grab().save("system-preview.png");
                        app.quit();
                    });
                });
            });
        });
    }

    return app.exec();
}
