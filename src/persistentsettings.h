#pragma once
#include <QSettings>
#include <QStandardPaths>
#include <QDir>
#include <QDebug>

// Documents survive application removal, unlike the Sailjail application data.
class PersistentSettings : public QSettings
{
public:
    PersistentSettings()
        : QSettings(settingsFile(), QSettings::IniFormat)
    {
        if (!contains(QStringLiteral("storage/migrated"))) {
            QSettings legacy(QStringLiteral("ru.auroraos"), QStringLiteral("Jitsi"));
            for (const auto &key : legacy.allKeys())
                if (!contains(key)) setValue(key, legacy.value(key));
            setValue(QStringLiteral("storage/migrated"), true);
            sync();
        }
        if (status() != QSettings::NoError)
            qWarning() << "Jitsi: cannot persist settings in" << fileName() << status();
    }
private:
    static QString settingsFile()
    {
        const QString directory = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)
                + QStringLiteral("/Jitsi");
        if (!QDir().mkpath(directory)) qWarning() << "Jitsi: cannot create settings directory" << directory;
        return directory + QStringLiteral("/settings.ini");
    }
};
