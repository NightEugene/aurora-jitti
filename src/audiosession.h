#pragma once

#include "jingleaudiooffer.h"

#include <QMutex>
#include <QImage>
#include <QThread>
#include <QWaitCondition>
#include <atomic>

class AudioSession final : public QThread
{
    Q_OBJECT
public:
    explicit AudioSession(const JingleAudioOffer &offer, bool sendAudio, bool sendVideo,
                          QObject *parent = nullptr);
    ~AudioSession() override;
    void stop();
    void updateSources(const QString &sdp);
    void setMediaEnabled(bool audioEnabled, bool videoEnabled, quint64 revision = 0);
    void setCameraId(const QString &id);
    void setCameraOrientation(int degrees) { m_cameraOrientation.store(degrees); }

signals:
    void mediaConnectivityChanged(bool connected);
    void answerReady(const QString &sdp);
    void stateChanged(const QString &state);
    void videoFrameReady(const QString &trackId, const QImage &frame);
    void localVideoFrameReady(const QImage &frame);
    void failed(const QString &error);
    void mediaEnabledChanged(bool audioEnabled, bool videoEnabled, quint64 revision);

protected:
    void run() override;

private:
    JingleAudioOffer m_offer;
    bool m_sendAudio = false;
    bool m_sendVideo = false;
    QString m_cameraId;
    QMutex m_mutex;
    QWaitCondition m_stopCondition;
    bool m_stopped = false;
    bool m_audioEnabled = false;
    bool m_videoEnabled = false;
    bool m_controlsChanged = true;
    quint64 m_controlRevision = 0;
    QString m_sourceSdp;
    std::atomic<int> m_cameraOrientation{0};
};
