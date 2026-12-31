#include "fanpanel.h"
#include <QLocalSocket>
QString readValue(const QString &);

namespace
{
// Plots the requested step thresholds, never synthesized sensor samples.
class Preview : public QWidget
{
  public:
    QSpinBox *points[5][3]{};
    int fan = 0, drag = -1;
    QRectF graph() const { return {43, 13, double(width()-64), double(height()-36)}; }
    QPointF node(int i, int j) const {
        const auto r = graph();
        const int levels[] = {60,75,100};
        return {r.left() + r.width() * (points[i][j]->value()-15)/65.,
                r.bottom()-r.height()*(levels[j]-45)/55.};
    }
    void mousePressEvent(QMouseEvent *e) override {
        if (e->button()!=Qt::LeftButton) return;
        double nearest=13;
        for (int i=fan*2; i<qMin(5,fan*2+2); ++i)
            for (int j=0;j<3;++j) {
                double d=QLineF(e->position(),node(i,j)).length();
                if (d<nearest) { drag=i*3+j; nearest=d; }
            }
        if (drag>=0) setCursor(Qt::ClosedHandCursor);
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if (drag<0) return;
        auto row=points[drag/3];
        int j=drag%3;
        int low=j ? row[j-1]->value()+2 : row[j]->minimum();
        int high=j<2 ? row[j+1]->value()-2 : row[j]->maximum();
        if (low>high) return;
        row[j]->setValue(qBound(low, qRound(15+65*(e->position().x()-graph().left())/graph().width()),high));
        QToolTip::showText(e->globalPosition().toPoint(),row[j]->text(),this);
    }
    void mouseReleaseEvent(QMouseEvent *) override {
        drag=-1;
        setCursor(Qt::OpenHandCursor);
        QToolTip::hideText();
    }
    Preview()
    {
        setObjectName("curvePlot");
        setCursor(Qt::OpenHandCursor);
        setMinimumHeight(105);
        setMaximumHeight(152);
    }
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        auto r = graph();
        QFont font("Segoe UI");
        font.setPixelSize(11);
        p.setFont(font);
        auto x = [&](int t) { return r.left() + r.width() * (t - 15) / 65.; };
        auto y = [&](int duty) { return r.bottom() - r.height() * (duty - 45) / 55.; };
        for (int step : {45, 60, 75, 100}) {
            p.setPen(QColor("#164054"));
            p.drawLine(QPointF(r.left(), y(step)), QPointF(r.right(), y(step)));
            p.setPen(QColor("#9dbcd0"));
            p.drawText(QRectF(0, y(step) - 7, 38, 14), Qt::AlignCenter, QString::number(step) + "%");
        }
        for (int t = 15; t <= 75; t += 10)
            p.drawText(QRectF(x(t) - 19, r.bottom() + 5, 38, 16), Qt::AlignCenter,
                       QString::number(t) + "°");
        const int levels[] = {60, 75, 100};
        for (int k = fan*2; k < qMin(5,fan*2+2); k++) {
            QColor color(k == 4 ? "#c593ff" : k%2 ? "#6ae896" : "#38dfff");
            QPainterPath path;
            double last = y(45);
            path.moveTo(r.left(), last);
            for (int j = 0; j < 3; j++) {
                double px = x(points[k][j]->value());
                path.lineTo(px, last);
                last = y(levels[j]);
                path.lineTo(px, last);
            }
            path.lineTo(r.right(), last);
            p.setPen(QPen(color, 2));
            p.setBrush(Qt::NoBrush);
            p.drawPath(path);
            p.setBrush(QColor("#041722"));
            for (int j=0;j<3;++j) p.drawEllipse(node(k,j),5.,5.);
        }
    }
};
const QStringList names{"Auto", "Manual", "Fixed", "Curve"};
QLabel *note(QString text)
{
    auto *l = new QLabel(text);
    l->setWordWrap(true);
    l->setObjectName("note");
    return l;
}
} // namespace
FanPanel::FanPanel()
{
    setObjectName("card");
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 10, 16, 10);
    layout->setSpacing(5);
    auto *title = new QHBoxLayout;
    auto *heading = new QLabel("Fan control");
    heading->setObjectName("section");
    title->addWidget(heading);
    status = new QLabel;
    status->setObjectName("live");
    title->addWidget(status, 1, Qt::AlignRight);
    layout->addLayout(title);
    auto *switches = new QHBoxLayout;
    modes = new QButtonGroup(this);
    for (int i = 0; i < 4; i++) {
        auto *b = new QPushButton(names[i]);
        b->setCheckable(true);
        b->setCursor(Qt::PointingHandCursor);
        b->setAccessibleName(names[i] + " fan mode");
        modes->addButton(b, i);
        switches->addWidget(b, 1);
    }
    layout->addLayout(switches);
    editor = new QStackedWidget;
    layout->addWidget(editor, 1);
    auto *automaticPage = new QWidget;
    auto *autoLayout = new QVBoxLayout(automaticPage);
    autoLayout->addWidget(note(
        "Adaptive Auto uses a 45% baseline when cool and ramps up as temperatures rise."));

    auto *targetRow = new QHBoxLayout;
    targetRow->addWidget(new QLabel("Temperature target"));

    targetSlider = new QSlider(Qt::Horizontal);
    targetSlider->setRange(38, 60);
    targetSlider->setValue(45);
    targetSlider->setAccessibleName("CPU temperature target");

    targetBox = new QSpinBox;
    targetBox->setRange(38, 60);
    targetBox->setValue(45);
    targetBox->setSuffix("°C");

    connect(targetSlider, &QSlider::valueChanged,
            targetBox, &QSpinBox::setValue);
    connect(targetBox, &QSpinBox::valueChanged,
            targetSlider, &QSlider::setValue);

    targetRow->addWidget(targetSlider, 1);
    targetRow->addWidget(targetBox);
    autoLayout->addLayout(targetRow);

    auto *targets = new QHBoxLayout;

    for (int t : {38, 45, 50}) {
        auto *button = new QPushButton(
            QString::number(t) + "°C");

        connect(button, &QPushButton::clicked,
                this, [this, t] {
                    targetBox->setValue(t);
                });

        targets->addWidget(button, 1);
    }

    autoLayout->addLayout(targets);

    adaptiveStatus = note("Adaptive Auto inactive");
    adaptiveStatus->setTextFormat(Qt::PlainText);
    autoLayout->addWidget(adaptiveStatus);

    autoLayout->addWidget(note(
        "Case, storage and system temperatures can raise fan speeds. "
        "CPU cooler remains firmware controlled."));
    autoLayout->addStretch();

    editor->addWidget(automaticPage);
    for (int page = 1; page <= 2; page++) {
        auto *w = new QWidget;
        auto *form = new QVBoxLayout(w);
        form->addWidget(note(page == 1 ? "Choose the duty for each chassis fan."
                                       : "Hold both chassis fans at one duty."));
        for (int j = page == 1 ? 0 : 2; j < (page == 1 ? 2 : 3); j++) {
            auto *row = new QHBoxLayout;
            QString label = QStringList{"Front intake", "Top exhaust", "Both fans"}[j];
            auto *caption = new QLabel(label);
            caption->setMinimumWidth(88);
            row->addWidget(caption);
            auto *slider = new QSlider(Qt::Horizontal);
            slider->setAccessibleName(label + " speed");
            slider->setRange(0, 4);
            slider->setValue(1);
            slider->setPageStep(1);
            row->addWidget(slider, 1);
            duty[j] = new QComboBox;
            duty[j]->setAccessibleName(label + " duty");
            for (int n : {45, 50, 60, 75, 100})
                duty[j]->addItem(QString::number(n) + "%", n);
            duty[j]->setCurrentIndex(1);
            duty[j]->setMinimumWidth(87);
            connect(slider, &QSlider::valueChanged, duty[j], &QComboBox::setCurrentIndex);
            connect(duty[j], &QComboBox::currentIndexChanged, slider, &QSlider::setValue);
            row->addWidget(duty[j]);
            form->addLayout(row);
        }
        form->addWidget(note("At 68°C CPU or 46°C case temperature the driver requests 100% duty."));
        editor->addWidget(w);
    }
    auto *curve = new QWidget;
    auto *grid = new QGridLayout(curve);
    grid->setContentsMargins(4, 2, 4, 2);
    grid->setVerticalSpacing(3);
    auto *plot = new Preview;
    auto *fan = new QComboBox;
    fan->setAccessibleName("Curve fan");
    fan->addItems({"Front  ▾", "Top  ▾", "GPU  ▾"});
    auto *slot = new QComboBox;
    slot->setAccessibleName("Curve preset");
    slot->addItems({"Preset 1", "Preset 2", "Preset 3"});
    auto *save = new QPushButton("Save");
    auto *load = new QPushButton("Load");
    auto *bar = new QHBoxLayout;
    bar->setSpacing(6);
    for (QWidget *w : QList<QWidget*>{fan,slot,save,load}) bar->addWidget(w,1);
    grid->addLayout(bar,0,0,1,4);
    auto key = [slot]{return QString("curves/slot%1").arg(slot->currentIndex()+1);};
    connect(save,&QPushButton::clicked,this,[this,key,slot]{
        auto data = curveConfig(true);
        if (data.isEmpty()) {feedback->setText("Check threshold spacing on all fans.");return;}
        QSettings settings("AuroraR6","FanCurves");
        settings.setValue(key(), data + (gpuEnabled->isChecked() ? " on" : " off"));
        settings.sync();
        feedback->setText(settings.status()==QSettings::NoError ? slot->currentText()+" saved." : "Could not save preset.");
    });
    connect(load,&QPushButton::clicked,this,[this,key,slot]{
        QSettings settings("AuroraR6","FanCurves");
        bool ok=loadCurve(settings.value(key()).toString(),true);
        feedback->setText(ok ? slot->currentText()+" loaded. Apply Curve to activate." : "Empty or invalid preset.");
    });
    const int defaults[5][3] = {{51,59,68},{38,42,46},{51,59,68},{38,42,46},{55,65,75}};
    const QStringList sensors{"CPU","Case","Top CPU","Top case","GPU"};
    QList<QWidget*> rows[5];
    for (int i=0;i<5;++i) {
        auto *label=new QLabel(i==4 ? "GPU" : (i%2 ? "Case" : "CPU"));
        label->setStyleSheet(QString("color:%1").arg(i==4 ? "#c593ff" : i%2 ? "#6ae896":"#38dfff"));
        grid->addWidget(label,i+2,0);
        rows[i].append(label);
    }
    for (int j = 0; j < 3; j++) {
        grid->addWidget(new QLabel(QStringList{"60%", "75%", "100%"}[j]), 1, j + 1, Qt::AlignCenter);
        for (int i = 0; i < 5; i++) {
            auto *s = threshold[i][j] = new QSpinBox;
            s->setAccessibleName(QString(sensors[i]+" step %1").arg(j + 1));
            s->setRange(i==4 ? 40 : i%2 ? 20 : 30, i==4 ? 75 : i%2 ? 46 : 68);
            s->setValue(defaults[i][j]);
            s->setSuffix("°C");
            s->setAlignment(Qt::AlignCenter);
            s->setButtonSymbols(QAbstractSpinBox::NoButtons);
            plot->points[i][j] = s;
            connect(s, &QSpinBox::valueChanged, plot, [plot] { plot->update(); });
            auto *stepper = new QHBoxLayout;
            stepper->setSpacing(1);
            auto *less = new QPushButton("−");
            auto *more = new QPushButton("+");
            for (auto *arrow : {less, more}) {
                arrow->setObjectName("step");
                arrow->setFixedWidth(21);
                arrow->setAutoRepeat(true);
                arrow->setAccessibleName((arrow == less ? "Decrease " : "Increase ") +
                                         s->accessibleName());
            }
            connect(less, &QPushButton::clicked, s, &QSpinBox::stepDown);
            connect(more, &QPushButton::clicked, s, &QSpinBox::stepUp);
            stepper->addWidget(less);
            stepper->addWidget(s, 1);
            stepper->addWidget(more);
            auto *cell=new QWidget;
            stepper->setContentsMargins(0,0,0,0);
            cell->setLayout(stepper);
            grid->addWidget(cell, i+2, j+1);
            rows[i].append(cell);
        }
    }
    gpuEnabled=new QCheckBox("Use GPU curve");
    gpuEnabled->setEnabled(false);
    gpuStatus=note("GPU unavailable");
    grid->addWidget(gpuEnabled,7,0,1,2);
    grid->addWidget(gpuStatus,7,2,1,2);
    auto showFan=[this,plot,rows](int index){
        for (int i=0;i<5;++i)
            for (auto *w:rows[i]) w->setVisible(i/2==index);
        gpuEnabled->setVisible(index==2);
        gpuStatus->setVisible(index==2);
        plot->fan=index;
        plot->update();
    };
    connect(fan,&QComboBox::currentIndexChanged,this,showFan);
    showFan(0);
    grid->addWidget(plot,8,0,1,4);
    grid->setRowStretch(8,1);
    grid->addWidget(note("Drag nodes horizontally   ·   45% base   ·   2°C cooldown"),9,0,1,4);
    editor->addWidget(curve);
    feedback = note("");
    feedback->setMinimumHeight(18);
    layout->addWidget(feedback);
    auto *buttons = new QHBoxLayout;
    automatic = new QPushButton("Restore Firmware Auto");
    apply = new QPushButton("Apply");
    apply->setObjectName("primary");
    buttons->addWidget(automatic);
    buttons->addWidget(apply, 1);
    layout->addLayout(buttons);
    connect(modes, &QButtonGroup::idClicked, this, &FanPanel::select);
    connect(automatic, &QPushButton::clicked, this, [this] {
        select(0);
        submit("auto");
    });
    connect(apply, &QPushButton::clicked, this, [this] {
        QString config = request();
        if (config.isEmpty()) {
            feedback->setText("Each threshold must be at least 2°C above the previous step.");
            return;
        }
        submit(config);
    });
    feedback->setTextFormat(Qt::PlainText);
    select(0);
    sample({}, {});
}

void FanPanel::select(int mode)
{
    if (mode < 0 || mode > 3)
        return;
    modes->button(mode)->setChecked(true);
    editor->setCurrentIndex(mode);
    apply->setText("Apply " + names[mode]);
    feedback->setText(mode == 0 ? "Choose a temperature target and apply Adaptive Auto."
                                : "The service keeps running when this window closes.");
}
QString FanPanel::request() const
{
    auto v = [this](int n) { return duty[n]->currentData().toInt(); };
    switch (editor->currentIndex()) {
    case 0:
        return QString("adaptive %1").arg(targetBox->value());
    case 1:
        return QString("manual %1 %2").arg(v(0)).arg(v(1));
    case 2:
        return QString("fixed %1").arg(v(2));
    default: return curveConfig();
    }
}

QString FanPanel::curveConfig(bool all) const
{
    bool gpu=all || gpuEnabled->isChecked();
    QStringList fields{"curve"};
    for (int i=0; i<(gpu?5:4); ++i)
        for (int j=0; j<3; ++j) {
            int t=threshold[i][j]->value();
            if (j && t<threshold[i][j-1]->value()+2) return {};
            fields << QString::number(t);
        }
    if (!gpu && fields.mid(1,6)==fields.mid(7,6)) fields=fields.mid(0,7);
    return fields.join(' ');
}

bool FanPanel::loadCurve(QString data, bool preset)
{
    auto fields=data.split(' ');
    if (fields.takeFirst()!="curve") return false;
    bool gpu=fields.size()==15;
    if (preset) {
        if (fields.size()!=16 || (fields.last()!="on" && fields.last()!="off")) return false;
        gpu=fields.takeLast()=="on";
    }
    if (fields.size()==6) fields+=fields.mid(0,6);
    if (fields.size()==12) fields<< "55" << "65" << "75";
    if (fields.size()!=15) return false;
    for (int i=0;i<15;++i) {
        auto *box=threshold[i/3][i%3];
        int t=fields[i].toInt();
        if (t<box->minimum() || t>box->maximum() || (i%3 && t<fields[i-1].toInt()+2)) return false;
    }
    for (int i=0;i<15;++i) threshold[i/3][i%3]->setValue(fields[i].toInt());
    gpuEnabled->setChecked(gpu);
    if (gpu) gpuEnabled->setEnabled(true);
    return true;
}
void FanPanel::sample(const QString &device, const QString &hwmon)
{
    hardware = !device.isEmpty() && !hwmon.isEmpty();
    if (!hardware) {
        gpuStatus->setText("GPU unavailable");
        gpuEnabled->setEnabled(gpuEnabled->isChecked());
        online = false;
        status->setText("Monitor only");
        message = "Aurora chassis control unavailable.";
        feedback->setText(message);
        availability();
    } else if (!busy)
        submit("status");
}

void FanPanel::availability()
{
    const bool ready = online && hardware && expected.isEmpty();
    apply->setEnabled(ready);
    automatic->setEnabled(ready && selected != "auto");
    if (changed)
        changed(online ? selected : QString(), message, ready);
}

void FanPanel::preset(int index)
{
    if (index < 0 || index > 2 || !online || !hardware || !expected.isEmpty())
        return;
    select(index == 0 ? 0 : 2);
    if (index)
        duty[2]->setCurrentIndex(duty[2]->findData(index == 1 ? presetDuty : 100));
    QString config = request();
    if (config.isEmpty()) {
        message = "Invalid threshold spacing. Edit the curve in Thermals.";
        feedback->setText(message);
        availability();
        return;
    }
    submit(config);
}

void FanPanel::submit(QString config)
{
    bool writing = config != "status";
    if (writing && config.count(' ')==15 && gpuStatus->text()=="GPU unavailable") {
        message = "GPU unavailable. Uncheck Use GPU curve in Thermals.";
        feedback->setText(message);
        availability();
        return;
    }
    if (!hardware || (writing && !online) || !expected.isEmpty())
        return;
    if (busy) {
        if (writing)
            queued = config;
        return;
    }
    busy = true;
    if (writing) {
        expected = config;
        message = "Checking controller readback and fan rotation…";
        feedback->setText(message);
        availability();
    }
    auto *socket = new QLocalSocket(this);
    auto finish = [this, socket, writing](QJsonObject result) {
        if (socket->property("handled").toBool())
            return;
        socket->setProperty("handled", true);
        socket->abort();
        socket->deleteLater();
        busy = false;
        receive(result, writing);
    };
    connect(socket, &QLocalSocket::connected, this,
            [socket, config] { socket->write(config.toLatin1() + "\n"); });
    connect(socket, &QLocalSocket::readyRead, this, [socket, finish] {
        if (socket->canReadLine())
            finish(QJsonDocument::fromJson(socket->readLine()).object());
    });
    connect(socket, &QLocalSocket::errorOccurred, this,
            [finish](QLocalSocket::LocalSocketError) { finish({}); });
    QTimer::singleShot(18000, socket, [finish] { finish({}); });
#ifdef AURORA_TEST_DASHBOARD
    socket->connectToServer(qEnvironmentVariable("OUTPUT") + "/test.sock");
#else
    socket->connectToServer("/run/aurora-r6.sock");
#endif
}

void FanPanel::receive(QJsonObject result, bool writing)
{
    auto cmd = result.value("mode").toString();
    auto live = result.value("effective").toString();
    auto config = result.value("curve").toString();
    auto gpu=result.value("gpu").toString("GPU unavailable");
    gpuStatus->setText(gpu);
    gpuEnabled->setEnabled(gpu!="GPU unavailable" || gpuEnabled->isChecked());
    auto error = result.value("error").toString();
    online = hardware && !cmd.isEmpty() && !live.isEmpty() && config.startsWith("curve ") && (initialized || loadCurve(config));
    if (online && !initialized) {
        const auto fields = cmd.split(' ');
        if (fields.size() == 3 && fields.first() == "manual") {
            for (int i = 0; i < 2; i++)
                duty[i]->setCurrentIndex(duty[i]->findData(fields[i + 1].toInt()));
        } else if (fields.size() == 2 && fields.first() == "fixed")
            duty[2]->setCurrentIndex(duty[2]->findData(fields[1].toInt()));
        if (fields.size() == 2 && fields.first() == "adaptive")
            targetBox->setValue(fields[1].toInt());

        int index = names.indexOf(cmd.startsWith("curve ")    ? "Curve"
                                  : cmd.startsWith("manual ") ? "Manual"
                                  : cmd.startsWith("fixed ")  ? "Fixed"
                                                              : "Auto");
        select(index);
        initialized = true;
    }
    QString prior = message;
    selected = online ? cmd : QString();
    QString name = live.section(' ', 0, 0).toUpper();
    if (live.startsWith("fixed "))
        name = live.section(' ', 1, 1) + "% DUTY";
    if (live == "fixed 100")
        name = "MAX SPEED";
    if (live.startsWith("curve "))
        name = "AUTO CURVE";
    const auto sensors = result.value("temperatures").toObject();
    QStringList readings;
    for (auto it = sensors.begin(); it != sensors.end(); ++it)
        readings << QString("%1   %2 °C").arg(it.key()).arg(it.value().toDouble(), 0, 'f', 1);
    status->setToolTip(readings.join("\n"));
    if (!sensors.isEmpty() && live.startsWith("curve "))
        name = QString("SYSTEM CURVE · %1 sensors").arg(sensors.size());
    if (online && cmd.startsWith("adaptive ")) {
        const auto target = result.value("adaptive_target");
        const auto temp = result.value("adaptive_temperature");
        const auto demand = result.value("adaptive_duty");
        const auto rpm = result.value("rpm").toArray();
        const auto pwm = result.value("pwm").toArray();

        name = "ADAPTIVE AUTO";

        QString details = QString("Active target: %1°C")
            .arg(cmd.section(' ', 1, 1));

        if (temp.isDouble())
            details += QString("\nCPU control temperature: %1°C")
                .arg(temp.toDouble(), 0, 'f', 1);

        if (demand.isDouble())
            details += QString("\nCPU cooling demand: %1%")
                .arg(demand.toInt());

        if (pwm.size() >= 2) {
            int front = qRound(pwm[0].toInt() * 100.0 / 255);
            int top = qRound(pwm[1].toInt() * 100.0 / 255);

            details += QString("\nActual duty: Front %1% | Top %2%")
                .arg(front).arg(top);

            if (demand.isDouble() &&
                qMax(front, top) > demand.toInt() + 1)
                details += "\nAdditional cooling demand active";
        }

        if (rpm.size() >= 3)
            details += QString("\nFront: %1 RPM | Top: %2 RPM")
                .arg(rpm[1].toInt()).arg(rpm[2].toInt());

        if (result.value("override").toBool())
            details += "\nEmergency thermal protection active";

        adaptiveStatus->setText(details);
    } else {
        adaptiveStatus->setText("Adaptive Auto inactive");
    }

    status->setText(online ? "Live   ·   " + name : "Monitor only");
    if (error == "Temperature outside driver operating envelope")
        message = "Check CPU (<75 °C) and case (<60 °C) before retrying.";
    else if (!error.isEmpty())
        message = error;
    else if (!online)
        message = "Service unavailable or access denied. Check live readings.";
    else if (writing && cmd != expected)
        message = "Selection not confirmed. Check active mode.";
    else if (result.value("override").toBool())
        message = "Thermal protection active   ·   Maximum duty";
    else if (live == "auto")
        message = "Firmware Auto   ·   Select a preset or open Thermals";
    else
        message = name + "   ·   Service active when the window closes";
    if (error.isEmpty() && online && !result.value("override").toBool() && cmd.count(' ')==15 && !gpu.contains("target"))
        message="Chassis curve active · GPU control unconfirmed";
    if (writing || prior != message)
        feedback->setText(message);
    expected.clear();
    availability();
    if (!queued.isEmpty()) {
        QString next = queued;
        queued.clear();
        if (online)
            submit(next);
    }
}
