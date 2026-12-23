#pragma once
#include <QtWidgets>
#include <array>

class Dashboard final : public QWidget
{
  public:
    explicit Dashboard(QWidget *parent = nullptr);
    void sample(const QString &hwmon);
    void gpu(const QStringList &fields);
    std::function<void(bool)> details;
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
    QPixmap art, icons;
    QStackedWidget *pages = nullptr;
    int tabIndex = 0;
    QString activeMode;
    QColor chosen{"#00dcff"};
    bool nativeAvailable = false, nativeSelected = false, sendingColor = false;
    void selectChassis();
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
    QString rgbDevice, effect = "Direct";
    QStringList devices, effects{"Direct"}, zones;
    int zone = -1;
    int speed = 50;
    QProcess *rgbJob;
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
    void discover();
    void chooseEffect();
    void applyRGB();
    void colorPicker();
    void info();
    void profileMenu();
    void command(QProcess *, QString, QStringList, std::function<void(QString)>);
    QRectF viewport() const;
};
