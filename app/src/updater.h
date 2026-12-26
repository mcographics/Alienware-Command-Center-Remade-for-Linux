#pragma once
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QTemporaryDir>
#include <QWidget>

namespace Updates {
enum class Format { AppImage, Deb, Rpm, Unknown };
struct Asset {
    QString name;
    QByteArray digest;
    qint64 bytes = 0;
};
bool newer(const QJsonObject &release, const QString &current);
Asset select(const QJsonObject &release, Format format);
bool verified(const Asset &asset, const QByteArray &data);
bool replaceImage(const QString &path, const QByteArray &data);
}

class Updater final : public QObject {
  public:
    explicit Updater(QWidget *window);
    void check(bool manual);

  private:
    QWidget *window;
    QNetworkAccessManager network;
    bool busy = false;
    void fetch(const QUrl &url, qint64 limit, bool quiet, std::function<void(QByteArray)> done);
    void offer(const QJsonObject &release);
    void install(const Updates::Asset &asset, const QByteArray &data, Updates::Format format);
    void error(const QString &message, bool quiet = false);
};
