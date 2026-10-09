#include "meetinglink.h"
#include "appcontroller.h"
#include <QJsonObject>
#include "camerapreviewsession.h"
#include "roomhistory.h"
#include <streamcamera/streamcamera.h>
#include "videoframeprovider.h"

#include <QNetworkReply>
#include <QNetworkRequest>
#include "persistentsettings.h"
#include <QUrlQuery>
#include <QImage>
#include <QDateTime>
#include <QDebug>
#include <QJsonArray>
#include <QUuid>
#include <QNetworkConfiguration>
#include <QHostInfo>
#include <QFutureWatcher>
#include <QtConcurrent/QtConcurrentRun>

AppController::AppController(QObject *parent)
    : QObject(parent), m_sounds(this)
{
    qRegisterMetaType<QImage>("QImage");
    m_displayNameSave.setSingleShot(true);
    m_displayNameSave.setInterval(600);
    connect(&m_displayNameSave, &QTimer::timeout, this, [this]() {
        PersistentSettings settings;
        settings.setValue(QStringLiteral("name"), m_savedName);
    });
    m_displayNameUpdate.setSingleShot(true);
    m_displayNameUpdate.setInterval(500);
    connect(&m_displayNameUpdate, &QTimer::timeout, this, [this]() {
        const QString name = m_savedName.trimmed();
        if (!m_inRoom || name.isEmpty()) return;
        m_displayName = name;
        m_xmpp.setDisplayName(name);
    });
    connect(&m_xmpp, &XmppConnection::conferenceStarted, this, [this](qint64 timestamp) {
        m_conferenceStartedAt = timestamp; emit conferenceStartedAtChanged();
    });
    connect(&m_xmpp, &XmppConnection::pollEventReceived, this,
            [this](const QJsonObject &payload, const QString &sender, const QString &name) {
        if (m_polls.apply(payload, sender, name)) {
            if (m_inRoom && payload.value("type").toString() == "new-poll" && !payload.value("history").toBool()
                    && sender != m_xmpp.localParticipantId()) {
                if (!m_pollsOpen) ++m_unreadPolls;
                m_sounds.play(QStringLiteral("poll"));
            }
            emit pollsChanged();
        }
    });
    connect(&m_xmpp, &XmppConnection::participantDetailsChanged, this, &AppController::participantDetailsChanged);
    connect(&m_xmpp, &XmppConnection::participantDetailsChanged, this, &AppController::pollsChanged);
    connect(&m_xmpp, &XmppConnection::participantsChanged, this, &AppController::participantDetailsChanged);
    connect(&m_xmpp, &XmppConnection::reactionsAvailableChanged, this, &AppController::reactionsAvailableChanged);
    connect(&m_xmpp, &XmppConnection::reactionReceived, this, &AppController::reactionReceived);

    connect(&m_xmpp, &XmppConnection::participantDetailsChanged, this, &AppController::updateParticipantSounds);
    connect(&m_xmpp, &XmppConnection::participantsChanged, this, &AppController::updateParticipantSounds);
    connect(&m_xmpp, &XmppConnection::chatMessageReceived, this,
            [this](const QString &name, const QString &text, const QString &id, bool own, const QString &stamp) {
        const QString key = id.isEmpty() ? QString() : name + '/' + id;
        if (!key.isEmpty() && m_chatIds.contains(key)) return;
        if (!key.isEmpty()) m_chatIds.insert(key);
        QDateTime time = QDateTime::fromString(stamp, Qt::ISODate);
        if (!time.isValid()) time = QDateTime::currentDateTime();
        m_chatMessages << QVariantMap{{QStringLiteral("name"), name}, {QStringLiteral("text"), text},
                                      {QStringLiteral("own"), own}, {QStringLiteral("key"), key},
                                      {QStringLiteral("time"), time.toLocalTime().toString(QStringLiteral("HH:mm"))}};
        if (m_chatMessages.size() > 500) {
            m_chatIds.remove(m_chatMessages.first().toMap().value(QStringLiteral("key")).toString());
            m_chatMessages.removeFirst();
        }
        if (!own && stamp.isEmpty()) {
            if (!m_chatOpen) ++m_unreadMessages;
            if (m_inRoom) m_sounds.play(QStringLiteral("message"));
        }
        emit chatChanged();
    });
    connect(&m_xmpp, &XmppConnection::videoNamesChanged, this, &AppController::remoteVideoNamesChanged);
    PersistentSettings settings;
    m_notificationSoundsEnabled = settings.value(QStringLiteral("notificationSounds"), true).toBool();
    m_sounds.setEnabled(m_notificationSoundsEnabled);
    m_savedServer = settings.value(QStringLiteral("server"),
                                   QStringLiteral("https://meet.omp.ru")).toString();
    m_savedRoom.clear();
    m_savedName = settings.value(QStringLiteral("name"), QStringLiteral("Участник")).toString();
    setCameraIndex(settings.value(QStringLiteral("cameraIndex"), 0).toInt());
    connect(&m_xmpp, &XmppConnection::statusChanged, this, &AppController::setStatus);
    connect(&m_xmpp, &XmppConnection::mediaSessionStarting, this, [this]() {
        m_mediaSessionStarting = true;
        stopPreview();
    });
    connect(&m_xmpp, &XmppConnection::mediaStopped, this, [this]() {
        clearLocalVideo();
        m_remoteVideoSources.clear();
        m_lastVideoFrames.clear();
        if (m_videoFrameProvider) m_videoFrameProvider->clearRemoteFrames();
        emit remoteVideoSourcesChanged();
        m_mediaSessionStarting = false;
        m_mediaReady = false;
        m_microphoneBusy = false;
        m_cameraBusy = false;
        emit mediaControlsChanged();
    });
    connect(&m_xmpp, &XmppConnection::mediaEnabledChanged, this,
            [this](bool audioEnabled, bool videoEnabled) {
        if (!m_inRoom) return;
        m_microphoneEnabled = audioEnabled;
        m_cameraEnabled = videoEnabled && !m_screenSharing;
        m_desiredMicrophone = audioEnabled;
        if (!m_screenSharing) m_desiredCamera = videoEnabled;
        else if (!videoEnabled) {
            m_screenSharing = false;
            m_xmpp.setScreenSharing(false);
            m_xmpp.setCameraId(m_selectedCameraId);
            emit connectionFailed(tr("Не удалось запустить трансляцию экрана."));
            m_xmpp.setMediaEnabled(audioEnabled, m_desiredCamera);
        }
        if (!videoEnabled) clearLocalVideo();
        m_mediaReady = true;
        m_microphoneBusy = false;
        m_cameraBusy = false;
        emit mediaControlsChanged();
    });
    connect(&m_xmpp, &XmppConnection::participantsChanged, this,
            [this](const QStringList &participants) {
        m_participants = participants;
        emit participantsChanged();
    });
    connect(&m_xmpp, &XmppConnection::waitingForOrganizerChanged, this, [this](bool waiting) {
        m_waitingForOrganizer = waiting;
        emit waitingForOrganizerChanged();
    });
    connect(&m_xmpp, &XmppConnection::connected, this, [this](const QString &) {
        m_polls.setOwnId(m_xmpp.localParticipantId());
        emit pollsChanged();
        setInRoom(true);
        m_sounds.play(QStringLiteral("connected"));
        setBusy(false);
        PersistentSettings settings;
        RoomHistory(settings).visit(m_currentServer, m_room);
        emit roomHistoryChanged();
    });
    connect(&m_xmpp, &XmppConnection::failed, this, [this](const QString &reason) {
        m_sounds.play(QStringLiteral("disconnected"));
        setCanRetry(true);
        setBusy(false);
        setInRoom(false);
        emit connectionFailed(reason);
    });
    connect(&m_xmpp, &XmppConnection::disconnected, this, [this]() {
        if (m_inRoom) m_sounds.play(QStringLiteral("disconnected"));
        if (m_inRoom) setCanRetry(true);
        setBusy(false);
        setInRoom(false);
    });
    connect(&m_xmpp, &XmppConnection::videoFrameReady, this,
            [this](const QString &id, const QImage &frame) {
        if (!m_inRoom || !m_videoFrameProvider) return;
        const QString key = QStringLiteral("remote-") + QString::fromLatin1(id.toUtf8().toHex());
        m_videoFrameProvider->setFrame(key, frame);
        m_lastVideoFrames[key] = QDateTime::currentMSecsSinceEpoch();
        if (!m_remoteVideoSources.contains(key)) {
            m_remoteVideoSources << key;
            emit remoteVideoSourcesChanged();
        }
        ++m_videoFrameNumber;
        emit videoFrameNumberChanged();
    });
    m_videoExpiry.setInterval(1000);
    connect(&m_xmpp, &XmppConnection::videoSourceRemoved, this, [this](const QString &id) {
        const QString key = QStringLiteral("remote-") + QString::fromLatin1(id.toUtf8().toHex());
        m_lastVideoFrames.remove(key);
        if (m_videoFrameProvider) m_videoFrameProvider->setFrame(key, QImage());
        if (m_remoteVideoSources.removeAll(key)) emit remoteVideoSourcesChanged();
    });
    connect(&m_videoExpiry, &QTimer::timeout, this, [this]() {
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        const QStringList sources = m_remoteVideoSources;
        for (const QString &key : sources) {
            if (now - m_lastVideoFrames.value(key) < 10000) continue;
            m_remoteVideoSources.removeAll(key);
            m_lastVideoFrames.remove(key);
            if (m_videoFrameProvider) m_videoFrameProvider->setFrame(key, QImage());
            emit remoteVideoSourcesChanged();
        }
    });
    m_videoExpiry.start();
    setStatus(QStringLiteral("Введите сервер и комнату для подключения."));
    connect(&m_xmpp, &XmppConnection::localVideoFrameReady, this,
            [this](const QImage &frame) {
        if (!m_inRoom || (!m_cameraEnabled && !m_screenSharing) || !m_videoFrameProvider) return;
        m_videoFrameProvider->setLocalFrame(frame);
        ++m_localVideoFrameNumber;
        emit localVideoFrameNumberChanged();
    });
}

void AppController::connectToRoom(const QString &server, const QString &room,
                                 const QString &displayName, bool receiveAudio,
                                 bool sendAudio, bool receiveVideo, bool sendVideo,
                                 const QString &username, const QString &password)
{
    if (m_busy)
        return;

    const QUrl input(server.trimmed());
    const QString normalizedRoom = room.trimmed();
    const QString normalizedName = displayName.trimmed();
    if (!input.isValid() || input.host().isEmpty()
            || (input.scheme() != QStringLiteral("https")
                && input.scheme() != QStringLiteral("http"))) {
        setStatus(QStringLiteral("Укажите адрес сервера в формате https://server.example."));
        return;
    }
    if (normalizedRoom.isEmpty() || normalizedName.isEmpty()) {
        setStatus(QStringLiteral("Заполните название комнаты и отображаемое имя."));
        return;
    }

    if (!username.trimmed().isEmpty() && password.isEmpty()) {
        setStatus(QStringLiteral("Введите пароль учётной записи."));
        return;
    }
    m_authUsername = username.trimmed();
    m_authPassword = password;
    QUrl configUrl = input;
    configUrl.setPath(input.path().isEmpty() || input.path() == QStringLiteral("/")
                      ? QStringLiteral("/config.js")
                      : input.path() + QStringLiteral("/config.js"));
    configUrl.setQuery(QUrlQuery());
    configUrl.setFragment(QString());
    setCanRetry(false);
    m_handRaised = false;
    emit handRaisedChanged();
    m_polls.clear();
    m_unreadPolls = 0;
    emit pollsChanged();
    m_chatMessages.clear();
    m_chatIds.clear();
    m_unreadMessages = 0;
    emit chatChanged();
    m_room = normalizedRoom;
    m_currentServer = input.toString();
    m_displayName = normalizedName;
    setInRoom(false);
    Q_UNUSED(receiveAudio);
    Q_UNUSED(receiveVideo);
    m_receiveAudio = true;
    m_sendAudio = true;
    const bool videoRequested = true;
    if (m_receiveVideo != videoRequested) {
        m_receiveVideo = videoRequested;
        emit videoRequestedChanged();
    }
    m_sendVideo = true;
    m_microphoneEnabled = sendAudio;
    m_cameraEnabled = sendVideo;
    m_desiredMicrophone = sendAudio;
    m_desiredCamera = sendVideo;
    m_mediaReady = false;
    m_microphoneBusy = false;
    m_cameraBusy = false;
    emit mediaControlsChanged();
    m_videoFrameNumber = 0;
    clearLocalVideo();
    emit videoFrameNumberChanged();
    PersistentSettings settings;
    settings.setValue(QStringLiteral("server"), input.toString());
    settings.setValue(QStringLiteral("room"), normalizedRoom);
    settings.setValue(QStringLiteral("name"), normalizedName);
    const quint64 requestId = ++m_requestId;

    setBusy(true);
    setStatus(QStringLiteral("Обновляю DNS адрес %1…").arg(input.host()));
    auto *lookup = new QFutureWatcher<QHostInfo>(this);
    auto *dnsTimeout = new QTimer(lookup);
    dnsTimeout->setSingleShot(true);
    dnsTimeout->setInterval(20000);
    connect(dnsTimeout, &QTimer::timeout, this, [this, requestId]() {
        if (requestId != m_requestId) return;
        ++m_requestId;
        setCanRetry(true);
        setBusy(false);
        setStatus(QStringLiteral("DNS сервер не ответил за 20 секунд. Повторите подключение."));
    });
    connect(lookup, &QFutureWatcher<QHostInfo>::finished, this,
            [this, lookup, dnsTimeout, configUrl, requestId]() {
        dnsTimeout->stop();
        const QHostInfo resolved = lookup->result();
        lookup->deleteLater();
        if (requestId != m_requestId) return;
        QStringList addresses;
        for (const auto &address : resolved.addresses()) addresses << address.toString();
        qWarning() << "Jitsi DNS:" << configUrl.host() << addresses << resolved.errorString();
        if (resolved.error() != QHostInfo::NoError || addresses.isEmpty()) {
            setCanRetry(true);
            setBusy(false);
            setStatus(QStringLiteral("Не удалось обновить DNS: %1").arg(resolved.errorString()));
            return;
        }
        setStatus(QStringLiteral("Проверяю конфигурацию %1…").arg(configUrl.host()));
        QNetworkRequest request(configUrl);
        request.setAttribute(QNetworkRequest::FollowRedirectsAttribute, true);
        request.setRawHeader("Accept", "application/javascript, text/javascript, */*");
        // Recreate the HTTP worker and its resolved host state for every attempt.
        QNetworkAccessManager *network = new QNetworkAccessManager(this);
        network->setConfiguration(QNetworkConfiguration());
        network->setNetworkAccessible(QNetworkAccessManager::Accessible);
        QNetworkReply *reply = network->get(request);
        connect(reply, &QNetworkReply::finished, network, &QObject::deleteLater);
        m_activeReply = reply;
        QTimer *configTimeout = new QTimer(reply);
        configTimeout->setSingleShot(true);
        configTimeout->setInterval(20000);
        connect(configTimeout, &QTimer::timeout, this, [this, reply, requestId]() {
            if (requestId != m_requestId || m_activeReply != reply) return;
            ++m_requestId;
            m_activeReply = nullptr;
            reply->abort();
            setCanRetry(true);
            setBusy(false);
            setStatus(QStringLiteral("Сервер не ответил на запрос config.js за 20 секунд. Проверьте интернет и повторите подключение."));
        });
        connect(reply, &QNetworkReply::finished, configTimeout, &QTimer::stop);
        configTimeout->start();
        connect(reply, &QNetworkReply::finished, this, [this, reply, requestId]() {
            if (requestId != m_requestId) {
                reply->deleteLater();
                return;
            }
            const QByteArray body = reply->readAll();
            const QNetworkReply::NetworkError networkError = reply->error();
            const QString networkErrorText = reply->errorString();
            reply->deleteLater();
            if (m_activeReply == reply)
                m_activeReply = nullptr;
            if (requestId != m_requestId)
                return;
            if (networkError != QNetworkReply::NoError) {
                setCanRetry(true);
                setBusy(false);
                setStatus(QStringLiteral("Не удалось получить config.js: %1").arg(networkErrorText));
                return;
            }

            ServerConfig config;
            QString parseError;
            if (!ServerConfig::fromScript(QString::fromUtf8(body), &config, &parseError)) {
                setBusy(false);
                setStatus(parseError);
                return;
            }

            emit serverReady(config.domain, config.websocketUrl.toString());
            m_xmpp.connectAsGuest(config, m_room, m_displayName,
                                  m_receiveAudio, m_microphoneEnabled, m_receiveVideo, m_cameraEnabled,
                                  m_authUsername, m_authPassword);
            m_authPassword.clear();
        });
    });
    dnsTimeout->start();
    // fromName performs a fresh system lookup and replaces Qt's cached answer.
    const QString host = input.host();
    lookup->setFuture(QtConcurrent::run([host]() {
        return QHostInfo::fromName(host);
    }));
}

void AppController::cancel()
{
    setCanRetry(false);
    ++m_requestId;
    m_xmpp.disconnectFromServer();
    if (m_activeReply) {
        m_activeReply->abort();
        m_activeReply = nullptr;
    }
    setBusy(false);
    setInRoom(false);
    setStatus(QStringLiteral("Подключение отменено."));
}

void AppController::leaveRoom()
{
    if (!m_inRoom)
        return;
    setCanRetry(false);
    ++m_requestId;
    m_xmpp.disconnectFromServer();
    setBusy(false);
    setInRoom(false);
    m_videoFrameNumber = 0;
    emit videoFrameNumberChanged();
    setStatus(QStringLiteral("Вы вышли из конференции."));
}

void AppController::setVideoFrameProvider(VideoFrameProvider *provider)
{
    m_videoFrameProvider = provider;
}

void AppController::clearLocalVideo()
{
    m_localVideoFrameNumber = 0;
    if (m_videoFrameProvider) m_videoFrameProvider->setLocalFrame(QImage());
    emit localVideoFrameNumberChanged();
}

void AppController::toggleMicrophone()
{
    if (!m_inRoom || !m_sendAudio || !microphoneControlReady()) return;
    m_desiredMicrophone = !m_microphoneEnabled;
    m_microphoneBusy = m_mediaReady;
    if (!m_mediaReady) m_microphoneEnabled = m_desiredMicrophone;
    emit mediaControlsChanged();
    m_xmpp.setMediaEnabled(m_desiredMicrophone, m_screenSharing || m_desiredCamera);
}

void AppController::toggleCamera()
{
    if (!m_inRoom || !m_sendVideo || !cameraControlReady()) return;
    m_desiredCamera = !m_cameraEnabled;
    m_cameraBusy = m_mediaReady;
    if (!m_mediaReady) m_cameraEnabled = m_desiredCamera;
    emit mediaControlsChanged();
    m_xmpp.setMediaEnabled(m_desiredMicrophone, m_screenSharing || m_desiredCamera);
}

void AppController::toggleScreenSharing()
{
    if (!screenControlReady()) return;
    QString sourceId = m_selectedCameraId;
    if (!m_screenSharing) {
        auto *manager = StreamCameraManager();
        bool found = false;
        for (int i = 0; i < manager->getNumberOfCameras(); ++i) {
            Aurora::StreamCamera::CameraInfo info;
            if (manager->getCameraInfo(i, info) && info.facing == Aurora::StreamCamera::CameraFacing::Screen) {
                sourceId = QString::fromStdString(info.id);
                found = true;
                break;
            }
        }
        if (!found) {
            emit connectionFailed(tr("Захват экрана недоступен. Проверьте разрешение на запись экрана."));
            return;
        }
    }
    m_screenSharing = !m_screenSharing;
    m_cameraEnabled = false;
    m_cameraBusy = true;
    clearLocalVideo();
    m_xmpp.setScreenSharing(m_screenSharing);
    m_xmpp.setCameraId(sourceId);
    m_xmpp.setMediaEnabled(m_desiredMicrophone, m_screenSharing || m_desiredCamera);
    emit mediaControlsChanged();
}

void AppController::setCameraOrientation(int degrees)
{
    if (degrees == 0 || degrees == 90 || degrees == 180 || degrees == 270) {
        m_cameraDegrees = degrees;
        if (m_preview) m_preview->setOrientation(degrees);
        m_xmpp.setCameraOrientation(degrees);
    }
}

void AppController::setStatus(const QString &status)
{
    if (m_status == status)
        return;
    m_status = status;
    qWarning() << "Jitsi status:" << status;
    emit statusChanged();
}

void AppController::setBusy(bool busy)
{
    if (m_busy == busy)
        return;
    if (busy) stopPreview();
    m_busy = busy;
    emit busyChanged();
}

void AppController::setInRoom(bool inRoom)
{
    if (m_inRoom == inRoom)
        return;
    m_inRoom = inRoom;
    if (!inRoom) m_displayNameUpdate.stop();
    m_conferenceStartedAt = 0; emit conferenceStartedAtChanged();
    if (!inRoom) {
        m_screenSharing = false;
        m_xmpp.setScreenSharing(false);
        m_xmpp.setCameraId(m_selectedCameraId);
        clearLocalVideo();
        m_remoteVideoSources.clear();
        m_lastVideoFrames.clear();
        if (m_videoFrameProvider) m_videoFrameProvider->clearRemoteFrames();
        emit remoteVideoSourcesChanged();
        m_mediaSessionStarting = false;
        m_mediaReady = false;
        m_microphoneBusy = false;
        m_cameraBusy = false;
    }
    emit mediaControlsChanged();
    emit reactionsAvailableChanged();
    emit inRoomChanged();
}

void AppController::setCameraIndex(int index)
{
    if (m_busy || (m_inRoom && !cameraControlReady())) return;
    auto *manager = StreamCameraManager();
    int visibleIndex = 0;
    for (int i = 0; i < manager->getNumberOfCameras(); ++i) {
        Aurora::StreamCamera::CameraInfo info;
        if (!manager->getCameraInfo(i, info) || info.facing == Aurora::StreamCamera::CameraFacing::Screen) continue;
        if (visibleIndex++ == index) {
            const QString id = QString::fromStdString(info.id);
            if (id == m_selectedCameraId) return;
            m_selectedCameraId = id;
            m_cameraIndex = index;
            m_xmpp.setCameraId(id);
            if (m_preview) m_preview->setCameraId(id);
            if (m_inRoom) {
                m_cameraBusy = true;
                emit mediaControlsChanged();
                m_xmpp.setMediaEnabled(m_desiredMicrophone, m_screenSharing || m_desiredCamera);
            }
            PersistentSettings settings;
            settings.setValue(QStringLiteral("cameraIndex"), index);
            emit cameraIndexChanged();
            return;
        }
    }
}

QStringList AppController::cameraNames() const
{
    QStringList names;
    auto *manager = StreamCameraManager();
    for (int i = 0; i < manager->getNumberOfCameras(); ++i) {
        Aurora::StreamCamera::CameraInfo info;
        if (!manager->getCameraInfo(i, info) || info.facing == Aurora::StreamCamera::CameraFacing::Screen) continue;
        names << ((info.facing == Aurora::StreamCamera::CameraFacing::Front)
            ? tr("Фронтальная") : tr("Задняя")) + " (" + QString::fromStdString(info.id) + ")";
    }
    return names;
}

QVariantMap AppController::remoteVideoNames() const
{
    QVariantMap names;
    const auto tracks = m_xmpp.videoNames();
    for (auto it = tracks.cbegin(); it != tracks.cend(); ++it)
        names[QStringLiteral("remote-") + QString::fromLatin1(it.key().toUtf8().toHex())] = it.value();
    return names;
}

void AppController::setCanRetry(bool retry)
{
    if (m_canRetry == retry) return;
    m_canRetry = retry;
    emit canRetryChanged();
}

void AppController::toggleHand()
{
    if (!m_inRoom) return;
    m_handRaised = !m_handRaised;
    if (m_handRaised) m_sounds.play(QStringLiteral("hand"));
    m_xmpp.setHandRaised(m_handRaised);
    emit handRaisedChanged();
}

void AppController::setChatOpen(bool open)
{
    m_chatOpen = open;
    if (open && m_unreadMessages) {
        m_unreadMessages = 0;
        emit chatChanged();
    }
}

void AppController::setPollsOpen(bool open)
{
    m_pollsOpen = open;
    if (open && m_unreadPolls) { m_unreadPolls = 0; emit pollsChanged(); }
}

AppController::~AppController()
{
    flushDisplayName();
    m_displayNameUpdate.stop();
    m_videoExpiry.stop();
    ++m_requestId;
    if (m_activeReply) {
        disconnect(m_activeReply, nullptr, this, nullptr);
        m_activeReply->abort();
        m_activeReply = nullptr;
    }
    // Stop callbacks before members are destroyed; XmppConnection emits during cleanup.
    disconnect(&m_xmpp, nullptr, this, nullptr);
    m_xmpp.disconnectFromServer();
    stopPreview();
    m_videoFrameProvider = nullptr;
}

void AppController::stopPreview()
{
    if (!m_preview) return;
    CameraPreviewSession *preview = m_preview;
    m_preview = nullptr;
    disconnect(preview, nullptr, this, nullptr);
    preview->stop();
    preview->wait();
    preview->deleteLater();
    clearLocalVideo();
    emit cameraPreviewActiveChanged();
}

void AppController::setPreviewEnabled(bool enabled)
{
    if (!enabled || m_busy || (m_inRoom && m_mediaSessionStarting)) { stopPreview(); return; }
    if (m_preview) return;
    auto *preview = new CameraPreviewSession(m_selectedCameraId, this);
    m_preview = preview;
    preview->setOrientation(m_cameraDegrees);
    connect(preview, &CameraPreviewSession::frameReady, this, [this, preview](const QImage &frame) {
        if (m_preview != preview || m_busy || (m_inRoom && m_mediaSessionStarting) || !m_videoFrameProvider) return;
        m_videoFrameProvider->setLocalFrame(frame);
        ++m_localVideoFrameNumber;
        emit localVideoFrameNumberChanged();
    });
    connect(preview, &CameraPreviewSession::failed, this, [this, preview](const QString &error) {
        if (m_preview != preview) return;
        stopPreview();
        setStatus(error);
    });
    preview->start();
    emit cameraPreviewActiveChanged();
}

void AppController::saveDisplayName(const QString &name)
{
    if (m_savedName == name) return;
    m_savedName = name;
    m_displayNameSave.start();
    emit savedNameChanged();
    if (m_inRoom) m_displayNameUpdate.start();
}

void AppController::flushDisplayName()
{
    if (!m_displayNameSave.isActive()) return;
    m_displayNameSave.stop();
    PersistentSettings settings;
    settings.setValue(QStringLiteral("name"), m_savedName);
}

QVariantList AppController::roomHistory() const
{
    PersistentSettings settings;
    return RoomHistory(settings).rooms();
}

void AppController::removeRoom(const QString &server, const QString &room)
{
    PersistentSettings settings;
    RoomHistory(settings).remove(server,room);
    emit roomHistoryChanged();
}

void AppController::toggleFavorite(const QString &server, const QString &room)
{
    PersistentSettings settings;
    RoomHistory(settings).toggleFavorite(server, room);
    emit roomHistoryChanged();
}

bool AppController::isFavorite(const QString &server, const QString &room) const
{
    PersistentSettings settings;
    return RoomHistory(settings).isFavorite(server, room);
}

bool AppController::createPoll(const QString &question, const QStringList &answers)
{
    if (!m_inRoom || question.trimmed().isEmpty() || question.size() > 500 || answers.size() < 2 || answers.size() > 32) return false;
    QJsonArray options;
    for (const auto &answer : answers) {
        if (answer.trimmed().isEmpty() || answer.size() > 200) return false;
        options.append(answer.trimmed());
    }
    const QJsonObject payload{{"type", "new-poll"}, {"pollId", QUuid::createUuid().toString().remove('{').remove('}')},
                              {"question", question.trimmed()}, {"answers", options}};
    if (!m_xmpp.sendPollMessage(payload)) return false;
    m_polls.apply(payload, m_xmpp.localParticipantId(), m_savedName);
    emit pollsChanged();
    return true;
}
bool AppController::votePoll(const QString &id, const QVariantList &answers)
{
    if (!m_inRoom || !m_polls.contains(id) || answers.size() != m_polls.answerCount(id)) return false;
    QJsonArray choices;
    for (const auto &answer : answers) choices.append(answer.toBool());
    const QJsonObject payload{{"type", "answer-poll"}, {"pollId", id}, {"answers", choices}};
    if (!m_xmpp.sendPollMessage(payload)) return false;
    m_polls.apply(payload, m_xmpp.localParticipantId(), m_savedName);
    emit pollsChanged();
    return true;
}

QVariantList AppController::polls() const
{
    auto polls = m_polls.polls();
    const auto participants = m_xmpp.participantDetails();
    for (int i = 0; i < polls.size(); ++i) {
        auto poll = polls[i].toMap();
        for (const auto &value : participants) {
            const auto participant = value.toMap();
            if (participant.value("id").toString().section('/', 1) == poll.value("creatorId").toString()) {
                poll["creatorName"] = participant.value("name"); break;
            }
        }
        polls[i] = poll;
    }
    return polls;
}

void AppController::setNotificationSoundsEnabled(bool enabled)
{
    if (m_notificationSoundsEnabled == enabled) return;
    m_notificationSoundsEnabled = enabled;
    m_sounds.setEnabled(enabled);
    PersistentSettings().setValue(QStringLiteral("notificationSounds"), enabled);
    emit notificationSoundsEnabledChanged();
}

void AppController::updateParticipantSounds()
{
    QMap<QString, bool> current;
    for (const auto &entry : m_xmpp.participantDetails()) {
        const auto peer = entry.toMap();
        if (peer.value("own").toBool()) continue;
        const auto id = peer.value("id").toString();
        const bool raised = peer.value("handRaised").toBool();
        current[id] = raised;
        if (!m_inRoom || !m_xmpp.isConnected()) continue;
        if (!m_peerHands.contains(id)) m_sounds.play(QStringLiteral("join"));
        else if (raised && !m_peerHands.value(id)) m_sounds.play(QStringLiteral("hand"));
    }
    if (m_inRoom && m_xmpp.isConnected()) {
        for (auto it = m_peerHands.cbegin(); it != m_peerHands.cend(); ++it)
            if (!current.contains(it.key())) m_sounds.play(QStringLiteral("leave"));
    }
    m_peerHands = current;
}

int AppController::videoQuality() const
{
    return qBound(0, PersistentSettings().value("videoQuality", 1).toInt(), 2);
}
void AppController::setVideoQuality(int quality)
{
    if (m_inRoom || m_busy || quality < 0 || quality > 2 || videoQuality() == quality) return;
    PersistentSettings().setValue("videoQuality", quality);
    setPreviewEnabled(false);
    emit videoQualityChanged();
}

QVariantMap AppController::parsePastedMeetingLink(const QString &uri) const
{
    MeetingLink link;
    if (!MeetingLink::parsePasted(uri, &link)) return {};
    return {{QStringLiteral("server"), link.server}, {QStringLiteral("room"), link.room}};
}

bool AppController::openMeetingLink(const QString &uri)
{
    if (m_inRoom || m_busy) {
        emit connectionFailed(tr("Сначала завершите текущую конференцию"));
        return false;
    }
    QStringList servers{"https://meet.omp.ru", "http://meet.omp.ru", "https://jitsi.omp.ru", "http://jitsi.omp.ru"};
    const QString saved = MeetingLink::normalizeServer(PersistentSettings().value("server", "https://meet.omp.ru").toString());
    if (!saved.isEmpty() && !servers.contains(saved)) servers << saved;
    MeetingLink link;
    if (!MeetingLink::parse(uri, &link, servers)) {
        emit connectionFailed(tr("Не удалось распознать ссылку встречи. Укажите сервер и комнату вручную."));
        return false;
    }
    emit meetingLinkReceived(link.server, link.room);
    return true;
}
