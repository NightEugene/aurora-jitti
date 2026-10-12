#include "persistentlog.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtGlobal>
#include <algorithm>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

namespace {
const qint64 maximumFileSize = 1024 * 1024;
const int maximumLineSize = 8192;
const size_t maximumQueueSize = 256;

// Only the worker touches the files; callers never wait for disk except on fatal/exit.
class LogWriter
{
public:
    explicit LogWriter(const QString &path, qint64 limit = maximumFileSize)
        : m_path(path), m_limit(limit), m_worker([this]() { run(); }) {}
    ~LogWriter() {
        { std::lock_guard<std::mutex> lock(m_mutex); m_stopping = true; }
        m_changed.notify_one();
        m_worker.join();
    }
    void append(QByteArray line) {
        const int limit = static_cast<int>(std::min<qint64>(maximumLineSize, m_limit));
        if (line.size() >= limit) line = line.left(limit - 5) + "...\n";
        if (!line.endsWith('\n')) line += '\n';
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_queue.size() >= maximumQueueSize) { ++m_dropped; m_queue.pop_front(); }
            m_queue.push_back(line);
        }
        m_changed.notify_one();
    }
    void flush() {
        std::unique_lock<std::mutex> lock(m_mutex);
        m_changed.notify_one();
        m_flushed.wait(lock, [this]() { return m_queue.empty() && !m_writing; });
    }
    bool healthy() {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_healthy;
    }
private:
    bool open(QFile &file) {
        if (!QDir().mkpath(QFileInfo(m_path).absolutePath())) return false;
        if (!file.open(QIODevice::WriteOnly | QIODevice::Append)) return false;
        file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        return true;
    }
    bool write(QFile &file, const QByteArray &line) {
        if (file.size() + line.size() > m_limit) {
            file.close();
            const QString backup = m_path + QStringLiteral(".1");
            if (QFile::exists(backup) && !QFile::remove(backup)) return false;
            if (QFile::exists(m_path) && !QFile::rename(m_path, backup)) return false;
            if (!open(file)) return false;
        }
        return file.write(line) == line.size();
    }
    void run() {
        QFile file(m_path);
        bool healthy = open(file);
        // Bound an existing oversized file too, before the first new record.
        if (healthy && file.size() > m_limit) healthy = file.resize(0);
        const QString backup = m_path + QStringLiteral(".1");
        if (QFileInfo(backup).size() > m_limit) QFile::remove(backup);
        for (;;) {
            std::deque<QByteArray> batch;
            size_t dropped = 0;
            {
                std::unique_lock<std::mutex> lock(m_mutex);
                m_changed.wait(lock, [this]() { return m_stopping || !m_queue.empty(); });
                if (m_queue.empty() && m_stopping) break;
                batch.swap(m_queue);
                dropped = m_dropped; m_dropped = 0;
                m_writing = true;
            }
            if (dropped) batch.push_front(QByteArray("[WARNING] Log queue overflow: dropped ")
                                        + QByteArray::number(static_cast<qulonglong>(dropped)) + " records\n");
            for (const auto &line : batch) {
                if (healthy) healthy = write(file, line);
            }
            if (healthy) healthy = file.flush();
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                m_healthy = healthy;
                m_writing = false;
            }
            m_flushed.notify_all();
        }
        if (!healthy) std::fprintf(stderr, "Jitti: persistent log unavailable\n");
    }
    QString m_path;
    qint64 m_limit;
    std::mutex m_mutex;
    std::condition_variable m_changed, m_flushed;
    std::deque<QByteArray> m_queue;
    bool m_stopping = false, m_writing = false, m_healthy = true;
    size_t m_dropped = 0;
    std::thread m_worker;
};

struct LogState {
    LogWriter writer;
    QtMessageHandler previous = nullptr;
    LogState() : writer(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)
                        + QStringLiteral("/Jitsi/jitti.log")) {}
    ~LogState() { qInstallMessageHandler(previous); }
};
LogState &state() { static LogState value; return value; }

void messageHandler(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    static thread_local bool handling = false;
    if (handling) return;
    handling = true;
    const char *level = type == QtDebugMsg ? "DEBUG" : type == QtInfoMsg ? "INFO"
        : type == QtWarningMsg ? "WARNING" : type == QtCriticalMsg ? "ERROR" : "FATAL";
    QString text = message;
    text.replace('\r', QStringLiteral("\\r"));
    text.replace('\n', QStringLiteral("\\n"));
    const QString line = QStringLiteral("%1 [%2] pid=%3 %4: %5\n")
        .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-ddTHH:mm:ss.zzz")))
        .arg(QString::fromLatin1(level)).arg(QCoreApplication::applicationPid())
        .arg(QString::fromLatin1(context.function ? context.function : context.category ? context.category : "Qt"))
        .arg(text);
    state().writer.append(line.toUtf8());
    if (type == QtFatalMsg) state().writer.flush();
    if (state().previous) state().previous(type, context, message);
    else std::fprintf(stderr, "%s\n", qFormatLogMessage(type, context, message).toLocal8Bit().constData());
    handling = false;
}
}

void PersistentLog::install()
{
    auto &log = state();
    static bool installed = false;
    if (installed) return;
    installed = true;
    log.previous = qInstallMessageHandler(messageHandler);
    qInfo("Jitti log started; version=%s; maxFileBytes=1048576; backups=1",
          qPrintable(QCoreApplication::applicationVersion()));
}
void PersistentLog::flush() { state().writer.flush(); }

bool PersistentLog::verifyStorage()
{
    QTemporaryDir directory;
    if (!directory.isValid()) return false;
    const QString path = directory.path() + QStringLiteral("/jitti.log");
    const qint64 limit = 1024;
    QFile seed(path);
    if (!seed.open(QIODevice::WriteOnly) || seed.write(QByteArray(4096, 'x')) != 4096) return false;
    seed.close();
    {
        LogWriter writer(path, limit);
        std::vector<std::thread> producers;
        for (int i = 0; i < 4; ++i) producers.emplace_back([&writer, i]() {
            for (int j = 0; j < 100; ++j)
                writer.append(QByteArray::number(i) + ':' + QByteArray::number(j) + ' ' + QByteArray(90, 'a') + '\n');
        });
        for (auto &producer : producers) producer.join();
        writer.flush();
        writer.append(QByteArray(9000, 'b'));
        writer.flush();
        writer.append("LOG_FINAL_MARKER\n");
        writer.flush();
        if (!writer.healthy()) return false;
    }
    QFile file(path), backup(path + QStringLiteral(".1"));
    if (!file.open(QIODevice::ReadOnly) || !backup.open(QIODevice::ReadOnly)) return false;
    const bool ok = file.size() <= limit && backup.size() <= limit
        && file.readAll().contains("LOG_FINAL_MARKER")
        && !(file.permissions() & (QFileDevice::ReadGroup | QFileDevice::ReadOther));
    {
        LogWriter writer(path, limit);
        writer.append("LOG_RESTART_MARKER\n");
    }
    file.seek(0);
    return ok && file.readAll().contains("LOG_RESTART_MARKER");
}
