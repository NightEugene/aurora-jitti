#include "xmppconnection.h"
#include "audiosession.h"
#include "jingleaudioanswer.h"

#include <QDomDocument>
#include <QDomElement>
#include <QDebug>
#include <QUrl>
#include <QUuid>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QDateTime>
#include <QRegularExpression>

namespace {
const QString kFraming = QStringLiteral("urn:ietf:params:xml:ns:xmpp-framing");
const QString kSasl = QStringLiteral("urn:ietf:params:xml:ns:xmpp-sasl");
const QString kBind = QStringLiteral("urn:ietf:params:xml:ns:xmpp-bind");

QString escaped(const QString &value)
{
    return value.toHtmlEscaped();
}
QString occupantKey(const QString &jid)
{
    return jid.section('/', 0, 0).toLower() + '/' + jid.section('/', 1);
}
}

XmppConnection::XmppConnection(QObject *parent)
    : QObject(parent)
{
    m_timeout.setSingleShot(true);
    m_timeout.setInterval(20000);
    connect(&m_timeout, &QTimer::timeout, this, [this]() {
        fail(QStringLiteral("Время ожидания ответа XMPP сервера истекло."));
    });
    m_focusRetry.setSingleShot(true);
    m_mediaLossTimeout.setSingleShot(true);
    m_mediaLossTimeout.setInterval(5000);
    connect(&m_mediaLossTimeout, &QTimer::timeout, this, [this]() {
        if (m_state == State::Connected && m_audio)
            fail(QStringLiteral("Медиасвязь потеряна. Повторите подключение через текущую сеть."));
    });
    connect(&m_focusRetry, &QTimer::timeout, this, [this]() {
        if (m_state == State::RequestingFocus)
            sendFocusRequest();
    });
}

XmppConnection::~XmppConnection()
{
    disconnectFromServer();
    m_videoMutedParticipants.clear();
    m_participantStates.clear();
    m_handRaisedTimestamp = 0;
    emit participantDetailsChanged();
}

void XmppConnection::connectAsGuest(const ServerConfig &config, const QString &room,
                                    const QString &displayName, bool receiveAudio,
                                    bool sendAudio, bool receiveVideo, bool sendVideo,
                                    const QString &username, const QString &password)
{
    disconnectFromServer();
    m_participantStates.clear();
    m_videoMutedParticipants.clear();
    m_preferredVideoTrack.clear();
    m_handRaisedTimestamp = 0;
    m_videoCodec = QStringLiteral("vp8");
    emit participantDetailsChanged();
    m_config = config;
    m_username = username.trimmed();
    m_password = password;
    m_authDomain = m_username.isEmpty()
        ? (config.anonymousDomain.isEmpty() ? config.domain : config.anonymousDomain)
        : (config.authDomain.isEmpty() ? config.domain : config.authDomain);
    if (m_username.contains(QLatin1Char('@'))) {
        m_authDomain = m_username.section(QLatin1Char('@'), 1);
        m_username = m_username.section(QLatin1Char('@'), 0, 0);
    }
    m_room = room.trimmed();
    m_displayName = displayName.trimmed();
    m_receiveAudio = receiveAudio;
    m_sendAudio = true;
    m_receiveVideo = receiveVideo;
    m_sendVideo = true;
    m_audioEnabled = sendAudio;
    m_videoEnabled = sendVideo;
    m_screenSharing = false;
    m_boundJid.clear();
    m_acceptId.clear();
    m_bindId = QStringLiteral("aurora-bind-%1").arg(QUuid::createUuid().toString());
    m_machineUid = QUuid::createUuid().toString().remove('{').remove('}');
    m_state = State::Connecting;

    m_socket = new XmppWebSocket(this);
    connect(m_socket, &XmppWebSocket::opened, this, [this]() {
        m_state = State::WaitingForFeatures;
        sendOpen();
        m_timeout.start();
        emit statusChanged(QStringLiteral("WebSocket открыт; ожидаю XMPP возможности сервера…"));
    });
    connect(m_socket, &XmppWebSocket::textMessageReceived,
            this, &XmppConnection::handleMessage);
    connect(m_socket, &XmppWebSocket::errorOccurred, this,
            [this](const QString &error) {
        if (m_state != State::Disconnected)
            fail(QStringLiteral("Ошибка XMPP WebSocket: %1").arg(error));
    });
    connect(m_socket, &XmppWebSocket::closed, this, [this]() {
        if (m_state != State::Disconnected && m_state != State::Connected)
            fail(QStringLiteral("XMPP сервер закрыл соединение."));
        else if (m_state == State::Connected) {
            stopAudio();
            m_state = State::Disconnected;
            m_participants.clear();
            emit participantsChanged(QStringList());
            emit statusChanged(QStringLiteral("Соединение с XMPP сервером закрыто."));
            emit disconnected();
        }
    });

    emit statusChanged(QStringLiteral("Подключаюсь к XMPP серверу %1…").arg(config.websocketUrl.host()));
    m_timeout.start();
    m_socket->open(config.websocketUrl);
}

void XmppConnection::disconnectFromServer()
{
    setWaitingForOrganizer(false);
    stopAudio();
    m_timeout.stop();
    m_focusRetry.stop();
    if (!m_participants.isEmpty()) {
        m_participants.clear();
        emit participantsChanged(QStringList());
    }
    if (m_socket) {
        disconnect(m_socket, nullptr, this, nullptr);
        m_socket->close();
        m_socket->deleteLater();
        m_socket = nullptr;
    }
    m_password.clear();
    m_state = State::Disconnected;
}

void XmppConnection::sendOpen()
{
    if (!m_socket || !m_socket->isOpen())
        return;
    m_socket->sendTextMessage(QStringLiteral(
        "<open xmlns='urn:ietf:params:xml:ns:xmpp-framing' to='%1' version='1.0' xml:lang='en'/>")
        .arg(escaped(m_authDomain)));
}

void XmppConnection::handleMessage(const QString &message)
{
    QDomDocument document;
    QString parseError;
    int errorLine = 0;
    int errorColumn = 0;
    if (!document.setContent(message, true, &parseError, &errorLine, &errorColumn)) {
        fail(QStringLiteral("Некорректный XMPP XML (%1:%2): %3")
             .arg(errorLine).arg(errorColumn).arg(parseError));
        return;
    }

    const QDomElement root = document.documentElement();
    const QString name = root.localName().isEmpty() ? root.tagName() : root.localName();
    if (name == QStringLiteral("open") && m_state == State::Restarting) {
        m_state = State::WaitingForFeatures;
        return;
    }
    if (name == QStringLiteral("features")) {
        handleFeatures(root);
        return;
    }
    if (name == QStringLiteral("success") && m_state == State::Authenticating) {
        handleSaslSuccess();
        return;
    }
    if (name == QStringLiteral("failure") && root.namespaceURI() == kSasl) {
        const QString condition = root.firstChildElement().localName();
        const QString reason = m_username.isEmpty()
                ? QStringLiteral("Гостевой вход отклонён. Включите вход по логину и паролю.")
                : condition == QStringLiteral("not-authorized")
                  ? QStringLiteral("Сервер отклонил логин или пароль.")
                  : QStringLiteral("Сервер отклонил авторизацию: %1").arg(condition);
        fail(reason);
        return;
    }
    if (name == QStringLiteral("iq") && root.attribute(QStringLiteral("id")) == m_bindId) {
        if (root.attribute(QStringLiteral("type")) != QStringLiteral("result")) {
            fail(QStringLiteral("XMPP сервер не подтвердил привязку ресурса."));
            return;
        }
        QDomElement jidElement = root.firstChildElement(QStringLiteral("bind"))
                                      .firstChildElement(QStringLiteral("jid"));
        if (jidElement.isNull()) {
            fail(QStringLiteral("XMPP сервер вернул результат привязки без JID."));
            return;
        }
        m_boundJid = jidElement.text();
        const QString bareJid = m_boundJid.section('/', 0, 0);
        // A stale occupant can survive a network loss until the server times out.
        // Keep the visible nick separate from the unique identity of this session.
        m_occupantJid = QStringLiteral("%1@%2/%3")
                .arg(m_room, m_config.mucDomain, QString(m_machineUid).remove('-'));
        m_state = State::RequestingFocus;
        m_timeout.start();
        emit statusChanged(QStringLiteral("XMPP подключён как %1; запрашиваю конференцию %2…")
                           .arg(bareJid, m_room));
        sendFocusRequest();
        return;
    }
    if (name == QStringLiteral("iq") && m_state == State::RequestingFocus
            && root.attribute(QStringLiteral("id")) == m_focusId) {
        if (root.attribute(QStringLiteral("type")) != QStringLiteral("result")) {
            const auto error = root.firstChildElement(QStringLiteral("error"));
            if (m_username.isEmpty() && !error.firstChildElement(QStringLiteral("not-authorized")).isNull()) {
                setWaitingForOrganizer(true);
                m_timeout.stop();
                emit statusChanged(QStringLiteral("Ожидаем организатора. Вы можете войти по логину и паролю, чтобы начать конференцию."));
                m_focusRetry.start(5000);
                return;
            }
            const QString detail = error.text();
            fail(detail.isEmpty()
                 ? QStringLiteral("Jicofo отклонил запрос конференции.")
                 : QStringLiteral("Jicofo отклонил запрос конференции: %1").arg(detail));
            return;
        }
        const QDomElement conference = root.firstChildElement(QStringLiteral("conference"));
        if (conference.isNull()
                || conference.namespaceURI() != QStringLiteral("http://jitsi.org/protocol/focus")) {
            fail(QStringLiteral("Jicofo вернул ответ без описания конференции."));
            return;
        }
        if (conference.attribute(QStringLiteral("ready")) == QStringLiteral("true")) {
            setWaitingForOrganizer(false);
            m_focusRetry.stop();
            joinRoom();
        } else {
            emit statusChanged(QStringLiteral("Jicofo готовит конференцию %1…").arg(m_room));
            m_focusRetry.start(1000);
        }
        return;
    }
    if (name == QStringLiteral("error")
            && root.namespaceURI() == QStringLiteral("http://etherx.jabber.org/streams")) {
        const QDomElement condition = root.firstChildElement();
        fail(QStringLiteral("Ошибка XMPP потока: %1")
             .arg(condition.localName().isEmpty() ? condition.tagName() : condition.localName()));
        return;
    }
    if (name == QStringLiteral("iq") && root.attribute("id") == QStringLiteral("room-info")
            && m_state == State::Connected) {
        if (root.attribute("type") != QStringLiteral("result")
                || root.attribute("from").compare(m_occupantJid.section('/', 0, 0), Qt::CaseInsensitive) != 0) return;
        const auto fields = root.elementsByTagName(QStringLiteral("field"));
        for (int i = 0; i < fields.size(); ++i) {
            const auto field = fields.at(i).toElement();
            if (field.attribute("var") != QStringLiteral("muc#roominfo_created_timestamp")) continue;
            bool valid = false;
            qint64 timestamp = field.firstChildElement(QStringLiteral("value")).text().toLongLong(&valid);
            if (timestamp < 100000000000LL) timestamp *= 1000;
            if (valid && timestamp > 0 && timestamp <= QDateTime::currentMSecsSinceEpoch()) emit conferenceStarted(timestamp);
        }
        return;
    }
    if (name == QStringLiteral("iq") && m_receiveAudio
            && (m_state == State::JoiningRoom || m_state == State::Connected)) {
        handleAudioIq(root);
        return;
    }
    if (name == QStringLiteral("message") && (m_state == State::JoiningRoom || m_state == State::Connected)) {
        handleChatMessage(root);
        return;
    }
    const QString sender = root.attribute(QStringLiteral("from"));
    if (name == QStringLiteral("presence")
            && (m_state == State::JoiningRoom || m_state == State::Connected))
        updateParticipant(root);
    if (name == QStringLiteral("presence") && m_state == State::JoiningRoom
            && sender.section('/', 0, 0).compare(m_occupantJid.section('/', 0, 0), Qt::CaseInsensitive) == 0
            && sender.section('/', 1) == m_occupantJid.section('/', 1)) {
        bool selfPresence = false;
        for (QDomElement x = root.firstChildElement(); !x.isNull(); x = x.nextSiblingElement()) {
            if (x.namespaceURI() == QStringLiteral("http://jabber.org/protocol/muc#user")) {
                for (QDomElement item = x.firstChildElement(QStringLiteral("status"));
                     !item.isNull(); item = item.nextSiblingElement(QStringLiteral("status"))) {
                    if (item.attribute(QStringLiteral("code")) == QStringLiteral("110"))
                        selfPresence = true;
                }
            }
        }
        if (root.hasAttribute(QStringLiteral("type"))) {
            fail(QStringLiteral("Не удалось войти в комнату: %1")
                 .arg(root.firstChildElement(QStringLiteral("error")).text()));
            return;
        }
        if (selfPresence) {
            m_state = State::Connected;
            m_timeout.stop();
            emit statusChanged(m_receiveAudio
                ? QStringLiteral("Вы вошли в %1. Подключаем звук и видео…")
                      .arg(m_room)
                : QStringLiteral("Конференция %1 готова; вы вошли как «%2». Медиа ещё не подключены.")
                      .arg(m_room, m_displayName));
            emit connected(m_occupantJid);
            m_socket->sendTextMessage(QStringLiteral("<iq xmlns='jabber:client' type='get' id='room-info' to='%1'><query xmlns='http://jabber.org/protocol/disco#info'/></iq>")
                                     .arg(escaped(m_occupantJid.section('/', 0, 0))));
        }
        return;
    }
    if (name == QStringLiteral("close"))
        fail(QStringLiteral("XMPP сервер закрыл поток."));
}

void XmppConnection::updateParticipant(const QDomElement &presence)
{
    const QString sender = presence.attribute(QStringLiteral("from"));
    const QString roomJid = QStringLiteral("%1@%2").arg(m_room, m_config.mucDomain);
    if (sender.section('/', 0, 0).compare(roomJid, Qt::CaseInsensitive) != 0
            || !sender.contains('/') || sender.section('/', 1) == QStringLiteral("focus"))
        return;

    const QString type = presence.attribute(QStringLiteral("type"));
    if (type == QStringLiteral("error"))
        return;
    if (type == QStringLiteral("unavailable")) {
        m_participantStates.remove(sender);
        emit participantDetailsChanged();
        m_videoMutedParticipants.insert(occupantKey(sender));
        removeInactiveVideoSources();
        if (m_participants.remove(sender) > 0) {
            emit participantsChanged(m_participants.values());
            emit videoNamesChanged();
        }
        return;
    }
    if (!type.isEmpty())
        return;

    for (QDomElement child = presence.firstChildElement(); !child.isNull(); child = child.nextSiblingElement()) {
        if (child.localName() != QStringLiteral("videomuted")
                || (child.namespaceURI() != QStringLiteral("http://jitsi.org/jitmeet/video")
                && child.namespaceURI() != QStringLiteral("jabber:client")
                && !child.namespaceURI().isEmpty())) continue;
        if (child.text().trimmed() == QStringLiteral("true"))
            m_videoMutedParticipants.insert(occupantKey(sender));
        else
            m_videoMutedParticipants.remove(occupantKey(sender));
        removeInactiveVideoSources();
    }

    QString displayName;
    for (QDomElement child = presence.firstChildElement(); !child.isNull();
         child = child.nextSiblingElement()) {
        if (child.localName() == QStringLiteral("nick")
                && child.namespaceURI() == QStringLiteral("http://jabber.org/protocol/nick")) {
            displayName = child.text().trimmed();
            break;
        }
    }
    if (displayName.isEmpty())
        displayName = sender.section('/', 1);
    QVariantMap state = m_participantStates.value(sender);
    bool explicitlyMuted = false;
    for (QDomElement child = presence.firstChildElement(); !child.isNull(); child = child.nextSiblingElement()) {
        const QString tag = child.localName();
        if (tag == QStringLiteral("audiomuted")
                && (child.namespaceURI() == QStringLiteral("http://jitsi.org/jitmeet/audio")
                    || child.namespaceURI() == QStringLiteral("jabber:client") || child.namespaceURI().isEmpty()))
            {
            explicitlyMuted = child.text().trimmed() == QStringLiteral("true");
            state[QStringLiteral("microphoneMuted")] = explicitlyMuted;
        }
        if (tag == QStringLiteral("videomuted")
                && (child.namespaceURI() == QStringLiteral("http://jitsi.org/jitmeet/video")
                    || child.namespaceURI() == QStringLiteral("jabber:client") || child.namespaceURI().isEmpty()))
            state[QStringLiteral("cameraMuted")] = child.text().trimmed() == QStringLiteral("true");
        if (tag == QStringLiteral("jitsi_participant_raisedHand"))
            state[QStringLiteral("handRaised")] = child.text().toLongLong() > 0;
    }
    for (QDomElement child = presence.firstChildElement(); !child.isNull(); child = child.nextSiblingElement()) {
        QString avatar;
        bool found = child.localName() == QStringLiteral("avatar-url");
        if (found) avatar = child.text().trimmed();
        if (child.localName() == QStringLiteral("identity")) {
            const auto image = child.firstChildElement(QStringLiteral("user")).firstChildElement(QStringLiteral("avatar"));
            if (!image.isNull()) { found = true; avatar = image.text().trimmed(); }
        }
        if (found) {
            QUrl base = m_config.websocketUrl;
            base.setScheme(QStringLiteral("https")); base.setPath(QStringLiteral("/")); base.setQuery(QString());
            const QUrl url = base.resolved(QUrl(avatar));
            state[QStringLiteral("avatarUrl")] = !avatar.isEmpty() && url.isValid()
                    && (url.scheme() == QStringLiteral("https") || url.scheme() == QStringLiteral("http"))
                    && url.userInfo().isEmpty() ? url.toString() : QString();
        }
    }
    // Modern Jitsi advertises each audio/camera/desktop source in SourceInfo.
    // The legacy audiomuted/videomuted fields are absent in current browsers.
    for (QDomElement child = presence.firstChildElement(); !child.isNull(); child = child.nextSiblingElement()) {
        if (child.localName() != QStringLiteral("SourceInfo")) continue;
        QJsonParseError error;
        const auto document = QJsonDocument::fromJson(child.text().toUtf8(), &error);
        if (error.error != QJsonParseError::NoError || !document.isObject()) continue;
        const auto sources = document.object();
        QVariantMap ownedSources;
        bool audioActive = false, cameraActive = false, videoActive = false;
        const QRegularExpression namePattern(QStringLiteral("^%1-(a[0-9]+|v[0-9]+|audio-[0-9]+|video-[0-9]+)$")
                                            .arg(QRegularExpression::escape(sender.section('/', 1))));
        for (auto it = sources.begin(); it != sources.end(); ++it) {
            const auto match = namePattern.match(it.key());
            if (!match.hasMatch() || !it.value().isObject()) continue;
            const auto info = it.value().toObject();
            const bool muted = info.value(QStringLiteral("muted")).toBool(true);
            ownedSources[it.key()] = info.toVariantMap();
            if (match.captured(1).startsWith('a')) audioActive |= !muted;
            else {
                videoActive |= !muted;
                if (info.value(QStringLiteral("videoType")).toString(QStringLiteral("camera")) == QStringLiteral("camera"))
                    cameraActive |= !muted;
            }
        }
        state[QStringLiteral("sourceInfo")] = ownedSources;
        state[QStringLiteral("microphoneMuted")] = explicitlyMuted || !audioActive;
        state[QStringLiteral("cameraMuted")] = !cameraActive;
        if (videoActive) m_videoMutedParticipants.remove(occupantKey(sender));
        else m_videoMutedParticipants.insert(occupantKey(sender));
    }
    m_participantStates[sender] = state;
    removeInactiveVideoSources();
    emit participantDetailsChanged();
    if (m_participants.value(sender) != displayName) {
        m_participants.insert(sender, displayName);
        emit participantsChanged(m_participants.values());
        emit videoNamesChanged();
    }
}

QString XmppConnection::saslPlainPayload() const
{
    QByteArray payload(1, '\0');
    payload += m_username.toUtf8();
    payload += '\0';
    payload += m_password.toUtf8();
    return QString::fromLatin1(payload.toBase64());
}

void XmppConnection::handleFeatures(const QDomElement &features)
{
    if (m_state == State::Restarting || m_state == State::WaitingForFeatures) {
        bool anonymousAvailable = false;
        bool plainAvailable = false;
        bool bindAvailable = false;
        for (QDomElement child = features.firstChildElement(); !child.isNull();
             child = child.nextSiblingElement()) {
            const QString childName = child.localName().isEmpty() ? child.tagName() : child.localName();
            if (childName == QStringLiteral("mechanisms")) {
                for (QDomElement mechanism = child.firstChildElement(); !mechanism.isNull();
                     mechanism = mechanism.nextSiblingElement()) {
                    if (mechanism.text() == QStringLiteral("ANONYMOUS"))
                        anonymousAvailable = true;
                    if (mechanism.text() == QStringLiteral("PLAIN")) plainAvailable = true;
                }
            }
            if (childName == QStringLiteral("bind"))
                bindAvailable = true;
        }

        if (m_state == State::Restarting || m_state == State::WaitingForFeatures) {
            if (!m_bindId.isEmpty() && bindAvailable && m_state == State::WaitingForFeatures
                    && m_socket && m_socket->property("authenticated").toBool()) {
                sendBind();
            } else if (!m_username.isEmpty()) {
                if (!plainAvailable) {
                    fail(QStringLiteral("Сервер не поддерживает вход по паролю через SASL PLAIN. Возможно, требуется SSO."));
                    return;
                }
                m_state = State::Authenticating;
                m_socket->sendTextMessage(QStringLiteral("<auth xmlns='urn:ietf:params:xml:ns:xmpp-sasl' mechanism='PLAIN'>%1</auth>").arg(saslPlainPayload()));
                emit statusChanged(QStringLiteral("Выполняю вход в учётную запись…"));
            } else if (anonymousAvailable && m_state == State::WaitingForFeatures) {
                m_state = State::Authenticating;
                m_socket->sendTextMessage(QStringLiteral(
                    "<auth xmlns='urn:ietf:params:xml:ns:xmpp-sasl' mechanism='ANONYMOUS'/>") );
                emit statusChanged(QStringLiteral("Пробую гостевую XMPP авторизацию…"));
            } else if (!anonymousAvailable && !bindAvailable) {
                fail(QStringLiteral("Сервер не объявил поддержку гостевого XMPP входа."));
            }
        }
    }
}

void XmppConnection::handleSaslSuccess()
{
    m_timeout.start();
    m_state = State::Restarting;
    m_socket->setProperty("authenticated", true);
    sendOpen();
    m_password.clear();
    emit statusChanged(QStringLiteral("Авторизация принята; обновляю XMPP поток…"));
}

void XmppConnection::sendBind()
{
    m_state = State::Binding;
    m_timeout.start();
    m_socket->sendTextMessage(QStringLiteral(
        "<iq xmlns='jabber:client' type='set' id='%1'><bind xmlns='urn:ietf:params:xml:ns:xmpp-bind'><resource>aurora-jitti</resource></bind></iq>")
        .arg(escaped(m_bindId)));
    emit statusChanged(QStringLiteral("Авторизация прошла; привязываю XMPP ресурс…"));
}

void XmppConnection::setWaitingForOrganizer(bool waiting)
{
    if (m_waitingForOrganizer == waiting) return;
    m_waitingForOrganizer = waiting;
    emit waitingForOrganizerChanged(waiting);
}

void XmppConnection::sendFocusRequest()
{
    if (!m_socket || !m_socket->isOpen() || m_state != State::RequestingFocus)
        return;
    m_focusId = QStringLiteral("aurora-focus-%1").arg(QUuid::createUuid().toString());
    const QString focus = m_config.focusDomain.isEmpty()
            ? QStringLiteral("focus.%1").arg(m_config.domain) : m_config.focusDomain;
    const QString roomJid = QStringLiteral("%1@%2").arg(m_room, m_config.mucDomain);
    m_timeout.start();
    m_socket->sendTextMessage(QStringLiteral(
        "<iq xmlns='jabber:client' to='%1' type='set' id='%2'>"
        "<conference xmlns='http://jitsi.org/protocol/focus' room='%3' machine-uid='%4'/>"
        "</iq>")
        .arg(escaped(focus), escaped(m_focusId), escaped(roomJid), escaped(m_machineUid)));
}

void XmppConnection::joinRoom()
{
    m_state = State::JoiningRoom;
    m_timeout.start();
    sendPresence();
    emit statusChanged(QStringLiteral("Jicofo подтвердил конференцию; вхожу в комнату %1…")
                       .arg(m_room));
}

void XmppConnection::sendPresence()
{
    if (!m_socket || !m_socket->isOpen()) return;
    m_socket->sendTextMessage(presenceXml());
}

QString XmppConnection::presenceXml() const
{
    const QString videoType = m_screenSharing ? QStringLiteral("desktop") : QStringLiteral("camera");
    const QString videoPresence = m_receiveVideo
        ? QStringLiteral("<jitsi_participant_codecType>vp8</jitsi_participant_codecType>"
                         "<videoType xmlns='http://jitsi.org/jitmeet/video'>%1</videoType>").arg(videoType)
        : QString();
    QJsonObject sourceInfo;
    const QString endpoint = m_occupantJid.section('/', 1);
    if (m_sendAudio) sourceInfo.insert(endpoint + QStringLiteral("-a0"), QJsonObject{{"muted", !m_audioEnabled}});
    if (m_sendVideo) sourceInfo.insert(endpoint + QStringLiteral("-v0"), QJsonObject{{"muted", !m_videoEnabled}, {"videoType", videoType}, {"codecType", m_videoCodec}});
    const QString modernPresence = QStringLiteral("<SourceInfo>%1</SourceInfo>")
            .arg(escaped(QString::fromUtf8(QJsonDocument(sourceInfo).toJson(QJsonDocument::Compact))));
    return QStringLiteral(
        "<presence xmlns='jabber:client' to='%1'>"
        "<x xmlns='http://jabber.org/protocol/muc'/>"
        "<nick xmlns='http://jabber.org/protocol/nick'>%2</nick>"
        "<audiomuted xmlns='http://jitsi.org/jitmeet/audio'>%3</audiomuted>"
        "<videomuted xmlns='http://jitsi.org/jitmeet/video'>%4</videomuted>"
        "<jitsi_participant_raisedHand>%6</jitsi_participant_raisedHand>"
        "%5%7</presence>")
        .arg(escaped(m_occupantJid), escaped(m_displayName),
             m_audioEnabled ? QStringLiteral("false") : QStringLiteral("true"),
             m_videoEnabled && !m_screenSharing ? QStringLiteral("false") : QStringLiteral("true"), videoPresence,
             QString::number(m_handRaisedTimestamp), modernPresence);
}

void XmppConnection::setMediaEnabled(bool audioEnabled, bool videoEnabled)
{
    if (m_state != State::Connected) return;
    m_audioEnabled = audioEnabled && m_sendAudio;
    m_videoEnabled = videoEnabled && m_sendVideo;
    if (m_audio) m_audio->setMediaEnabled(m_audioEnabled, m_videoEnabled, ++m_controlRevision);
    else sendPresence();
}

void XmppConnection::setScreenSharing(bool enabled)
{
    m_screenSharing = enabled;
}

void XmppConnection::setCameraOrientation(int degrees)
{
    m_cameraOrientation = degrees;
    if (m_audio) m_audio->setCameraOrientation(degrees);
}

void XmppConnection::fail(const QString &reason)
{
    if (m_state == State::Disconnected)
        return;
    setWaitingForOrganizer(false);
    m_timeout.stop();
    m_focusRetry.stop();
    stopAudio();
    m_state = State::Disconnected;
    if (!m_participants.isEmpty()) {
        m_participants.clear();
        emit participantsChanged(QStringList());
    }
    if (m_socket)
        m_socket->close();
    m_password.clear();
    emit statusChanged(reason);
    emit failed(reason);
}

void XmppConnection::stopAudio()
{
    m_mediaLossTimeout.stop();
    m_controlRevision = 0;
    emit reactionsAvailableChanged();
    m_forwardedSources.clear();
    m_forwardedSourcesKnown = false;
    m_videoSourceNames.clear();
    m_videoOwners.clear();
    m_audioSourceOwners.clear();
    m_audioSourcesKnown = false;
    emit videoNamesChanged();
    if (m_colibri) {
        m_colibri->close();
        m_colibri->deleteLater();
        m_colibri = nullptr;
        emit reactionsAvailableChanged();
    }
    if (!m_audio)
        return;
    AudioSession *audio = m_audio;
    m_audio = nullptr;
    disconnect(audio, nullptr, this, nullptr);
    audio->stop();
    audio->wait();
    audio->deleteLater();
    emit mediaStopped();
}

void XmppConnection::handleAudioIq(const QDomElement &iq)
{
    if (!m_socket || !m_socket->isOpen()) return;
    const QString type = iq.attribute(QStringLiteral("type"));
    const QString id = iq.attribute(QStringLiteral("id"));
    const QString from = iq.attribute(QStringLiteral("from"));
    if (type == QStringLiteral("result") && id == m_acceptId) {
        qWarning() << "Jitsi media: session-accept acknowledged";
        emit statusChanged(QStringLiteral("Jitsi принял медиаответ; подключаю медиаканал…"));
        return;
    }
    if (type == QStringLiteral("error") && id == m_acceptId) {
        qWarning() << "Jitsi media: session-accept rejected";
        emit statusChanged(QStringLiteral("Jitsi отклонил медиаответ: %1")
                           .arg(iq.firstChildElement(QStringLiteral("error")).text()));
        stopAudio();
        return;
    }
    if (type == QStringLiteral("get")) {
        const QDomElement query = iq.firstChildElement(QStringLiteral("query"));
        if (!query.isNull() && query.namespaceURI()
                == QStringLiteral("http://jabber.org/protocol/disco#info")) {
            const QString videoFeature = m_receiveVideo
                ? QStringLiteral("<feature var='urn:xmpp:jingle:apps:rtp:video'/>") : QString();
            m_socket->sendTextMessage(QStringLiteral(
                "<iq xmlns='jabber:client' to='%1' type='result' id='%2'>"
                "<query xmlns='http://jabber.org/protocol/disco#info'>"
                "<identity category='client' type='phone' name='Aurora Jitsi'/>"
                "<feature var='urn:xmpp:jingle:1'/>"
                "<feature var='urn:xmpp:jingle:apps:rtp:1'/>"
                "<feature var='urn:xmpp:jingle:apps:rtp:audio'/>"
                "%3"
                "<feature var='urn:xmpp:jingle:transports:ice-udp:1'/>"
                "<feature var='urn:xmpp:jingle:apps:dtls:0'/>"
                "</query></iq>").arg(escaped(from), escaped(id), videoFeature));
        }
        return;
    }
    if (type != QStringLiteral("set")) return;
    const QDomElement jingle = iq.firstChildElement(QStringLiteral("jingle"));
    if (jingle.isNull() || jingle.namespaceURI() != QStringLiteral("urn:xmpp:jingle:1"))
        return;
    m_socket->sendTextMessage(QStringLiteral(
        "<iq xmlns='jabber:client' to='%1' type='result' id='%2'/>")
        .arg(escaped(from), escaped(id)));
    const QString action = jingle.attribute(QStringLiteral("action"));
    qWarning() << "Jitsi media: Jingle action" << action;
    if (action == QStringLiteral("session-terminate")) {
        stopAudio();
        emit statusChanged(QStringLiteral("Медиасессия завершена сервером."));
        return;
    }
    if (action == QStringLiteral("source-add") || action == QStringLiteral("source-remove")) {
        if (!m_audio || m_mediaOffer.isNull()) return;
        QDomElement existingJingle = m_mediaOffer.documentElement().firstChildElement(QStringLiteral("jingle"));
        if (from != m_mediaOffer.documentElement().attribute(QStringLiteral("from"))) return;
        if (jingle.attribute(QStringLiteral("sid")) != existingJingle.attribute(QStringLiteral("sid"))) return;
        const bool adding = action == QStringLiteral("source-add");
        auto sourceKey = [](const QDomElement &element) {
            if (element.localName() == QStringLiteral("source"))
                return QStringLiteral("source:") + element.attribute(QStringLiteral("ssrc"));
            QString key = element.attribute(QStringLiteral("semantics"));
            for (QDomElement source = element.firstChildElement(); !source.isNull(); source = source.nextSiblingElement())
                key += ':' + source.attribute(QStringLiteral("ssrc"));
            return key;
        };
        for (QDomElement content = jingle.firstChildElement(); !content.isNull(); content = content.nextSiblingElement()) {
            if (content.localName() != QStringLiteral("content")) continue;
            QDomElement target;
            for (QDomElement item = existingJingle.firstChildElement(); !item.isNull(); item = item.nextSiblingElement())
                if (item.localName() == QStringLiteral("content") && item.attribute(QStringLiteral("name")) == content.attribute(QStringLiteral("name")))
                    target = item.firstChildElement(QStringLiteral("description"));
            if (target.isNull()) continue;
            const QDomElement description = content.firstChildElement(QStringLiteral("description"));
            for (QDomElement source = description.firstChildElement(); !source.isNull(); source = source.nextSiblingElement()) {
                if (source.localName() != QStringLiteral("source") && source.localName() != QStringLiteral("ssrc-group")) continue;
                const QString key = sourceKey(source);
                for (QDomElement old = target.firstChildElement(); !old.isNull();) {
                    const QDomElement next = old.nextSiblingElement();
                    if ((old.localName() == source.localName()) && sourceKey(old) == key)
                        target.removeChild(old);
                    old = next;
                }
                if (adding) target.appendChild(m_mediaOffer.importNode(source, true));
            }
        }
        JingleAudioOffer updated;
        QString error;
        if (!JingleAudioOffer::fromIq(m_mediaOffer.documentElement(), &updated, &error, m_receiveVideo)) {
            emit statusChanged(QStringLiteral("Не удалось разобрать обновление источников: %1").arg(error));
            return;
        }
        updated.sdp.replace(QStringLiteral("o=- 1 1 IN"),
                            QStringLiteral("o=- 1 %1 IN").arg(++m_sourceRevision));
        updateVideoOwners();
        m_audio->updateSources(updated.sdp);
        sendReceiverConstraints();
        qWarning() << "Jitsi sources queued:" << action << m_sourceRevision;
        return;
    }
    if (action != QStringLiteral("session-initiate")) return;
    stopAudio();
    JingleAudioOffer offer;
    QString error;
    if (!JingleAudioOffer::fromIq(iq, &offer, &error, m_receiveVideo)) {
        qWarning() << "Jitsi media: offer rejected" << error;
        emit statusChanged(QStringLiteral("Не удалось принять медиапредложение: %1").arg(error));
        return;
    }
    m_mediaOffer.clear();
    m_mediaOffer.appendChild(m_mediaOffer.importNode(iq, true));
    m_sourceRevision = 1;
    updateVideoOwners();
    const QDomNodeList descriptions = iq.elementsByTagName(QStringLiteral("description"));
    for (int d = 0; d < descriptions.count(); ++d) {
        const QDomElement description = descriptions.at(d).toElement();
        const bool video = description.attribute(QStringLiteral("media")) == QStringLiteral("video");
        if (!video && description.attribute(QStringLiteral("media")) != QStringLiteral("audio")) continue;
        for (QDomElement item = description.firstChildElement(); !item.isNull(); item = item.nextSiblingElement()) {
            if (item.localName() == QStringLiteral("source")) {
                QStringList parameters;
                for (QDomElement parameter = item.firstChildElement(); !parameter.isNull(); parameter = parameter.nextSiblingElement())
                    if (parameter.localName() == QStringLiteral("parameter"))
                        parameters << parameter.attribute(QStringLiteral("name")) + '=' + parameter.attribute(QStringLiteral("value"));
                qWarning() << "Jitsi offered video source:" << item.attribute(QStringLiteral("ssrc"))
                           << item.attribute(QStringLiteral("name")) << parameters;
            }
        }
    }
    qWarning() << "Jitsi media: offer parsed; video" << offer.includesVideo
            << "camera" << m_sendVideo;
    emit mediaSessionStarting();
    m_audio = new AudioSession(offer, m_sendAudio, m_sendVideo, this);
    m_audio->setCameraOrientation(m_cameraOrientation);
    m_audio->setCameraId(m_cameraId);
    AudioSession *audio = m_audio;
    audio->setMediaEnabled(m_audioEnabled, m_videoEnabled);
    connect(audio, &AudioSession::mediaEnabledChanged, this,
            [this, audio](bool audioEnabled, bool videoEnabled, quint64 revision) {
        if (m_audio != audio || revision != m_controlRevision) return;
        m_audioEnabled = audioEnabled;
        m_videoEnabled = videoEnabled;
        sendPresence();
        emit mediaEnabledChanged(audioEnabled, videoEnabled);
    });
    connect(audio, &AudioSession::answerReady, this, [this, audio, offer](const QString &sdp) {
        const auto videoLine = QRegularExpression(QStringLiteral("m=video [^\\r\\n]+\\r?\\n")).match(sdp).captured();
        const auto payload = videoLine.trimmed().split(' ').value(3);
        const auto codec = QRegularExpression(QStringLiteral("a=rtpmap:%1 ([^/]+)").arg(QRegularExpression::escape(payload))).match(sdp).captured(1);
        if (!codec.isEmpty()) m_videoCodec = codec.toLower();
        qWarning() << "Jitsi video: outgoing codec" << m_videoCodec;
        if (m_audio != audio || !m_socket || !m_socket->isOpen()) return;
        QString xml, error;
        if (!JingleAudioAnswer::fromSdp(sdp, offer, m_boundJid, &xml, &error,
                                         m_occupantJid)) {
            qWarning() << "Jitsi media: answer conversion failed" << error;
            emit statusChanged(QStringLiteral("Ошибка медиаответа: %1").arg(error));
            stopAudio();
            return;
        }
        QDomDocument document;
        if (document.setContent(xml, true))
            m_acceptId = document.documentElement().attribute(QStringLiteral("id"));
        m_socket->sendTextMessage(xml);
        if (m_receiveVideo && !m_colibri) {
            const QDomNodeList endpoints = m_mediaOffer.elementsByTagName(QStringLiteral("web-socket"));
            if (!endpoints.isEmpty()) {
                const QUrl url(endpoints.at(0).toElement().attribute(QStringLiteral("url")));
                if (url.scheme() == QStringLiteral("wss") && url.host() == m_config.websocketUrl.host()) {
                    m_colibri = new XmppWebSocket(this);
                    connect(m_colibri, &XmppWebSocket::opened, this, [this]() {
                        qWarning() << "Jitsi bridge: connected";
                        sendReceiverConstraints();
                        emit reactionsAvailableChanged();
                    });
                    connect(m_colibri, &XmppWebSocket::closed, this, &XmppConnection::reactionsAvailableChanged);
                    connect(m_colibri, &XmppWebSocket::errorOccurred, this, [this](const QString &error) {
                        emit reactionsAvailableChanged();
                        qWarning() << "Jitsi bridge error:" << error;
                    });
                    connect(m_colibri, &XmppWebSocket::textMessageReceived, this, [this](const QString &message) {
                        const QJsonObject object = QJsonDocument::fromJson(message.toUtf8()).object();
                        const QString type = object.value("colibriClass").toString();
                        if (type == QStringLiteral("EndpointMessage")) {
                            const auto sender = object.value("from").toString();
                            const auto payload = object.value("msgPayload").toObject();
                            handleReaction(sender, payload);
                            const auto event = payload.value("type").toString();
                            const auto jid = m_occupantJid.section('/', 0, 0) + '/' + sender;
                            if (m_participants.contains(jid) && (event == "new-poll" || event == "answer-poll" || event == "old-polls"))
                                emit pollEventReceived(payload, sender, participantName(jid));
                        }
                        if (type == QStringLiteral("ForwardedSources")) {
                            m_forwardedSources.clear();
                            for (const auto &source : object.value("forwardedSources").toArray())
                                m_forwardedSources.insert(source.toString());
                            m_forwardedSourcesKnown = true;
                            removeInactiveVideoSources();
                        }
                        if (type != QStringLiteral("EndpointStats"))
                            qWarning() << "Jitsi bridge event:" << QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
                    });
                    m_colibri->open(url, QByteArray());
                }
            }
        }
        qWarning() << "Jitsi media: session-accept sent; video" << offer.includesVideo;
        emit statusChanged(QStringLiteral("Отправлен медиаответ Jitsi; ожидаю ICE…"));
    });
    connect(audio, &AudioSession::stateChanged, this, [this, audio](const QString &state) {
        if (m_audio == audio) emit statusChanged(state);
    });
    connect(audio, &AudioSession::mediaConnectivityChanged, this, [this, audio](bool connected) {
        if (m_audio != audio) return;
        if (connected) m_mediaLossTimeout.stop();
        else if (!m_mediaLossTimeout.isActive()) m_mediaLossTimeout.start();
    });
    connect(audio, &AudioSession::videoFrameReady, this,
            [this, audio](const QString &id, const QImage &frame) {
        if (m_audio == audio && videoSourceActive(id)) emit videoFrameReady(id, frame);
    });
    connect(audio, &AudioSession::localVideoFrameReady, this,
            [this, audio](const QImage &frame) {
        if (m_audio == audio) emit localVideoFrameReady(frame);
    });
    connect(audio, &AudioSession::failed, this, [this, audio](const QString &error) {
        if (m_audio == audio) {
            qWarning() << "Jitsi media: WebRTC failed" << error;
            emit statusChanged(QStringLiteral("Ошибка WebRTC: %1").arg(error));
            stopAudio();
        }
    });
    audio->start();
    emit statusChanged(QStringLiteral("Получено медиапредложение Jitsi; создаю ответ…"));
}

void XmppConnection::setPreferredVideoTrack(const QString &track)
{
    if (m_preferredVideoTrack == track) return;
    m_preferredVideoTrack = track;
    sendReceiverConstraints();
}

void XmppConnection::sendReceiverConstraints()
{
    if (!m_colibri || !m_colibri->isOpen()) return;
    QJsonArray selected;
    const QDomNodeList sources = m_mediaOffer.elementsByTagName(QStringLiteral("source"));
    for (int i = 0; i < sources.count(); ++i) {
        const QString name = sources.at(i).toElement().attribute(QStringLiteral("name"));
        if (!name.isEmpty() && name.contains(QStringLiteral("-v")) && !selected.contains(name)) selected.append(name);
    }
    QString preferred = m_videoSourceNames.value(m_preferredVideoTrack);
    if (preferred.isEmpty() && !selected.isEmpty()) preferred = selected.first().toString();
    QJsonObject constraints;
    if (!preferred.isEmpty()) constraints.insert(preferred, QJsonObject{{QStringLiteral("maxHeight"), 720}});
    const QJsonObject message {
        {QStringLiteral("colibriClass"), QStringLiteral("ReceiverVideoConstraints")},
        {QStringLiteral("lastN"), -1},
        {QStringLiteral("selectedSources"), selected},
        {QStringLiteral("onStageSources"), preferred.isEmpty() ? QJsonArray{} : QJsonArray{preferred}},
        {QStringLiteral("constraints"), constraints},
        {QStringLiteral("defaultConstraints"), QJsonObject{{QStringLiteral("maxHeight"), 360}}}
    };
    m_colibri->sendTextMessage(QString::fromUtf8(QJsonDocument(message).toJson(QJsonDocument::Compact)));
    qWarning() << "Jitsi bridge: receiver constraints sent; selected" << selected.size() << "stage" << preferred << "height" << 720;
}

void XmppConnection::updateVideoOwners()
{
    const auto previousOwners = m_videoOwners;
    m_videoOwners.clear();
    m_audioSourceOwners.clear();
    m_audioSourcesKnown = !m_mediaOffer.isNull();
    m_videoSourceNames.clear();
    const QDomNodeList descriptions = m_mediaOffer.elementsByTagName(QStringLiteral("description"));
    for (int i = 0; i < descriptions.count(); ++i) {
        const QDomElement description = descriptions.at(i).toElement();
        const bool video = description.attribute(QStringLiteral("media")) == QStringLiteral("video");
        if (!video && description.attribute(QStringLiteral("media")) != QStringLiteral("audio")) continue;
        for (QDomElement source = description.firstChildElement(); !source.isNull(); source = source.nextSiblingElement()) {
            if (source.localName() != QStringLiteral("source")) continue;
            QString owner, track;
            for (QDomElement child = source.firstChildElement(); !child.isNull(); child = child.nextSiblingElement()) {
                if (child.localName() == QStringLiteral("ssrc-info")) owner = child.attribute(QStringLiteral("owner"));
                if (child.localName() == QStringLiteral("parameter") && child.attribute(QStringLiteral("name")) == QStringLiteral("msid"))
                    track = child.attribute(QStringLiteral("value")).section(' ', 1, 1);
            }
            if (owner.isEmpty()) {
                const QString name = source.attribute(QStringLiteral("name"));
                const int suffix = name.lastIndexOf(video ? QStringLiteral("-v") : QStringLiteral("-a"));
                if (suffix > 0) owner = name.left(suffix);
            }
            if (owner.isEmpty() || (video && track.isEmpty()) || owner == QStringLiteral("jvb")) continue;
            if (!owner.contains('/')) owner = QStringLiteral("%1@%2/%3").arg(m_room, m_config.mucDomain, owner);
            if (!video) { m_audioSourceOwners.insert(occupantKey(owner)); continue; }
            m_videoOwners[track] = owner;
            const QString sourceName = source.attribute(QStringLiteral("name"));
            if (!sourceName.isEmpty()) m_videoSourceNames[track] = sourceName;
        }
    }
    for (auto it = previousOwners.cbegin(); it != previousOwners.cend(); ++it)
        if (!m_videoOwners.contains(it.key())) emit videoSourceRemoved(it.key());
    removeInactiveVideoSources();
    emit participantDetailsChanged();
    emit videoNamesChanged();
}

bool XmppConnection::videoSourceActive(const QString &trackId) const
{
    if (!m_videoOwners.contains(trackId)) return false;
    if (m_videoMutedParticipants.contains(occupantKey(m_videoOwners.value(trackId)))) return false;
    const QString source = m_videoSourceNames.value(trackId);
    const QString owner = occupantKey(m_videoOwners.value(trackId));
    for (auto it = m_participantStates.cbegin(); it != m_participantStates.cend(); ++it) {
        if (occupantKey(it.key()) != owner) continue;
        const auto sources = it.value().value(QStringLiteral("sourceInfo")).toMap();
        if (sources.contains(source) && sources.value(source).toMap().value(QStringLiteral("muted")).toBool()) return false;
    }
    return !m_forwardedSourcesKnown || source.isEmpty() || m_forwardedSources.contains(source);
}

void XmppConnection::removeInactiveVideoSources()
{
    for (auto it = m_videoOwners.cbegin(); it != m_videoOwners.cend(); ++it)
        if (!videoSourceActive(it.key())) emit videoSourceRemoved(it.key());
    emit participantDetailsChanged();
}

QMap<QString, QString> XmppConnection::videoNames() const
{
    QMap<QString, QString> names;
    for (auto it = m_videoOwners.cbegin(); it != m_videoOwners.cend(); ++it) {
        QString name = m_participants.value(it.value());
        if (name.isEmpty()) {
            const QString ownerRoom = it.value().section('/', 0, 0);
            const QString ownerResource = it.value().section('/', 1);
            for (auto participant = m_participants.cbegin(); participant != m_participants.cend(); ++participant) {
                if (participant.key().section('/', 0, 0).compare(ownerRoom, Qt::CaseInsensitive) == 0
                    && participant.key().section('/', 1) == ownerResource) {
                    name = participant.value();
                    break;
                }
            }
        }
        if (!name.isEmpty()) names[it.key()] = name;
    }
    return names;
}

QString XmppConnection::participantName(const QString &sender) const
{
    const QString resource = sender.contains('/') ? sender.section('/', 1) : sender;
    for (auto it = m_participants.cbegin(); it != m_participants.cend(); ++it)
        if (it.key().section('/', 1) == resource) return it.value();
    return resource;
}

QVariantList XmppConnection::participantDetails() const
{
    QVariantList result;
    for (auto it = m_participants.cbegin(); it != m_participants.cend(); ++it) {
        QVariantMap state = m_participantStates.value(it.key());
        state[QStringLiteral("id")] = it.key();
        state[QStringLiteral("name")] = it.value();
        const bool own = occupantKey(it.key()) == occupantKey(m_occupantJid);
        state[QStringLiteral("own")] = own;
        if (!state.contains(QStringLiteral("microphoneMuted"))) state[QStringLiteral("microphoneMuted")] = true;
        if (!state.contains(QStringLiteral("cameraMuted"))) state[QStringLiteral("cameraMuted")] = true;
        if (!own && m_audioSourcesKnown && !m_audioSourceOwners.contains(occupantKey(it.key())))
            state[QStringLiteral("microphoneMuted")] = true;
        QStringList sources;
        for (auto track = m_videoOwners.cbegin(); track != m_videoOwners.cend(); ++track)
            if (occupantKey(track.value()) == occupantKey(it.key()) && videoSourceActive(track.key()))
                sources << QStringLiteral("remote-") + QString::fromLatin1(track.key().toUtf8().toHex());
        state[QStringLiteral("sources")] = sources;
        result << state;
    }
    return result;
}

bool XmppConnection::sendPollMessage(const QJsonObject &payload)
{
    if (m_state != State::Connected || !m_socket || !m_socket->isOpen()) return false;
    const QString type = payload.value(QStringLiteral("type")).toString();
    if (type != QStringLiteral("new-poll") && type != QStringLiteral("answer-poll")) return false;
    m_socket->sendTextMessage(QStringLiteral(
        "<message xmlns='jabber:client' to='%1' type='groupchat' id='%2'>"
        "<json-message xmlns='http://jitsi.org/jitmeet'>%3</json-message></message>")
        .arg(escaped(m_occupantJid.section('/', 0, 0)), QUuid::createUuid().toString().remove('{').remove('}'),
             escaped(QString::fromUtf8(QJsonDocument(payload).toJson(QJsonDocument::Compact)))));
    return true;
}

bool XmppConnection::sendChatMessage(const QString &text)
{
    const QString body = text.trimmed();
    if (m_state != State::Connected || !m_socket || !m_socket->isOpen() || body.isEmpty() || body.size() > 4000)
        return false;
    m_socket->sendTextMessage(QStringLiteral(
        "<message xmlns='jabber:client' to='%1' type='groupchat' id='%2'><body>%3</body></message>")
        .arg(escaped(m_occupantJid.section('/', 0, 0)),
             QUuid::createUuid().toString().remove('{').remove('}'), escaped(body)));
    return true;
}

void XmppConnection::handleChatMessage(const QDomElement &message)
{
    const QString from = message.attribute(QStringLiteral("from"));
    if (from.section('/', 0, 0).compare(m_occupantJid.section('/', 0, 0), Qt::CaseInsensitive) != 0) return;
    if (message.attribute(QStringLiteral("type")) == QStringLiteral("error")) {
        emit statusChanged(QStringLiteral("Не удалось отправить сообщение: %1")
                           .arg(message.firstChildElement(QStringLiteral("error")).text()));
        return;
    }
    for (QDomElement child = message.firstChildElement(); !child.isNull(); child = child.nextSiblingElement()) {
        if (child.localName() != QStringLiteral("json-message") || child.namespaceURI() != QStringLiteral("http://jitsi.org/jitmeet")) continue;
        if (child.text().size() > 262144) return;
        const QString messageType = message.attribute(QStringLiteral("type"));
        if (messageType != QStringLiteral("groupchat") && messageType != QStringLiteral("chat")
                && messageType != QStringLiteral("normal") && !messageType.isEmpty()) return;
        const auto payload = QJsonDocument::fromJson(child.text().toUtf8()).object();
        const QString type = payload.value(QStringLiteral("type")).toString();
        if (!from.contains('/') && type != QStringLiteral("old-polls")) return;
        if (type == QStringLiteral("new-poll") || type == QStringLiteral("answer-poll") || type == QStringLiteral("old-polls"))
            emit pollEventReceived(payload, from.section('/', 1), participantName(from));
        return;
    }
    if (message.attribute(QStringLiteral("type")) != QStringLiteral("groupchat")) return;
    const QString body = message.firstChildElement(QStringLiteral("body")).text();
    QString stamp;
    for (QDomElement child = message.firstChildElement(); !child.isNull(); child = child.nextSiblingElement()) {
        if (child.localName() == QStringLiteral("delay") && child.namespaceURI() == QStringLiteral("urn:xmpp:delay"))
            stamp = child.attribute(QStringLiteral("stamp"));
    }
    if (!body.isEmpty() && from.contains('/')) {
        const QString nick = message.firstChildElement(QStringLiteral("nick")).text();
        emit chatMessageReceived(nick.isEmpty() ? participantName(from) : nick, body.left(4000),
                                 message.attribute(QStringLiteral("id")), occupantKey(from) == occupantKey(m_occupantJid), stamp);
    }
}

void XmppConnection::setDisplayName(const QString &name)
{
    const QString normalized = name.trimmed();
    if (normalized.isEmpty() || normalized == m_displayName) return;
    m_displayName = normalized;
    // Keep the occupant JID and media state; changing nick is a presence update.
    if (m_state == State::Connected || m_state == State::JoiningRoom) sendPresence();
}

void XmppConnection::setHandRaised(bool raised)
{
    if (m_state != State::Connected) return;
    m_handRaisedTimestamp = raised ? QDateTime::currentMSecsSinceEpoch() : 0;
    sendPresence();
}

bool XmppConnection::sendReaction(const QString &reaction)
{
    const QStringList allowed{QStringLiteral("like"), QStringLiteral("clap"), QStringLiteral("laugh"),
                              QStringLiteral("surprised"), QStringLiteral("boo"), QStringLiteral("silence"), QStringLiteral("love")};
    if (!reactionsAvailable() || !allowed.contains(reaction)
            || (m_reactionThrottle.isValid() && m_reactionThrottle.elapsed() < 500)) return false;
    const QJsonObject payload{{QStringLiteral("name"), QStringLiteral("endpoint-reaction")},
                              {QStringLiteral("reactions"), QJsonArray{reaction}},
                              {QStringLiteral("timestamp"), QDateTime::currentMSecsSinceEpoch()}};
    const QJsonObject message{{QStringLiteral("colibriClass"), QStringLiteral("EndpointMessage")},
                              {QStringLiteral("to"), QString()}, {QStringLiteral("msgPayload"), payload}};
    m_colibri->sendTextMessage(QString::fromUtf8(QJsonDocument(message).toJson(QJsonDocument::Compact)));
    m_reactionThrottle.restart();
    emit reactionReceived(m_displayName, reaction);
    return true;
}

void XmppConnection::handleReaction(const QString &sender, const QJsonObject &payload)
{
    if (payload.value("name").toString() != QStringLiteral("endpoint-reaction")) return;
    const QStringList allowed{QStringLiteral("like"), QStringLiteral("clap"), QStringLiteral("laugh"),
                              QStringLiteral("surprised"), QStringLiteral("boo"), QStringLiteral("silence"), QStringLiteral("love")};
    const QJsonArray reactions = payload.value("reactions").toArray();
    for (int i = 0; i < qMin(reactions.size(), 10); ++i) {
        const QString reaction = reactions.at(i).toString();
        if (allowed.contains(reaction)) emit reactionReceived(participantName(sender), reaction);
    }
}

void XmppConnection::setCameraId(const QString &id)
{
    m_cameraId = id;
    if (m_audio) m_audio->setCameraId(id);
}
