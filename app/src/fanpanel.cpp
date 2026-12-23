#include "fanpanel.h"
#include <QLocalSocket>
QString readValue(const QString &);

namespace
{
// Plots the requested step thresholds, never synthesized sensor samples.
class Preview : public QWidget
{
  public:
    QSpinBox *points[2][3]{};
    Preview()
    {
        setMinimumHeight(64);
        setMaximumHeight(152);
    }
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QRectF r(43, 10, width() - 64, height() - 32);
        QFont font("Segoe UI");
        font.setPixelSize(11);
        p.setFont(font);
        auto x = [&](int t) { return r.left() + r.width() * (t - 15) / 60.; };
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
        for (int k = 0; k < 2; k++) {
            QColor color(k ? "#6ae896" : "#38dfff");
            QPainterPath path;
            double last = y(45) + k * 2;
            path.moveTo(r.left(), last);
            for (int j = 0; j < 3; j++) {
                double px = x(points[k][j]->value());
                path.lineTo(px, last);
                last = y(levels[j]) + k * 2;
                path.lineTo(px, last);
            }
            path.lineTo(r.right(), last);
            p.setPen(QPen(color, 2));
            p.drawPath(path);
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
    auto *heading = new QLabel("Chassis control");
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
    autoLayout->addWidget(note("Firmware adjusts the front intake and top exhaust. The CPU cooler "
                               "and pump always stay under firmware control."));
    autoLayout->addWidget(note("Manual sets each chassis fan separately. Fixed links both fans. "
                               "Curve responds to the warmer of the two sensor ranges."));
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
    const int defaults[2][3] = {{51, 59, 68}, {38, 42, 46}};
    for (int j = 0; j < 3; j++) {
        grid->addWidget(new QLabel(QStringList{"60%", "75%", "100%"}[j]), 0, j + 1, Qt::AlignCenter);
        for (int i = 0; i < 2; i++) {
            auto *s = threshold[i][j] = new QSpinBox;
            s->setAccessibleName(QString(i ? "Case step %1" : "CPU step %1").arg(j + 1));
            s->setRange(i ? 20 : 30, i ? 46 : 68);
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
            grid->addLayout(stepper, i + 1, j + 1);
        }
    }
    grid->addWidget(new QLabel("<font color='#38dfff'>CPU</font>"), 1, 0);
    grid->addWidget(new QLabel("<font color='#6ae896'>Case</font>"), 2, 0);
    grid->addWidget(plot, 3, 0, 1, 4);
    grid->setRowStretch(3, 1);
    grid->addWidget(note("45% base   ·   Either sensor raises duty   ·   2°C cooldown"), 4, 0, 1, 4);
    editor->addWidget(curve);
    feedback = note("");
    feedback->setMinimumHeight(18);
    layout->addWidget(feedback);
    auto *buttons = new QHBoxLayout;
    automatic = new QPushButton("Restore Auto");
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
    feedback->setText(mode == 0 ? "Auto releases both chassis fans to firmware."
                                : "The service keeps running when this window closes.");
}
QString FanPanel::request() const
{
    auto v = [this](int n) { return duty[n]->currentData().toInt(); };
    switch (editor->currentIndex()) {
    case 0:
        return "auto";
    case 1:
        return QString("manual %1 %2").arg(v(0)).arg(v(1));
    case 2:
        return QString("fixed %1").arg(v(2));
    default: {
        QString config = "curve";
        for (auto &row : threshold)
            for (int i = 0; i < 3; i++) {
                if (i && row[i]->value() < row[i - 1]->value() + 2)
                    return {};
                config += " " + QString::number(row[i]->value());
            }
        return config;
    }
    }
}
void FanPanel::sample(const QString &device, const QString &hwmon)
{
    hardware = !device.isEmpty() && !hwmon.isEmpty();
    if (!hardware) {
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
    select(index == 0 ? 3 : 2);
    if (index)
        duty[2]->setCurrentIndex(duty[2]->findData(index == 1 ? 50 : 100));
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
    socket->connectToServer("/run/aurora-r6.sock");
}

void FanPanel::receive(QJsonObject result, bool writing)
{
    auto cmd = result.value("mode").toString();
    auto live = result.value("effective").toString();
    auto config = result.value("curve").toString().split(' ');
    auto error = result.value("error").toString();
    online = hardware && !cmd.isEmpty() && !live.isEmpty() && config.size() == 7;
    if (online && !initialized) {
        for (int i = 0; i < 6; i++)
            threshold[i / 3][i % 3]->setValue(config[i + 1].toInt());
        const auto fields = cmd.split(' ');
        if (fields.size() == 3 && fields.first() == "manual") {
            for (int i = 0; i < 2; i++)
                duty[i]->setCurrentIndex(duty[i]->findData(fields[i + 1].toInt()));
        } else if (fields.size() == 2 && fields.first() == "fixed")
            duty[2]->setCurrentIndex(duty[2]->findData(fields[1].toInt()));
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
    status->setText(online ? "Live   ·   " + name : "Monitor only");
    if (!error.isEmpty())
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
