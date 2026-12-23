#pragma once

#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QStringList>
#include <optional>

struct VrTemperature {
    std::optional<int> hottest;
    QStringList sources;

    static VrTemperature scan(const QString &root = "/sys/class")
    {
        VrTemperature result;
        static const QRegularExpression vr(
            R"((?:^|[^a-z0-9])(?:vrm?|vr[ _-]?mos|voltage[ _-]+regulator)(?:[0-9]+)?(?:$|[^a-z0-9]))",
            QRegularExpression::CaseInsensitiveOption);
        auto read = [](const QString &path) {
            QFile file(path);
            return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()).trimmed()
                                                  : QString();
        };
        auto add = [&](QString label, QString input) {
            if (!vr.match(label).hasMatch())
                return;
            bool ok;
            int value = read(input).toInt(&ok);
            if (!ok || value <= 0 || value > 200000)
                return;
            if (!result.hottest || value > *result.hottest)
                result.hottest = value;
            result.sources << QString("%1 · %2 °C\n%3").arg(label).arg(value / 1000., 0, 'f', 1).arg(input);
        };
        QDir hwmon(root + "/hwmon");
        for (const auto &entry : hwmon.entryList({"hwmon*"}, QDir::Dirs)) {
            QDir device(hwmon.filePath(entry));
            for (const auto &file : device.entryList({"temp*_label"}, QDir::Files)) {
                const auto prefix = device.filePath(file.chopped(6));
                const auto label = read(prefix + "_label");
                if (!vr.match(label).hasMatch())
                    continue;
                if (QFileInfo::exists(prefix + "_fault") && read(prefix + "_fault") != "0")
                    continue;
                add(label, prefix + "_input");
            }
        }
        QDir thermal(root + "/thermal");
        for (const auto &entry : thermal.entryList({"thermal_zone*"}, QDir::Dirs)) {
            const auto path = thermal.filePath(entry);
            add(read(path + "/type"), path + "/temp");
        }
        return result;
    }
};
