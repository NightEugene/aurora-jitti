#include "audiosession.h"
#include "audioanswerprobe.h"

#include <QMutexLocker>
#include <QDebug>

AudioSession::AudioSession(const JingleAudioOffer &offer, bool sendAudio, bool sendVideo,
                           QObject *parent)
    : QThread(parent), m_offer(offer), m_sendAudio(sendAudio), m_sendVideo(sendVideo),
      m_audioEnabled(sendAudio), m_videoEnabled(sendVideo)
{
}

AudioSession::~AudioSession()
{
    stop();
    wait();
}

void AudioSession::stop()
{
    QMutexLocker lock(&m_mutex);
    m_stopped = true;
    m_stopCondition.wakeAll();
}

void AudioSession::run()
{
    QString answer, error;
    bool initialAudioEnabled, initialVideoEnabled;
    QString initialCameraId;
    {
        QMutexLocker lock(&m_mutex);
        initialAudioEnabled = m_audioEnabled;
        initialVideoEnabled = m_videoEnabled;
        initialCameraId = m_cameraId;
    }
    std::function<bool(const QString &)> updateSources;
    const bool ok = AudioAnswerProbe::createAnswer(m_offer, &answer, &error,
        [this](const QString &sdp) { emit answerReady(sdp); },
        {},
        [this](const QString &state) { emit stateChanged(state); },
        m_sendAudio,
        [this](const QString &id, const QImage &frame) { emit videoFrameReady(id, frame); },
        m_sendVideo,
        [this, &updateSources](const std::function<bool(bool, bool)> &apply) {
            QMutexLocker lock(&m_mutex);
            while (!m_stopped) {
                if (!m_sourceSdp.isEmpty()) {
                    const QString sdp = m_sourceSdp;
                    m_sourceSdp.clear();
                    lock.unlock();
                    if (!updateSources || !updateSources(sdp))
                        emit stateChanged(QStringLiteral("Не удалось обновить источники участников."));
                    lock.relock();
                    continue;
                }
                if (!m_controlsChanged) {
                    m_stopCondition.wait(&m_mutex);
                    continue;
                }
                const quint64 revision = m_controlRevision;
                const bool audioEnabled = m_audioEnabled;
                const bool videoEnabled = m_videoEnabled;
                m_controlsChanged = false;
                lock.unlock();
                const bool applied = apply(audioEnabled, videoEnabled);
                qWarning() << "Jitsi media: controls applied; microphone" << audioEnabled
                           << "camera" << (videoEnabled && applied);
                emit mediaEnabledChanged(audioEnabled, videoEnabled && applied, revision);
                if (!applied)
                    emit stateChanged(QStringLiteral("Не удалось повторно включить камеру."));
                lock.relock();
            }
        },
        [this](const QImage &frame) { emit localVideoFrameReady(frame); },
        [this]() { return m_cameraOrientation.load(); }, initialCameraId,
        [&updateSources](const std::function<bool(const QString &)> &apply) { updateSources = apply; },
        [this](bool connected) { emit mediaConnectivityChanged(connected); },
        initialAudioEnabled, initialVideoEnabled,
        [this]() { QMutexLocker lock(&m_mutex); return m_cameraId; });
    if (!ok)
        emit failed(error);
}

void AudioSession::setMediaEnabled(bool audioEnabled, bool videoEnabled, quint64 revision)
{
    QMutexLocker lock(&m_mutex);
    m_controlRevision = revision;
    m_audioEnabled = audioEnabled && m_sendAudio;
    m_videoEnabled = videoEnabled && m_sendVideo;
    m_controlsChanged = true;
    m_stopCondition.wakeAll();
}

void AudioSession::updateSources(const QString &sdp)
{
    QMutexLocker lock(&m_mutex);
    m_sourceSdp = sdp;
    m_stopCondition.wakeAll();
}

void AudioSession::setCameraId(const QString &id)
{
    QMutexLocker lock(&m_mutex);
    m_cameraId = id;
}
