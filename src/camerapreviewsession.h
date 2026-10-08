#pragma once
#include <QThread>
#include <QImage>
#include <QMutex>
#include <QWaitCondition>
#include <atomic>

class CameraPreviewSession final : public QThread
{
    Q_OBJECT
public:
    explicit CameraPreviewSession(const QString &cameraId, QObject *parent = nullptr);
    ~CameraPreviewSession() override;
    void stop();
    void setCameraId(const QString &id);
    void setOrientation(int degrees) { m_orientation.store(degrees); }
signals:
    void frameReady(const QImage &frame);
    void failed(const QString &error);
protected:
    void run() override;
private:
    QMutex m_mutex;
    QWaitCondition m_changed;
    QString m_cameraId;
    bool m_stopped = false;
    bool m_restart = false;
    std::atomic<int> m_orientation{0};
};
