#pragma once

#include <QImage>
#include <QMap>
#include <QMutex>
#include <QQuickImageProvider>

class VideoFrameProvider final : public QQuickImageProvider
{
public:
    VideoFrameProvider();
    QImage requestImage(const QString &id, QSize *size,
                        const QSize &requestedSize) override;
    void setFrame(const QString &id, const QImage &frame);
    void clearRemoteFrames();
    void setLocalFrame(const QImage &frame);

private:
    QMutex m_mutex;
    QMap<QString, QImage> m_frames;
    QImage m_localFrame;
};
