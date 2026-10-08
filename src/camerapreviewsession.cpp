#include "camerapreviewsession.h"
#include "audioanswerprobe.h"
#include <QMutexLocker>

CameraPreviewSession::CameraPreviewSession(const QString &cameraId, QObject *parent)
    : QThread(parent), m_cameraId(cameraId) {}
CameraPreviewSession::~CameraPreviewSession() { stop(); wait(); }
void CameraPreviewSession::stop()
{
    QMutexLocker lock(&m_mutex);
    m_stopped = true;
    m_changed.wakeAll();
}
void CameraPreviewSession::setCameraId(const QString &id)
{
    QMutexLocker lock(&m_mutex);
    if (m_cameraId == id) return;
    m_cameraId = id;
    m_restart = true;
    m_changed.wakeAll();
}
void CameraPreviewSession::run()
{
    for (;;) {
        QString id;
        {
            QMutexLocker lock(&m_mutex);
            if (m_stopped) return;
            id = m_cameraId;
            m_restart = false;
        }
        QString error;
        const bool ok = AudioAnswerProbe::capturePreview(id,
            [this]() { return m_orientation.load(); },
            [this](const QImage &frame) { emit frameReady(frame); },
            [this]() {
                QMutexLocker lock(&m_mutex);
                while (!m_stopped && !m_restart) m_changed.wait(&m_mutex);
            }, &error);
        if (!ok) { emit failed(error); return; }
    }
}
