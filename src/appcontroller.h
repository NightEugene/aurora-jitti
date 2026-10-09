#pragma once

#include "serverconfig.h"
#include "xmppconnection.h"
#include "roompolls.h"
#include "notificationsounds.h"

#include <QObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QStringList>
#include <QVariantMap>
#include <QUrl>

class AppController final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList participantDetails READ participantDetails NOTIFY participantDetailsChanged)
    Q_PROPERTY(qint64 conferenceStartedAt READ conferenceStartedAt NOTIFY conferenceStartedAtChanged)
    Q_PROPERTY(int videoQuality READ videoQuality WRITE setVideoQuality NOTIFY videoQualityChanged)
    Q_PROPERTY(bool notificationSoundsEnabled READ notificationSoundsEnabled WRITE setNotificationSoundsEnabled NOTIFY notificationSoundsEnabledChanged)
    Q_PROPERTY(QVariantList polls READ polls NOTIFY pollsChanged)
    Q_PROPERTY(QVariantList chatMessages READ chatMessages NOTIFY chatChanged)
    Q_PROPERTY(int unreadPolls READ unreadPolls NOTIFY pollsChanged)
    Q_PROPERTY(int unreadMessages READ unreadMessages NOTIFY chatChanged)
    Q_PROPERTY(bool handRaised READ handRaised NOTIFY handRaisedChanged)
    Q_PROPERTY(bool reactionsAvailable READ reactionsAvailable NOTIFY reactionsAvailableChanged)
    Q_PROPERTY(QVariantMap remoteVideoNames READ remoteVideoNames NOTIFY remoteVideoNamesChanged)
    Q_PROPERTY(QStringList remoteVideoSources READ remoteVideoSources NOTIFY remoteVideoSourcesChanged)
    Q_PROPERTY(QStringList cameraNames READ cameraNames CONSTANT)
    Q_PROPERTY(int cameraIndex READ cameraIndex NOTIFY cameraIndexChanged)
    Q_PROPERTY(bool cameraPreviewActive READ cameraPreviewActive NOTIFY cameraPreviewActiveChanged)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(bool canRetry READ canRetry NOTIFY canRetryChanged)
    Q_PROPERTY(bool waitingForOrganizer READ waitingForOrganizer NOTIFY waitingForOrganizerChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(bool inRoom READ inRoom NOTIFY inRoomChanged)
    Q_PROPERTY(bool microphoneAvailable READ microphoneAvailable NOTIFY mediaControlsChanged)
    Q_PROPERTY(bool cameraAvailable READ cameraAvailable NOTIFY mediaControlsChanged)
    Q_PROPERTY(bool microphoneEnabled READ microphoneEnabled NOTIFY mediaControlsChanged)
    Q_PROPERTY(bool cameraEnabled READ cameraEnabled NOTIFY mediaControlsChanged)
    Q_PROPERTY(bool screenSharing READ screenSharing NOTIFY mediaControlsChanged)
    Q_PROPERTY(bool screenControlReady READ screenControlReady NOTIFY mediaControlsChanged)
    Q_PROPERTY(bool mediaControlsReady READ mediaControlsReady NOTIFY mediaControlsChanged)
    Q_PROPERTY(bool microphoneControlReady READ microphoneControlReady NOTIFY mediaControlsChanged)
    Q_PROPERTY(bool cameraControlReady READ cameraControlReady NOTIFY mediaControlsChanged)
    Q_PROPERTY(int videoFrameNumber READ videoFrameNumber NOTIFY videoFrameNumberChanged)
    Q_PROPERTY(int localVideoFrameNumber READ localVideoFrameNumber NOTIFY localVideoFrameNumberChanged)
    Q_PROPERTY(bool videoRequested READ videoRequested NOTIFY videoRequestedChanged)
    Q_PROPERTY(QStringList participants READ participants NOTIFY participantsChanged)
    Q_PROPERTY(QString savedServer READ savedServer CONSTANT)
    Q_PROPERTY(QString savedRoom READ savedRoom CONSTANT)
    Q_PROPERTY(QString savedName READ savedName NOTIFY savedNameChanged)
    Q_PROPERTY(QVariantList roomHistory READ roomHistory NOTIFY roomHistoryChanged)

public:
    explicit AppController(QObject *parent = nullptr);
    ~AppController() override;
    int cameraIndex() const { return m_cameraIndex; }
    bool cameraPreviewActive() const { return m_preview != nullptr; }
    Q_INVOKABLE void setPreviewEnabled(bool enabled);
    Q_INVOKABLE void saveDisplayName(const QString &name);
    Q_INVOKABLE void flushDisplayName();
    Q_INVOKABLE void removeRoom(const QString &server, const QString &room);
    Q_INVOKABLE void toggleFavorite(const QString &server, const QString &room);
    Q_INVOKABLE bool isFavorite(const QString &server, const QString &room) const;
    QVariantList roomHistory() const;
    QVariantList participantDetails() const { return m_xmpp.participantDetails(); }
    QVariantList chatMessages() const { return m_chatMessages; }
    int unreadPolls() const { return m_unreadPolls; }
    int unreadMessages() const { return m_unreadMessages; }
    bool handRaised() const { return m_handRaised; }
    bool reactionsAvailable() const { return m_inRoom && m_xmpp.reactionsAvailable(); }
    qint64 conferenceStartedAt() const { return m_conferenceStartedAt; }
    QVariantList polls() const;
    Q_INVOKABLE bool createPoll(const QString &question, const QStringList &answers);
    Q_INVOKABLE bool votePoll(const QString &id, const QVariantList &answers);
    Q_INVOKABLE bool sendChatMessage(const QString &text) { return m_xmpp.sendChatMessage(text); }
    Q_INVOKABLE void playReactionSound(const QString &reaction) { if (m_inRoom) m_sounds.play(QStringLiteral("reaction-") + reaction); }
    Q_INVOKABLE bool sendReaction(const QString &reaction) { return m_xmpp.sendReaction(reaction); }
    Q_INVOKABLE void toggleHand();
    Q_INVOKABLE void setChatOpen(bool open);
    Q_INVOKABLE void setPollsOpen(bool open);
    int videoQuality() const;
    void setVideoQuality(int quality);
    bool notificationSoundsEnabled() const { return m_notificationSoundsEnabled; }
    void setNotificationSoundsEnabled(bool enabled);
    Q_INVOKABLE void previewNotificationSound() { m_sounds.play(QStringLiteral("message")); }

    QStringList cameraNames() const;
    QVariantMap remoteVideoNames() const;
    QStringList remoteVideoSources() const { return m_remoteVideoSources; }
    QString status() const { return m_status; }
    bool canRetry() const { return m_canRetry; }
    bool waitingForOrganizer() const { return m_waitingForOrganizer; }
    bool busy() const { return m_busy; }
    bool inRoom() const { return m_inRoom; }
    bool microphoneAvailable() const { return m_sendAudio; }
    bool cameraAvailable() const { return m_sendVideo; }
    bool microphoneEnabled() const { return m_microphoneEnabled; }
    bool cameraEnabled() const { return m_cameraEnabled; }
    bool screenSharing() const { return m_screenSharing; }
    bool screenControlReady() const { return m_inRoom && m_mediaReady && !m_cameraBusy; }
    bool mediaControlsReady() const { return m_mediaReady; }
    bool microphoneControlReady() const { return m_inRoom && !m_microphoneBusy; }
    bool cameraControlReady() const { return m_inRoom && !m_cameraBusy && !m_screenSharing; }
    int videoFrameNumber() const { return m_videoFrameNumber; }
    int localVideoFrameNumber() const { return m_localVideoFrameNumber; }
    bool videoRequested() const { return m_receiveVideo; }
    QStringList participants() const { return m_participants; }
    QString savedServer() const { return m_savedServer; }
    QString savedRoom() const { return m_savedRoom; }
    QString savedName() const { return m_savedName; }

    Q_INVOKABLE void connectToRoom(const QString &server, const QString &room,
                                   const QString &displayName, bool receiveAudio,
                                   bool sendAudio, bool receiveVideo, bool sendVideo,
                                   const QString &username = QString(), const QString &password = QString());
    Q_INVOKABLE void cancel();
    Q_INVOKABLE void leaveRoom();
    Q_INVOKABLE void toggleMicrophone();
    Q_INVOKABLE void toggleCamera();
    Q_INVOKABLE void toggleScreenSharing();
    Q_INVOKABLE void setStageVideo(const QString &source) {
        m_xmpp.setPreferredVideoTrack(source.startsWith(QStringLiteral("remote-"))
            ? QString::fromUtf8(QByteArray::fromHex(source.mid(7).toLatin1())) : QString());
    }
    Q_INVOKABLE void setCameraOrientation(int degrees);
    Q_INVOKABLE void setCameraIndex(int index);
    Q_INVOKABLE QVariantMap parsePastedMeetingLink(const QString &uri) const;
    Q_INVOKABLE bool openMeetingLink(const QString &uri);
    void setVideoFrameProvider(class VideoFrameProvider *provider);

signals:
    void meetingLinkReceived(const QString &server, const QString &room);
    void videoQualityChanged();
    void connectionFailed(const QString &reason);
    void waitingForOrganizerChanged();
    void notificationSoundsEnabledChanged();
    void pollsChanged();
    void savedNameChanged();
    void roomHistoryChanged();
    void cameraIndexChanged();
    void cameraPreviewActiveChanged();
    void participantDetailsChanged();
    void chatChanged();
    void handRaisedChanged();
    void reactionsAvailableChanged();
    void reactionReceived(const QString &name, const QString &reaction);
    void statusChanged();
    void busyChanged();
    void canRetryChanged();
    void inRoomChanged();
    void mediaControlsChanged();
    void videoFrameNumberChanged();
    void conferenceStartedAtChanged();
    void localVideoFrameNumberChanged();
    void videoRequestedChanged();
    void participantsChanged();
    void remoteVideoSourcesChanged();
    void remoteVideoNamesChanged();
    void serverReady(const QString &serverDomain, const QString &websocketUrl);

private:
    void setStatus(const QString &status);
    void setBusy(bool busy);
    void setInRoom(bool inRoom);
    void clearLocalVideo();
    void setCanRetry(bool retry);
    void stopPreview();
    void updateParticipantSounds();

    qint64 m_conferenceStartedAt = 0;
    NotificationSounds m_sounds;
    bool m_notificationSoundsEnabled = true;
    QMap<QString, bool> m_peerHands;
    RoomPolls m_polls;
    XmppConnection m_xmpp;
    class CameraPreviewSession *m_preview = nullptr;
    QString m_selectedCameraId;
    int m_cameraIndex = 0;
    int m_cameraDegrees = 0;
    QString m_status;
    QStringList m_remoteVideoSources;
    QMap<QString, qint64> m_lastVideoFrames;
    QTimer m_videoExpiry;
    QTimer m_displayNameUpdate;
    QTimer m_displayNameSave;
    QNetworkReply *m_activeReply = nullptr;
    QString m_room;
    QString m_currentServer;
    QString m_authUsername;
    QString m_authPassword;
    QString m_displayName;
    QStringList m_participants;
    QString m_savedServer;
    QString m_savedRoom;
    QString m_savedName;
    bool m_busy = false;
    bool m_waitingForOrganizer = false;
    bool m_canRetry = false;
    bool m_inRoom = false;
    bool m_receiveAudio = false;
    bool m_sendAudio = false;
    bool m_receiveVideo = false;
    bool m_sendVideo = false;
    bool m_microphoneEnabled = false;
    bool m_cameraEnabled = false;
    bool m_mediaReady = false;
    bool m_mediaSessionStarting = false;
    bool m_microphoneBusy = false;
    bool m_cameraBusy = false;
    bool m_desiredMicrophone = false;
    bool m_desiredCamera = false;
    bool m_screenSharing = false;
    QVariantList m_chatMessages;
    QSet<QString> m_chatIds;
    int m_unreadMessages = 0;
    bool m_chatOpen = false;
    bool m_pollsOpen = false;
    int m_unreadPolls = 0;
    bool m_handRaised = false;
    int m_videoFrameNumber = 0;
    int m_localVideoFrameNumber = 0;
    class VideoFrameProvider *m_videoFrameProvider = nullptr;
    quint64 m_requestId = 0;
};
