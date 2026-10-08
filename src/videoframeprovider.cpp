#include "videoframeprovider.h"

#include <QMutexLocker>

VideoFrameProvider::VideoFrameProvider()
    : QQuickImageProvider(QQuickImageProvider::Image)
{
}

QImage VideoFrameProvider::requestImage(const QString &id, QSize *size, const QSize &requestedSize)
{
    QMutexLocker lock(&m_mutex);
    const QString key = id.section('?', 0, 0);
    const QImage frame = key == QStringLiteral("local") ? m_localFrame : m_frames.value(key);
    if (size) *size = frame.size();
    if (requestedSize.isValid() && !frame.isNull())
        return frame.scaled(requestedSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    return frame;
}

void VideoFrameProvider::setFrame(const QString &id, const QImage &frame)
{
    QMutexLocker lock(&m_mutex);
    if (frame.isNull()) m_frames.remove(id);
    else m_frames[id] = frame;
}

void VideoFrameProvider::setLocalFrame(const QImage &frame)
{
    QMutexLocker lock(&m_mutex);
    m_localFrame = frame;
}

void VideoFrameProvider::clearRemoteFrames()
{
    QMutexLocker lock(&m_mutex);
    m_frames.clear();
}
