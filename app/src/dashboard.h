#pragma once
#include <QtWidgets>
#include <array>

class Dashboard final : public QWidget
{
  public:
    explicit Dashboard(QWidget *parent = nullptr);
    void sample(const QString &hwmon);
    int fanDutyPercent(int index) const { return qRound(pwm.at(index).value); }
    void gpu(const QStringList &fields);
    std::function<void(bool)> details;
    std::function<void()> checkUpdates, openSettings;
    std::function<void(int)> openControl;
    void setPages(QStackedWidget *pages);
    void navigate(int index);
    QString controlDevice() const;
    std::function<void(int)> preset;
    void serviceStatus(QString selection, QString message, bool enabled);

  protected:
    bool eventFilter(QObject *, QEvent *) override;
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;

  private:
    struct Reading {
        double value = -1, shown = -1;
        void set(double n)
        {
            if (n < 0 || shown < 0)
                shown = n;
            value = n;
        }
        void step(double k)
        {
            shown += (value - shown) * k;
            if (qAbs(value - shown) < 0.001)
                shown = value;
        }
    };
    std::array<Reading, 3> temp, rpm, pwm;
    Reading ram, storage;
    double angle[3]{};
    double usedRam = -1, totalRam = -1, totalDisk = -1, clockGHz = -1, maxGHz = -1;
    qint64 lastIdle = 0, lastTotal = 0;
    QString model, cpuName, gpuName, bios, cpuLoad, gpuLoad, profile, driver, mode;
    QStringList profiles;
    bool connected = false;
    bool recoveryAttempted = false;
    QPointer<QProcess> recoveryJob;
    QPixmap art, icons;
    QPixmap r6Views{":/resources/aurora-r6.png"};
    QStackedWidget *pages = nullptr;
    int tabIndex = 0;
    QString activeMode;
    QColor chosen{"#00dcff"};
    bool sendingColor = false;
    QPushButton *applyLight{};
    void startLighting();
    void advanceLighting();
    void stopLighting();
    QTimer lightTimer;
    QElapsedTimer lightClock, lastWrite;
    QString runningEffect;
    QColor baseColor, sentColor;
    int lightInterval = 550;
    int lightMask = 7, lightSpeed = 50, sentMask = 0;
    bool pendingLight = false;
    QPushButton *stopLight{};
    QString effect = "Static";
    const QStringList effects{"Static", "Breathing", "Pulsing", "Spectrum", "Blinking", "Off"};
    const QStringList zones{"Zone 1", "Zone 2", "Zone 3"};
    int zone = -1;
    int speed = 50;
    QString selected, serviceMessage;
    QElapsedTimer frame;
    QList<QPair<QRect, QPushButton *>> controls;
    QPushButton *hit(QRect, QString, std::function<void()>);
    QPushButton *picker{};
    int dragMode = 0;
    QPushButton *profileButtons[3]{}, *presetButtons[3]{};
    void setProfile(QString);
    void pollProfile();
    void lighting();
    void chooseEffect();
    void colorPicker();
    void info();
    void profileMenu();
    void command(QProcess *, QString, QStringList, std::function<void(QString)>);
    QRectF viewport() const;
};
