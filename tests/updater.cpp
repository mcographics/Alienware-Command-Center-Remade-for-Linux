#include <QDir>
#include "../app/src/updater.h"
#include <QFile>
#include <QJsonArray>
#include <QCryptographicHash>

using namespace Updates;

int main()
{
    auto check = [](bool ok) { if (!ok) qFatal("Updater check failed"); };
    QJsonObject r{{"tag_name", "v0.10.0"}, {"draft", false}, {"prerelease", false}};
    check(newer(r, "0.9.9") && !newer(r, "0.10.0") && !newer(r, "1.0.0"));
    for (auto field : {"draft", "prerelease"}) {
        r[field] = true;
        check(!newer(r, "0.7.0"));
        r[field] = false;
    }
    r["tag_name"] = "v0.10.0-beta.1";
    check(!newer(r, "0.7.0"));
    r["tag_name"] = "v0.10.0";
    const QByteArray bytes("new");
    const QString digest = "sha256:" + QString::fromLatin1(
        QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
    const auto asset = [&](QString name) {
        return QJsonObject{{"name", name}, {"size", 3}, {"digest", digest}};
    };
    auto app = asset("aurora-r6-driver-0.10.0-x86_64.AppImage");
    r["assets"] = QJsonArray{app, asset("aurora-r6-driver_0.10.0_amd64.deb"),
        asset("aurora-r6-driver-0.10.0-1.fc44.x86_64.rpm")};
    for (auto format : {Format::AppImage, Format::Deb, Format::Rpm}) {
        const auto a = select(r, format);
        check(verified(a, bytes) && !verified(a, "bad") && !verified(a, "ne"));
    }
    check(select(r, Format::Unknown).name.isEmpty());
    r["assets"] = QJsonArray{app, app};
    check(select(r, Format::AppImage).name.isEmpty());
    app.remove("digest");
    r["assets"] = QJsonArray{app, asset("aurora-r6-driver_0.9.0_amd64.deb"),
                             asset("../aurora-r6-driver-0.10.0-1.fc44.x86_64.rpm")};
    for (auto format : {Format::AppImage, Format::Deb, Format::Rpm})
        check(select(r, format).name.isEmpty());
    QTemporaryDir dir;
    check(dir.isValid());
    QFile file(dir.filePath("Aurora.AppImage"));
    check(file.open(QIODevice::WriteOnly) && file.write("old") == 3);
    file.close();
    check(replaceImage(file.fileName(), bytes));
    QFile previous(file.fileName() + ".previous");
    check(previous.open(QIODevice::ReadOnly) && previous.readAll() == "old");
    check(file.open(QIODevice::ReadOnly) && file.readAll() == bytes);
    check(replaceImage(file.fileName(), "other"));
    check(dir.isValid() && QDir(dir.path()).entryList({"*.previous.*"}).size() == 1);
}
