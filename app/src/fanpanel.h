#pragma once
#include <QtWidgets>

class FanPanel final : public QFrame
{
  public:
    static constexpr int presetDuty = 75;
    inline static const QStringList presetLabels{
        "Adaptive Auto", QString("%1% Duty").arg(presetDuty), "Max Speed"};

    FanPanel();
    void select(int mode);
    void sample(const QString &device, const QString &hwmon);
    QString request() const;
    void preset(int);
    std::function<void(QString, QString, bool)> changed;

  private:
    void submit(QString);
    void receive(QJsonObject result, bool writing);
    void availability();
    QButtonGroup *modes;
    QStackedWidget *editor;
    QComboBox *duty[3];
    QSlider *targetSlider;
    QSpinBox *targetBox;
    QLabel *adaptiveStatus;
    QSpinBox *threshold[5][3];
    QCheckBox *gpuEnabled;
    QLabel *gpuStatus;
    QString curveConfig(bool all = false) const;
    bool loadCurve(QString, bool preset = false);
    QPushButton *apply, *automatic;
    QLabel *status, *feedback;
    QString selected, message, expected, queued;
    bool online = false, busy = false, hardware = false, initialized = false;
};
