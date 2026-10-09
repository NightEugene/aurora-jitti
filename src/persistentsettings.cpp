#include "persistentsettings.h"
#include <QSettings>
#include <QStandardPaths>
#include <QDir>
#include <QMutex>
#include <QMutexLocker>
#include <QFuture>
#include <QtConcurrent/QtConcurrentRun>
#include <QDebug>
#include <QTemporaryDir>
#include <QLockFile>
#include <QElapsedTimer>
#include <cstdio>

namespace {
class SettingsStore
{
public:
    explicit SettingsStore(const QString &path, bool migrate = true) : m_path(path)
    {
        QDir().mkpath(QFileInfo(path).absolutePath());
        {
            QSettings settings(path, QSettings::IniFormat);
            for (const auto &key : settings.allKeys()) m_values[key] = settings.value(key);
            if (settings.status() != QSettings::NoError) qWarning() << "Jitti settings: read failed" << path;
        }
        if (migrate && !m_values.contains(QStringLiteral("storage/migrated"))) {
            QSettings legacy(QStringLiteral("ru.auroraos"), QStringLiteral("Jitsi"));
            for (const auto &key : legacy.allKeys())
                if (!m_values.contains(key)) m_values[key] = legacy.value(key);
            setValue(QStringLiteral("storage/migrated"), true);
        }
    }
    ~SettingsStore() { flush(); }
    QVariant value(const QString &key, const QVariant &fallback = QVariant())
    {
        QMutexLocker lock(&m_mutex);
        return m_values.value(key, fallback);
    }
    void setValue(const QString &key, const QVariant &value)
    {
        QMutexLocker lock(&m_mutex);
        if (m_values.contains(key) && m_values.value(key) == value) return;
        m_values[key] = value;
        ++m_revision;
        if (!m_writing) {
            m_writing = true;
            m_future = QtConcurrent::run(this, &SettingsStore::write);
        }
    }
    void flush() { m_future.waitForFinished(); }
private:
    void write()
    {
        for (;;) {
            QVariantMap snapshot;
            quint64 revision;
            {
                QMutexLocker lock(&m_mutex);
                snapshot = m_values;
                revision = m_revision;
            }
            {
                QSettings settings(m_path, QSettings::IniFormat);
                for (auto it = snapshot.cbegin(); it != snapshot.cend(); ++it) settings.setValue(it.key(), it.value());
                settings.sync();
                if (settings.status() != QSettings::NoError) qWarning() << "Jitti settings: save failed" << m_path << settings.status();
            }
            QMutexLocker lock(&m_mutex);
            if (revision == m_revision) {
                m_writing = false;
                return;
            }
        }
    }
    const QString m_path;
    QMutex m_mutex;
    QVariantMap m_values;
    quint64 m_revision = 0;
    bool m_writing = false;
    QFuture<void> m_future;
};
SettingsStore &store()
{
    static SettingsStore instance(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)
                                 + QStringLiteral("/Jitsi/settings.ini"));
    return instance;
}
}
QVariant PersistentSettings::value(const QString &key, const QVariant &fallback) const
{
    return store().value(key, fallback);
}
void PersistentSettings::setValue(const QString &key, const QVariant &value)
{
    store().setValue(key, value);
}
bool PersistentSettings::verifyStorage()
{
    QTemporaryDir directory;
    if (!directory.isValid()) return false;
    const QString path = directory.path() + QStringLiteral("/settings.ini");
    {
        QSettings original(path, QSettings::IniFormat);
        original.setValue("rooms/history", QStringList{"Eee", "Other"});
        original.sync();
        if (original.status() != QSettings::NoError) return false;
    }
    SettingsStore isolated(path, false);
    QLockFile diskLock(path + QStringLiteral(".lock"));
    if (!diskLock.tryLock(0)) return false;
    QElapsedTimer timer;
    timer.start();
    bool correct = true;
    for (int i = 0; i < 1000; ++i) {
        isolated.setValue("value", i);
        isolated.setValue("notificationSounds", i % 2 == 0);
        correct &= isolated.value("value").toInt() == i;
    }
    const qint64 elapsed = timer.elapsed();
    diskLock.unlock();
    isolated.flush();
    QSettings reopened(path, QSettings::IniFormat);
    correct &= reopened.value("value").toInt() == 999;
    correct &= !reopened.value("notificationSounds").toBool();
    correct &= reopened.value("rooms/history").toStringList() == QStringList{"Eee", "Other"};
    correct &= reopened.status() == QSettings::NoError && elapsed < 1000;
    std::fprintf(stdout, "Settings cache with locked disk: %s (%lld ms, 2000 writes); final values/history persisted\n",
                 correct ? "OK" : "FAILED", static_cast<long long>(elapsed));
    return correct;
}
