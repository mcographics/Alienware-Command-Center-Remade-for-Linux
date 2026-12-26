#include "updater.h"
#include <QtWidgets>
#include <QNetworkReply>

using Updates::Format;
namespace {
const QString repo = "mcographics/Alienware-Command-Center-Remade-for-Linux";
const QString releases = "https://github.com/" + repo + "/releases";
constexpr qint64 maxBytes = 150 * 1024 * 1024;

Format installedFormat()
{
    if (QSysInfo::currentCpuArchitecture() != "x86_64")
        return Format::Unknown;
    if (!qEnvironmentVariableIsEmpty("APPIMAGE"))
        return Format::AppImage;
    const auto path = QCoreApplication::applicationFilePath();
    if (path != "/usr/bin/aurora-thermal-control")
        return Format::Unknown;
    auto owner = [&](QString program, QStringList args) {
        if (!QFileInfo(program).isExecutable())
            return false;
        QProcess p;
        p.start(program, args);
        return p.waitForFinished(3000) && p.exitCode() == 0 &&
               p.readAllStandardOutput().split(':').first().trimmed() == "aurora-r6-driver";
    };
    if (owner("/usr/bin/rpm", {"-qf", "--queryformat", "%{NAME}", path}))
        return Format::Rpm;
    if (owner("/usr/bin/dpkg-query", {"-S", path}))
        return Format::Deb;
    return Format::Unknown;
}
}

bool Updates::newer(const QJsonObject &release, const QString &current)
{
    static const QRegularExpression stable(R"(^v[0-9]{1,8}\.[0-9]{1,8}\.[0-9]{1,8}$)");
    const auto tag = release["tag_name"].toString();
    return !release["draft"].toBool(true) && !release["prerelease"].toBool(true) &&
           stable.match(tag).hasMatch() &&
           QVersionNumber::fromString(tag.mid(1)) > QVersionNumber::fromString(current);
}

Updates::Asset Updates::select(const QJsonObject &release, Format format)
{
    const QString version = release["tag_name"].toString().mid(1);
    QString pattern;
    switch (format) {
    case Format::AppImage: pattern = R"(aurora-r6-driver-%1-x86_64\.AppImage)"; break;
    case Format::Deb: pattern = R"(aurora-r6-driver_%1_amd64\.deb)"; break;
    case Format::Rpm: pattern = R"(aurora-r6-driver-%1-[0-9]+(?:\.fc[0-9]+)?\.x86_64\.rpm)"; break;
    default: return {};
    }
    QRegularExpression file(QRegularExpression::anchoredPattern(pattern.arg(QRegularExpression::escape(version))));
    static const QRegularExpression hash("^sha256:[0-9a-f]{64}$");
    Asset selected;
    for (const auto &item : release["assets"].toArray()) {
        const auto obj = item.toObject();
        const auto name = obj["name"].toString();
        const auto digest = obj["digest"].toString();
        const auto size = obj["size"].toInteger();
        if (!file.match(name).hasMatch())
            continue;
        if (!selected.name.isEmpty() || !hash.match(digest).hasMatch() || size <= 0 || size > maxBytes)
            return {};
        selected = {name, digest.mid(7).toLatin1(), size};
    }
    return selected;
}

bool Updates::verified(const Asset &asset, const QByteArray &data)
{
    return asset.bytes > 0 && data.size() == asset.bytes &&
           QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex() == asset.digest;
}

bool Updates::replaceImage(const QString &path, const QByteArray &data)
{
    QFileInfo old(path);
    if (!old.isAbsolute() || !old.isFile() || old.isSymLink() || !old.isWritable())
        return false;
    QSaveFile next(path);
    if (!next.open(QIODevice::WriteOnly) || next.write(data) != data.size() ||
        !next.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner))
        return false;
    QString backup = path + ".previous";
    if (QFileInfo::exists(backup))
        backup += "." + QString::number(QDateTime::currentMSecsSinceEpoch());
    if (!QFile::copy(path, backup))
        return false;
    return next.commit();
}

Updater::Updater(QWidget *parent) : QObject(parent), window(parent)
{
    auto *timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, [this] { check(false); });
    timer->start(60 * 60 * 1000);
    QTimer::singleShot(6000, this, [this] { check(false); });
}

void Updater::error(const QString &message, bool quiet)
{
    busy = false;
    if (!quiet)
        QMessageBox::warning(window, "Software update", message);
}

void Updater::fetch(const QUrl &url, qint64 limit, bool quiet, std::function<void(QByteArray)> done)
{
    QNetworkRequest req(url);
    req.setRawHeader("User-Agent", "Aurora-R6/" + qApp->applicationVersion().toLatin1());
    req.setTransferTimeout(30000);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    auto *reply = network.get(req);
    reply->setReadBufferSize(limit + 1);
    if (!quiet) {
        auto *progress = new QProgressDialog("Checking GitHub…", "Cancel", 0, 0, window);
        progress->setWindowTitle("Software update");
        progress->setWindowModality(Qt::WindowModal);
        progress->setAutoClose(false);
        progress->setAutoReset(false);
        connect(progress, &QProgressDialog::canceled, reply, &QNetworkReply::abort);
        connect(reply, &QNetworkReply::downloadProgress, progress, [progress, limit](qint64 n, qint64 total) {
            if (total > 0 && total <= limit) {
                progress->setLabelText("Downloading from GitHub…");
                progress->setMaximum(int(total));
                progress->setValue(int(n));
            }
        });
        connect(reply, &QNetworkReply::finished, progress, [progress] {
            progress->hide();
            progress->deleteLater();
        });
        progress->show();
    }
    connect(reply, &QIODevice::readyRead, this, [reply, limit] {
        if (reply->bytesAvailable() > limit)
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, quiet, done, limit] {
        reply->deleteLater();
        if (reply->error() == QNetworkReply::OperationCanceledError && reply->bytesAvailable() <= limit) {
            busy = false;
            return;
        }
        if (reply->error() != QNetworkReply::NoError ||
            reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200 ||
            reply->bytesAvailable() > limit)
            return error("Download failed. " + reply->errorString(), quiet);
        done(reply->readAll());
    });
}

void Updater::check(bool manual)
{
    QSettings settings("AuroraR6", "Updates");
    if (busy) {
        if (manual)
            QMessageBox::information(window, "Software update", "An update operation is in progress.");
        return;
    }
    const auto now = QDateTime::currentSecsSinceEpoch();
    const auto elapsed = now - settings.value("lastCheck", 0).toLongLong();
    if (!manual && (!settings.value("automatic", true).toBool() || (elapsed >= 0 && elapsed < 86400)))
        return;
    busy = true;
    settings.setValue("lastCheck", now);
    fetch(QUrl("https://api.github.com/repos/" + repo + "/releases/latest"), 1024 * 1024, !manual,
          [this, manual](const QByteArray &data) {
        const auto release = QJsonDocument::fromJson(data).object();
        if (!release["tag_name"].isString())
            return error("Invalid release information.", !manual);
        if (Updates::newer(release, qApp->applicationVersion()))
            return offer(release);
        busy = false;
        if (manual)
            QMessageBox::information(window, "Software update",
                                     "No newer stable release found. Running v" + qApp->applicationVersion());
    });
}

void Updater::offer(const QJsonObject &release)
{
    const auto format = installedFormat();
    const auto asset = Updates::select(release, format);
    const auto tag = release["tag_name"].toString();
    QMessageBox box(QMessageBox::Information, "Software update",
                    "Aurora R6 " + tag + " is available. You have v" + qApp->applicationVersion(),
                    QMessageBox::Cancel, window);
    box.setTextFormat(Qt::PlainText);
    box.setDetailedText(release["body"].toString().left(64000));
    box.setInformativeText(asset.name.isEmpty() ? "View available packages on GitHub." :
        "Download and verify " + asset.name + "?\n" +
        (format == Format::AppImage ? QString("Your current file will be saved alongside it.") :
         QString("The system package manager will request administrator approval.")) +
        "\nThe running cooling service and driver will stay in place.");
    auto *accept = box.addButton(asset.name.isEmpty() ? "View release" : "Download and install",
                                 QMessageBox::AcceptRole);
    box.setDefaultButton(QMessageBox::Cancel);
    box.exec();
    if (box.clickedButton() != accept) {
        busy = false;
        return;
    }
    if (asset.name.isEmpty()) {
        busy = false;
        QDesktopServices::openUrl(QUrl(releases + "/tag/" + tag));
        return;
    }
    fetch(QUrl(releases + "/download/" + tag + "/" + asset.name), asset.bytes, false,
          [this, asset, format](const QByteArray &data) { install(asset, data, format); });
}

void Updater::install(const Updates::Asset &asset, const QByteArray &data, Format format)
{
    if (!Updates::verified(asset, data))
        return error("File size or SHA-256 mismatch. Nothing was installed.");
    if (format == Format::AppImage) {
        if (!Updates::replaceImage(qEnvironmentVariable("APPIMAGE"), data))
            return error("Could not replace AppImage. Check permissions and move any .previous backup first.");
        busy = false;
        QMessageBox::information(window, "Update installed", "Close and reopen the AppImage to use the new version.");
        return;
    }
    auto *process = new QProcess(qApp);
    auto dir = std::make_shared<QTemporaryDir>();
    const QString path = dir->filePath(asset.name);
    QFile file(path);
    if (!dir->isValid() || !file.open(QIODevice::WriteOnly | QIODevice::NewOnly) ||
        file.write(data) != data.size() || !file.flush()) {
        process->deleteLater();
        return error("Could not save the verified package.");
    }
    file.close();
    auto *progress = new QProgressDialog("Waiting for the package manager…", QString(), 0, 0, window);
    progress->setWindowModality(Qt::ApplicationModal);
    progress->setCancelButton(nullptr);
    progress->setWindowFlag(Qt::WindowCloseButtonHint, false);
    progress->show();
    connect(process, &QProcess::errorOccurred, this, [this, process, progress](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) {
            progress->deleteLater();
            process->deleteLater();
            error("Could not launch pkexec. Install the package manually from GitHub Releases.");
        }
    });
    connect(process, &QProcess::finished, this, [this, process, dir, progress](int code, QProcess::ExitStatus status) {
        progress->hide();
        progress->deleteLater();
        process->deleteLater();
        if (status != QProcess::NormalExit || code != 0)
            return error("Installation cancelled or failed. Check package dependencies and administrator access.");
        busy = false;
        QMessageBox::information(window, "Update installed", "Close and reopen the dashboard to use the new version.");
    });
    process->start("/usr/bin/pkexec", format == Format::Rpm ?
        QStringList{"/usr/bin/dnf", "-y", "upgrade", path} :
        QStringList{"/usr/bin/apt-get", "-y", "--no-remove", "install", path});
}
