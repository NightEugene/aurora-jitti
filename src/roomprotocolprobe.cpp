#include "roomprotocolprobe.h"
#include "xmppconnection.h"
#include "roompolls.h"
#include <QJsonDocument>

#include <QDebug>
#include <QJsonArray>

bool RoomProtocolProbe::run()
{
    XmppConnection room;
    room.m_config.mucDomain = QStringLiteral("conference.example");
    room.m_room = QStringLiteral("Eee");
    room.m_occupantJid = QStringLiteral("Eee@conference.example/self");
    room.m_state = XmppConnection::State::Connected;
    bool ok = true;
    auto check = [&](bool condition, const char *message) {
        if (!condition) { qCritical() << "Room protocol check failed:" << message; ok = false; }
    };
    const QString originalOccupant = room.m_occupantJid;
    room.m_state = XmppConnection::State::Connected;
    room.m_sendAudio = true;
    room.m_audioEnabled = false;
    room.m_handRaisedTimestamp = 321;
    room.setDisplayName(QStringLiteral("  Новое имя <&> 😀  "));
    QDomDocument renamedPresence;
    check(renamedPresence.setContent(room.presenceXml(), true), "renamed presence is valid XML");
    check(renamedPresence.documentElement().firstChildElement("nick").text() == QStringLiteral("Новое имя <&> 😀"), "broadcast new Unicode nick");
    check(renamedPresence.documentElement().attribute("to") == originalOccupant, "rename preserves occupant identity");
    check(renamedPresence.documentElement().firstChildElement("audiomuted").text() == "true"
          && renamedPresence.documentElement().firstChildElement("jitsi_participant_raisedHand").text() == "321", "rename preserves mute and hand state");
    room.setDisplayName(QStringLiteral("   "));
    check(room.m_displayName == QStringLiteral("Новое имя <&> 😀"), "empty draft does not broadcast an empty nick");
    room.m_state = XmppConnection::State::Connected;
    room.m_sendAudio = false;
    room.m_handRaisedTimestamp = 0;
    const QString presence = QStringLiteral(
        "<presence xmlns='jabber:client' from='eee@conference.example/browser'>"
        "<nick xmlns='http://jabber.org/protocol/nick'>Тест &amp; QA</nick>"
        "<audiomuted xmlns='http://jitsi.org/jitmeet/audio'>true</audiomuted>"
        "<videomuted xmlns='http://jitsi.org/jitmeet/video'>false</videomuted>"
        "<jitsi_participant_raisedHand>123</jitsi_participant_raisedHand></presence>");
    room.handleMessage(presence);
    auto participants = room.participantDetails();
    check(participants.size() == 1, "participant appeared");
    const auto participant = participants.value(0).toMap();
    check(participant.value("name").toString() == QStringLiteral("Тест & QA"), "escaped Unicode name");
    check(participant.value("microphoneMuted").toBool(), "microphone mute");
    check(!participant.value("cameraMuted").toBool(), "camera unmute");
    check(participant.value("handRaised").toBool(), "raised hand timestamp");
    check(!participant.value("own").toBool(), "remote participant identity");

    room.m_username = QStringLiteral("alice");
    room.m_password = QStringLiteral("Пароль<&>");
    check(QByteArray::fromBase64(room.saslPlainPayload().toLatin1())
          == QByteArray("\0alice\0", 7) + QStringLiteral("Пароль<&>").toUtf8(), "SASL PLAIN UTF-8 credentials");
    room.m_config.websocketUrl = QUrl(QStringLiteral("wss://meet.example/xmpp-websocket"));
    room.handleMessage(QStringLiteral("<presence xmlns='jabber:client' from='eee@conference.example/browser'><avatar-url>/photo.png</avatar-url></presence>"));
    check(room.participantDetails().value(0).toMap().value("avatarUrl").toString() == "https://meet.example/photo.png", "relative avatar URL");
    room.handleMessage(QStringLiteral("<presence xmlns='jabber:client' from='eee@conference.example/browser'><identity><user><avatar>https://cdn.example/person.jpg</avatar></user></identity></presence>"));
    check(room.participantDetails().value(0).toMap().value("avatarUrl").toString() == "https://cdn.example/person.jpg", "identity avatar update");
    room.handleMessage(QStringLiteral("<presence xmlns='jabber:client' from='eee@conference.example/browser'><avatar-url>file:///etc/passwd</avatar-url><nick xmlns='http://jabber.org/protocol/nick'>Тест &amp; QA</nick></presence>"));
    check(room.participantDetails().value(0).toMap().value("avatarUrl").toString().isEmpty(), "reject local avatar URL");
    int messages = 0;
    QString text, author, stamp;
    bool own = false;
    QObject::connect(&room, &XmppConnection::chatMessageReceived,
                     [&](const QString &name, const QString &body, const QString &, bool self, const QString &time) {
        ++messages; author = name; text = body; own = self; stamp = time;
    });
    room.handleMessage(QStringLiteral(
        "<message xmlns='jabber:client' from='EEE@conference.example/browser' type='groupchat' id='one'>"
        "<body>Привет &lt;tag&gt; &amp; мир 😀</body>"
        "<delay xmlns='urn:xmpp:delay' stamp='2026-10-08T10:00:00Z'/></message>"));
    check(messages == 1 && text == QStringLiteral("Привет <tag> & мир 😀"), "chat Unicode and XML decoding");
    check(author == QStringLiteral("Тест & QA") && !own, "chat participant lookup");
    check(stamp == QStringLiteral("2026-10-08T10:00:00Z"), "chat history timestamp");
    room.handleMessage(QStringLiteral(
        "<message xmlns='jabber:client' from='other@conference.example/browser' type='groupchat'><body>wrong room</body></message>"));
    room.handleMessage(QStringLiteral(
        "<message xmlns='jabber:client' from='Eee@conference.example/browser' type='chat'><body>private</body></message>"));
    check(messages == 1, "ignore unrelated room and message type");
    room.handleMessage(QStringLiteral(
        "<message xmlns='jabber:client' from='eee@conference.example/self' type='groupchat'><body>echo</body></message>"));
    check(messages == 2 && own, "own chat echo");

    int reactions = 0;
    QObject::connect(&room, &XmppConnection::reactionReceived, [&](const QString &name, const QString &reaction) {
        check(name == QStringLiteral("Тест & QA"), "reaction sender");
        check(reaction == QStringLiteral("clap"), "reaction identifier");
        ++reactions;
    });
    room.handleReaction(QStringLiteral("browser"), QJsonObject{{"name", "endpoint-reaction"},
        {"reactions", QJsonArray{QStringLiteral("clap"), QStringLiteral("unknown")}}});
    room.handleReaction(QStringLiteral("browser"), QJsonObject{{"name", "unrelated"},
        {"reactions", QJsonArray{QStringLiteral("clap")}}});
    check(reactions == 1, "reject unrelated and unsupported reactions");

    room.m_videoOwners[QStringLiteral("camera-track")] = QStringLiteral("Eee@conference.example/browser");
    room.m_videoSourceNames[QStringLiteral("camera-track")] = QStringLiteral("browser-v0");
    check(room.videoSourceActive(QStringLiteral("camera-track")), "source initially active");
    int removals = 0;
    QObject::connect(&room, &XmppConnection::videoSourceRemoved, [&](const QString &) { ++removals; });
    room.handleMessage(QString(presence).replace("video'>false", "video'>true").replace("123", "0"));
    check(!room.videoSourceActive(QStringLiteral("camera-track")) && removals > 0, "muted source hides immediately");
    check(!room.participantDetails().value(0).toMap().value("handRaised").toBool(), "hand lowered");
    room.handleMessage(presence);
    check(room.videoSourceActive(QStringLiteral("camera-track")), "source can return after unmute");
    room.m_forwardedSourcesKnown = true;
    room.removeInactiveVideoSources();
    check(!room.videoSourceActive(QStringLiteral("camera-track")), "bridge stopped forwarding source");
    room.m_forwardedSources.insert(QStringLiteral("browser-v0"));
    check(room.videoSourceActive(QStringLiteral("camera-track")), "bridge resumes forwarding source");
    const QString sourcePresence = QStringLiteral(
        "<presence xmlns='jabber:client' from='eee@conference.example/browser'><SourceInfo>"
        "{\"browser-a0\":{\"muted\":true},\"browser-v0\":{\"muted\":true,\"videoType\":\"camera\"},"
        "\"browser-v1\":{\"muted\":false,\"videoType\":\"desktop\"},\"other-a0\":{\"muted\":false}}"
        "</SourceInfo></presence>");
    room.handleMessage(sourcePresence);
    check(room.participantDetails().value(0).toMap().value("microphoneMuted").toBool(), "SourceInfo microphone muted and foreign owner ignored");
    check(room.participantDetails().value(0).toMap().value("cameraMuted").toBool(), "desktop does not unmute camera indicator");
    check(!room.videoSourceActive(QStringLiteral("camera-track")), "SourceInfo hides camera while desktop is active");
    room.handleMessage(QString(sourcePresence).replace("true", "false"));
    check(!room.participantDetails().value(0).toMap().value("microphoneMuted").toBool(), "SourceInfo microphone unmute");
    check(!room.participantDetails().value(0).toMap().value("cameraMuted").toBool(), "SourceInfo camera unmute");
    check(room.videoSourceActive(QStringLiteral("camera-track")), "SourceInfo camera resumes");
    room.handleMessage(QString(sourcePresence).replace("true", "false").replace("<SourceInfo>", "<audiomuted xmlns='http://jitsi.org/jitmeet/audio'>true</audiomuted><SourceInfo>"));
    check(room.participantDetails().value(0).toMap().value("microphoneMuted").toBool(), "explicit microphone mute wins over active audio SourceInfo");
    room.handleMessage(QString(sourcePresence).replace("true", "false"));
    room.m_audioSourcesKnown = true;
    check(room.participantDetails().value(0).toMap().value("microphoneMuted").toBool(), "no negotiated audio source remains muted despite advertised default");
    room.m_audioSourceOwners.insert(QStringLiteral("eee@conference.example/browser"));
    check(!room.participantDetails().value(0).toMap().value("microphoneMuted").toBool(), "negotiated unmuted audio source enables indicator");
    room.handleMessage(QStringLiteral(
        "<presence xmlns='jabber:client' from='eee@conference.example/browser' type='unavailable'/>"));
    check(room.participantDetails().isEmpty() && !room.videoSourceActive(QStringLiteral("camera-track")), "participant leave removes video");
    check(!room.sendChatMessage(QStringLiteral("hello")), "no chat send without transport");
    check(!room.sendReaction(QStringLiteral("clap")), "no reaction send without bridge");
    RoomPolls polls;
    polls.setOwnId(QStringLiteral("self"));
    const QJsonObject newPoll{{"type", "new-poll"}, {"pollId", "poll-one"}, {"question", QStringLiteral("Когда встречаемся? <tag> 😀")},
                              {"answers", QJsonArray{QStringLiteral("Сегодня"), QStringLiteral("Завтра")}}};
    check(polls.apply(newPoll, "browser", "Тест & QA"), "create Unicode poll");
    check(!polls.apply(newPoll, "browser", "Тест & QA") && polls.polls().size() == 1, "deduplicate echoed poll");
    QJsonObject vote{{"type", "answer-poll"}, {"pollId", "poll-one"}, {"answers", QJsonArray{true, false}}};
    check(polls.apply(vote, "self", "Аврора"), "vote on poll");
    check(polls.apply(vote, "self", "Аврора"), "duplicate vote remains idempotent");
    check(polls.polls().first().toMap().value("voterCount").toInt() == 1, "count each voter once");
    vote["answers"] = QJsonArray{false, true};
    check(polls.apply(vote, "self", "Аврора"), "change vote");
    const auto options = polls.polls().first().toMap().value("answers").toList();
    check(options[0].toMap().value("count").toInt() == 0 && options[1].toMap().value("selected").toBool(), "old choice cleared and new own choice selected");
    vote["answers"] = QJsonArray{QStringLiteral("false"), true};
    check(!polls.apply(vote, "self", "Аврора"), "reject malformed vote");
    QJsonObject historyPoll{{"id", "history-one"}, {"senderId", "browser"}, {"question", "History"},
        {"answers", QJsonArray{QJsonObject{{"name", "A"}, {"voters", QJsonArray{"self", "browser"}}}, QJsonObject{{"name", "B"}, {"voters", QJsonArray{}}}}}};
    check(polls.apply(QJsonObject{{"type", "old-polls"}, {"polls", QJsonArray{historyPoll}}}, "browser", "Browser"), "restore poll history");
    check(polls.polls().first().toMap().value("voterCount").toInt() == 2, "restore history voters");
    historyPoll["id"] = "poll-one";
    historyPoll["question"] = newPoll.value("question");
    historyPoll["answers"] = QJsonArray{QJsonObject{{"name", QStringLiteral("Сегодня")}, {"voters", QJsonArray{"self", "browser"}}}, QJsonObject{{"name", QStringLiteral("Завтра")}, {"voters", QJsonArray{}}}};
    check(polls.apply(QJsonObject{{"type", "old-polls"}, {"polls", QJsonArray{historyPoll}}}, "browser", "Browser"), "merge history into an existing live poll");
    const auto merged = polls.polls().last().toMap().value("answers").toList();
    check(merged[0].toMap().value("count").toInt() == 1 && merged[1].toMap().value("selected").toBool(), "history restores old voters without overriding a newer live vote");
    qint64 conferenceStart = 0;
    QObject::connect(&room, &XmppConnection::conferenceStarted, [&](qint64 timestamp) { conferenceStart = timestamp; });
    room.handleMessage(QStringLiteral("<iq xmlns='jabber:client' from='eee@conference.example' id='room-info' type='result'><query xmlns='http://jabber.org/protocol/disco#info'><x xmlns='jabber:x:data' type='result'><field var='muc#roominfo_created_timestamp'><value>1700000000</value></field></x></query></iq>"));
    check(conferenceStart == 1700000000000LL, "convert conference server start time from seconds to milliseconds");
    int pollEvents = 0;
    QObject::connect(&room, &XmppConnection::pollEventReceived, [&](const QJsonObject &, const QString &sender, const QString &) {
        if (sender == QStringLiteral("browser")) ++pollEvents;
    });
    const QString pollMessage = QStringLiteral(
        "<message xmlns='jabber:client' from='eee@conference.example/browser' type='groupchat'>"
        "<json-message xmlns='http://jitsi.org/jitmeet'>%1</json-message></message>")
            .arg(QString::fromUtf8(QJsonDocument(newPoll).toJson(QJsonDocument::Compact)).toHtmlEscaped());
    room.handleMessage(pollMessage);
    room.handleMessage(QString(pollMessage).replace("eee@conference.example", "other@conference.example"));
    check(pollEvents == 1, "accept room poll JSON and reject unrelated room");
    int historyEvents = 0;
    QObject::connect(&room, &XmppConnection::pollEventReceived, [&](const QJsonObject &event, const QString &, const QString &) {
        if (event.value("type").toString() == "old-polls") ++historyEvents;
    });
    room.m_state = XmppConnection::State::JoiningRoom;
    const QString historyMessage = QStringLiteral("<message xmlns='jabber:client' from='eee@conference.example' type='normal'><json-message xmlns='http://jitsi.org/jitmeet'>%1</json-message></message>")
        .arg(QString::fromUtf8(QJsonDocument(QJsonObject{{"type", "old-polls"}, {"polls", QJsonArray{historyPoll}}}).toJson(QJsonDocument::Compact)).toHtmlEscaped());
    room.handleMessage(historyMessage);
    room.handleMessage(QString(historyMessage).replace("eee@conference.example", "other@conference.example"));
    check(historyEvents == 1, "accept bare-room poll history while joining and reject foreign history");
    room.m_state = XmppConnection::State::Connected;
    check(!room.sendPollMessage(newPoll), "no poll send without transport");
    polls.clear();
    check(polls.polls().isEmpty(), "clear polls between conferences");
    room.m_state = XmppConnection::State::Connected;
    room.m_sendAudio = true; room.m_sendVideo = true;
    room.setMediaEnabled(true, true);
    check(room.m_audioEnabled && room.m_videoEnabled && !room.m_audio, "queue microphone and camera before media offer");
    room.m_receiveVideo = true;
    room.setScreenSharing(true);
    QDomDocument desktopPresence;
    check(desktopPresence.setContent(room.presenceXml(), true), "screen presence is valid XML");
    const auto desktop = desktopPresence.documentElement();
    const auto desktopInfo = QJsonDocument::fromJson(desktop.firstChildElement("SourceInfo").text().toUtf8()).object();
    check(desktop.firstChildElement("videoType").text() == "desktop"
          && desktopInfo.value("self-v0").toObject().value("videoType").toString() == "desktop"
          && !desktopInfo.value("self-v0").toObject().value("muted").toBool(), "active desktop source announced to Jitsi");
    check(desktop.firstChildElement("videomuted").text() == "true"
          && desktop.firstChildElement("audiomuted").text() == "false", "screen sharing keeps camera muted and microphone active");
    room.setScreenSharing(false);
    QDomDocument cameraPresence;
    check(cameraPresence.setContent(room.presenceXml(), true)
          && cameraPresence.documentElement().firstChildElement("videoType").text() == "camera", "camera type restored after screen sharing");
    room.setMediaEnabled(false, false);
    check(!room.m_audioEnabled && !room.m_videoEnabled, "queued media choice can be changed");
    room.m_state = XmppConnection::State::RequestingFocus;
    room.m_username.clear(); room.m_focusId = QStringLiteral("wait-test");
    room.m_timeout.start();
    room.handleMessage(QStringLiteral("<iq xmlns='jabber:client' type='error' id='wait-test'><error type='auth'><not-authorized xmlns='urn:ietf:params:xml:ns:xmpp-stanzas'/></error></iq>"));
    check(room.m_waitingForOrganizer && room.m_state == XmppConnection::State::RequestingFocus
          && room.m_focusRetry.isActive() && !room.m_timeout.isActive(), "guest waits for organizer and retries without overall timeout");
    room.handleMessage(QStringLiteral("<iq xmlns='jabber:client' type='result' id='wait-test'><conference xmlns='http://jitsi.org/protocol/focus' ready='true'/></iq>"));
    check(!room.m_waitingForOrganizer && room.m_state == XmppConnection::State::JoiningRoom, "join when organizer starts conference");
    room.m_state = XmppConnection::State::RequestingFocus; room.m_username = QStringLiteral("organizer");
    room.handleMessage(QStringLiteral("<iq xmlns='jabber:client' type='error' id='wait-test'><error><not-authorized xmlns='urn:ietf:params:xml:ns:xmpp-stanzas'/></error></iq>"));
    check(!room.m_waitingForOrganizer && room.m_state == XmppConnection::State::Disconnected, "authenticated permission denial is an error");
    qInfo() << "Room protocol:" << (ok ? "OK" : "FAILED");
    return ok;
}
