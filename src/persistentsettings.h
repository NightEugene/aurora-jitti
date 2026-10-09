#pragma once
#include <QVariant>
#include <QString>

// Cheap handle to a shared cache. Disk writes never run on the calling thread.
class PersistentSettings
{
public:
    QVariant value(const QString &key, const QVariant &fallback = QVariant()) const;
    void setValue(const QString &key, const QVariant &value);
    static bool verifyStorage();
};
