#pragma once
#include <QtWidgets>

class FanPanel final : public QFrame
{
  public:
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
    QSpinBox *threshold[2][3];
    QPushButton *apply, *automatic;
    QLabel *status, *feedback;
    QString selected, message, expected, queued;
    bool online = false, busy = false, hardware = false, initialized = false;
};
