#pragma once

#include "serverconfig.h"
#include "jingleaudiooffer.h"
#include "xmppwebsocket.h"

#include <QObject>
#include <QMap>
#include <QStringList>
#include <QTimer>
#include <QImage>
#include <QDomDocument>
#include <QSet>
#include <QVariantList>
#include <QElapsedTimer>
#include <QJsonObject>

class XmppConnection final : public QObject
{
    Q_OBJECT
    friend class RoomProtocolProbe;

public:
    explicit XmppConnection(QObject *parent = nullptr);
    ~XmppConnection() override;

    void connectAsGuest(const ServerConfig &config, const QString &room,
                        const QString &displayName, bool receiveAudio = false,
                        bool sendAudio = false, bool receiveVideo = false,
                        bool sendVideo = false, const QString &username = QString(),
                        const QString &password = QString());
    void disconnectFromServer();
    void setMediaEnabled(bool audioEnabled, bool videoEnabled);
    void setCameraOrientation(int degrees);
    void setScreenSharing(bool enabled);
    QMap<QString, QString> videoNames() const;
    void setPreferredVideoTrack(const QString &track);
    void setCameraId(const QString &id);
    QVariantList participantDetails() const;
    QString localParticipantId() const { return m_occupantJid.section('/', 1); }
    bool isConnected() const { return m_state == State::Connected; }
    bool sendPollMessage(const QJsonObject &payload);
    bool sendChatMessage(const QString &text);
    bool sendReaction(const QString &reaction);
    void setHandRaised(bool raised);
    void setDisplayName(const QString &name);
    bool reactionsAvailable() const { return m_colibri && m_colibri->isOpen(); }

signals:
    void waitingForOrganizerChanged(bool waiting);
    void conferenceStarted(qint64 timestamp);
    void pollEventReceived(const QJsonObject &payload, const QString &sender, const QString &name);
    void participantDetailsChanged();
    void reactionsAvailableChanged();
    void chatMessageReceived(const QString &name, const QString &text, const QString &id,
                             bool own, const QString &stamp);
    void reactionReceived(const QString &name, const QString &reaction);
    void statusChanged(const QString &status);
    void connected(const QString &jid);
    void disconnected();
    void failed(const QString &reason);
    void participantsChanged(const QStringList &participants);
    void videoNamesChanged();
    void videoFrameReady(const QString &trackId, const QImage &frame);
    void videoSourceRemoved(const QString &trackId);
    void localVideoFrameReady(const QImage &frame);
    void mediaEnabledChanged(bool audioEnabled, bool videoEnabled);
    void mediaStopped();
    void mediaSessionStarting();

private:
    enum class State { Disconnected, Connecting, WaitingForFeatures,
                       Authenticating, Restarting, Binding, RequestingFocus,
                       JoiningRoom, Connected };

    void handleMessage(const QString &message);
    void setWaitingForOrganizer(bool waiting);
    bool m_waitingForOrganizer = false;
    void handleFeatures(const class QDomElement &features);
    void handleSaslSuccess();
    void fail(const QString &reason);
    void sendOpen();
    void sendBind();
    void sendFocusRequest();
    void joinRoom();
    void sendPresence();
    QString presenceXml() const;
    void updateParticipant(const class QDomElement &presence);
    void handleAudioIq(const class QDomElement &iq);
    void stopAudio();
    void sendReceiverConstraints();
    void updateVideoOwners();
    bool videoSourceActive(const QString &trackId) const;
    void removeInactiveVideoSources();
    void handleChatMessage(const QDomElement &message);
    void handleReaction(const QString &sender, const QJsonObject &payload);
    QString participantName(const QString &sender) const;

    XmppWebSocket *m_socket = nullptr;
    QTimer m_timeout;
    QTimer m_focusRetry;
    QTimer m_mediaLossTimeout;
    ServerConfig m_config;
    State m_state = State::Disconnected;
    QString m_authDomain;
    QString m_username;
    QString m_password;
    QString saslPlainPayload() const;
    QString m_bindId;
    QString m_focusId;
    QString m_machineUid;
    QString m_room;
    QString m_displayName;
    QString m_occupantJid;
    QString m_boundJid;
    QString m_acceptId;
    bool m_receiveAudio = false;
    bool m_sendAudio = false;
    bool m_receiveVideo = false;
    bool m_sendVideo = false;
    QString m_cameraId;
    bool m_audioEnabled = false;
    bool m_screenSharing = false;
    bool m_videoEnabled = false;
    int m_cameraOrientation = 0;
    quint64 m_controlRevision = 0;
    class AudioSession *m_audio = nullptr;
    QDomDocument m_mediaOffer;
    XmppWebSocket *m_colibri = nullptr;
    quint64 m_sourceRevision = 1;
    QMap<QString, QString> m_participants;
    QSet<QString> m_audioSourceOwners;
    bool m_audioSourcesKnown = false;
    QMap<QString, QString> m_videoOwners;
    QString m_preferredVideoTrack;
    QString m_videoCodec = QStringLiteral("vp8");
    QMap<QString, QString> m_videoSourceNames;
    QSet<QString> m_videoMutedParticipants;
    QSet<QString> m_forwardedSources;
    bool m_forwardedSourcesKnown = false;
    QMap<QString, QVariantMap> m_participantStates;
    qint64 m_handRaisedTimestamp = 0;
    QElapsedTimer m_reactionThrottle;
};
