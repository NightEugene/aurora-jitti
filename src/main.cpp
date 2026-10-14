#include "meetinglink.h"
#include "persistentlog.h"
#include "persistentsettings.h"
#include <RuntimeManager/RuntimeDispatcher>
#include <QJsonObject>
#include "roomhistory.h"
#include "keyboardgesture.h"
#include <QTemporaryDir>
#include "audioinputcontroller.h"
#include "appcontroller.h"
#include "roomprotocolprobe.h"
#include "jingleaudiooffer.h"
#include "audioanswerprobe.h"
#include "jingleaudioanswer.h"
#include "videoframeprovider.h"

#include <QCoreApplication>
#include <QDomDocument>
#include <QFile>
#include <QGuiApplication>
#include <QJSEngine>
#include <QScreen>
#include <QQuickView>
#include <QQmlContext>
#include <QQmlComponent>
#include <QQuickItem>
#include <QTimer>
#include <QDebug>

#undef emit
#include <api/jsep.h>
#include <api/create_peerconnection_factory.h>
#include <api/audio_codecs/builtin_audio_encoder_factory.h>
#include <api/audio_codecs/builtin_audio_decoder_factory.h>
#include <api/video_codecs/builtin_video_decoder_factory.h>
#include <api/video_codecs/builtin_video_encoder_factory.h>
#include <rtc_base/ssl_adapter.h>
#include <streamcamera/streamcamera.h>
#include <aurora/VideoSourceStreamCamera.h>
#include <api/video/video_sink_interface.h>

#include <memory>
#include <atomic>
#include <chrono>
#include <cstring>
#include <cstdio>
#include <thread>
#include <future>
#include <functional>

namespace {
class CameraProbeSink final : public rtc::VideoSinkInterface<webrtc::VideoFrame>
{
public:
    void OnFrame(const webrtc::VideoFrame &frame) override
    {
        width.store(frame.width());
        height.store(frame.height());
        frames.fetch_add(1);
    }
    std::atomic<int> width{0};
    std::atomic<int> height{0};
    std::atomic<int> frames{0};
};
}

int main(int argc, char *argv[])
{
    if (argc == 2 && std::strcmp(argv[1], "--verify-chat-links") == 0) {
        QCoreApplication app(argc, argv);
        QFile script(QStringLiteral(":/qml/js/ChatLinks.js"));
        if (!script.open(QIODevice::ReadOnly)) return 2;
        QString source = QString::fromUtf8(script.readAll());
        source.remove(QStringLiteral(".pragma library"));
        QJSEngine engine;
        if (engine.evaluate(source).isError()) return 2;
        QJSValue formatter = engine.globalObject().property(QStringLiteral("format"));
        auto format = [&](const QString &text) { return formatter.call({QJSValue(text)}).toString(); };
        const bool ok = format(QStringLiteral("Привет <b>&\nмир")) == QStringLiteral("Привет &lt;b&gt;&amp;<br/>мир")
            && format(QStringLiteral("https://example.org/?a=1&b=2.")) == QStringLiteral("<a href=\"https://example.org/?a=1&amp;b=2\">https://example.org/?a=1&amp;b=2</a>.")
            && format(QStringLiteral("(www.example.org/test)")) == QStringLiteral("(<a href=\"https://www.example.org/test\">www.example.org/test</a>)")
            && format(QStringLiteral("https://example.org/A_(B)")) == QStringLiteral("<a href=\"https://example.org/A_(B)\">https://example.org/A_(B)</a>")
            && !format(QStringLiteral("javascript:alert(1) file:///etc/passwd")).contains(QStringLiteral("<a "))
            && !format(QStringLiteral("<img src=x onerror=alert(1)>" )).contains(QStringLiteral("<img"))
            && format(QStringLiteral("https://a.example http://b.example")).count(QStringLiteral("<a ")) == 2;
        std::fprintf(stdout, "Chat links: %s\n", ok ? "OK" : "FAILED");
        return ok ? 0 : 2;
    }
    if (argc == 2 && std::strcmp(argv[1], "--verify-log-storage") == 0) {
        QCoreApplication app(argc, argv);
        const bool ok = PersistentLog::verifyStorage();
        std::fprintf(stdout, "Persistent log: %s\n", ok ? "OK" : "FAILED");
        return ok ? 0 : 2;
    }
    if (argc == 2 && std::strcmp(argv[1], "--verify-server-config") == 0) {
        QCoreApplication app(argc, argv);
        ServerConfig config;
        QString error;
        auto parses = [&](const QString &script) { return ServerConfig::fromScript(script, &config, &error); };
        const bool ok = parses(QStringLiteral("var config={hosts:{domain:'meet.example',muc:'conference.meet.example'},websocket:'wss://meet.example/xmpp-websocket'};"))
            && config.domain == QStringLiteral("meet.example")
            && config.authDomain == config.domain
            && !parses(QStringLiteral("var config={websocket:'wss://meet.example/xmpp-websocket'};"))
            && !parses(QStringLiteral("var config={hosts:{domain:'meet.example'},websocket:'wss://meet.example/xmpp-websocket'};"))
            && !parses(QStringLiteral("var config={hosts:{domain:42,muc:'conference.example'},websocket:'wss://meet.example/xmpp-websocket'};"))
            && !parses(QStringLiteral("var config={hosts:{domain:'meet.example',muc:'conference.example'},websocket:'ws://meet.example/xmpp-websocket'};"))
            && !parses(QStringLiteral("var config={hosts:{domain:'meet.example',muc:'conference.example'},websocket:'wss:///xmpp-websocket'};"));
        std::fprintf(stdout, "Server config: %s\n", ok ? "OK" : "FAILED");
        return ok ? 0 : 2;
    }
    if (argc == 2 && std::strcmp(argv[1], "--verify-settings-store") == 0) {
        QCoreApplication app(argc, argv);
        return PersistentSettings::verifyStorage() ? 0 : 2;
    }
    if (argc == 2 && std::strcmp(argv[1], "--verify-room-history") == 0) {
        QCoreApplication app(argc, argv);
        QTemporaryDir directory;
        QSettings settings(directory.path()+"/history.ini",QSettings::IniFormat);
        RoomHistory history(settings);
        const QString server="https://example.org";
        for(int i=0;i<8;++i) history.visit(server,QString::number(i));
        for(int i=0;i<8;++i) history.toggleFavorite(server,QString::number(i));
        for(int i=8;i<13;++i) history.visit(server,QString::number(i));
        int favorites=0,recent=0;
        for(const auto &value:history.rooms()) {
            auto entry=value.toMap();
            favorites+=entry.value("favorite").toBool();
            recent+=!entry.value("favorite").toBool() && entry.value("visited").toLongLong()>0;
        }
        if(favorites!=5 || recent!=5 || history.isFavorite(server,"0") || !history.isFavorite(server,"7")) return 2;
        history.visit(server,"7");
        history.toggleFavorite(server,"7");
        if(history.isFavorite(server,"7") || history.rooms().size()>10) return 3;
        history.remove(server,"7");
        for(const auto &value:history.rooms()) if(value.toMap().value("room").toString()=="7") return 6;
        history.remove(server,"missing");
        settings.sync();
        QSettings reopened(settings.fileName(),QSettings::IniFormat);
        if(RoomHistory(reopened).rooms()!=history.rooms()) return 4;
        // Existing oversized history is bounded on load, too.
        QVariantList legacy;
        for(int i=0;i<20;++i) legacy.append(QVariantMap{{"server",server},{"key",QString::number(i)},{"room",QString::number(i)},{"favorite",true},{"visited",i+1}});
        settings.setValue("rooms/history",legacy);
        RoomHistory migrated(settings);
        if(migrated.rooms().size()!=10 || settings.value("rooms/history").toList().size()!=10) return 5;
        settings.setValue("rooms/history", QVariantList{
            QVariantMap{{"server","http://EXAMPLE.org:80/"},{"room","Eee"},{"favorite",true},{"favoriteAt",10},{"visited",10}},
            QVariantMap{{"server","https://example.org:443"},{"room","eee"},{"visited",20}},
            QVariantMap{{"server","https://other.org"},{"room","Eee"},{"visited",30}}});
        RoomHistory deduplicated(settings);
        if (deduplicated.rooms().size()!=2 || !deduplicated.isFavorite(server,"EEE")) return 7;
        deduplicated.visit("http://example.org", "Eee");
        if (deduplicated.rooms().size()!=2 || !deduplicated.isFavorite(server,"Eee")) return 8;
        deduplicated.toggleFavorite("https://example.org/", "Eee");
        if (deduplicated.isFavorite(server,"Eee") || deduplicated.rooms().size()!=2) return 9;
        deduplicated.remove("https://example.org:443", "Eee");
        if (deduplicated.rooms().size()!=1) return 10;
        qInfo()<<"ROOM_HISTORY_OK";
        return 0;
    }
    if (argc == 2 && std::strcmp(argv[1], "--verify-room-events") == 0) {
        QCoreApplication app(argc, argv);
        return RoomProtocolProbe::run() ? 0 : 2;
    }

    if (argc == 2 && std::strcmp(argv[1], "--verify-camera-capture") == 0) {
        QCoreApplication app(argc, argv);
        VideoSourceStreamCamera camera;
        if (!camera.SetCameraMode(Aurora::StreamCamera::CameraFacing::Front, 640, 480)) {
            std::fprintf(stderr, "Front camera mode: unavailable\n");
            return 2;
        }
        CameraProbeSink sink;
        camera.AddOrUpdateSink(&sink, rtc::VideoSinkWants());
        if (!camera.CaptureStart()) {
            camera.RemoveSink(&sink);
            std::fprintf(stderr, "Front camera capture: failed\n");
            return 2;
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (sink.frames.load() == 0 && std::chrono::steady_clock::now() < deadline) {
            QCoreApplication::processEvents();
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        camera.CaptureStop();
        camera.RemoveSink(&sink);
        std::fprintf(stdout, "Camera frames: %d (%dx%d)\n",
                     sink.frames.load(), sink.width.load(), sink.height.load());
        return sink.frames.load() > 0 ? 0 : 2;
    }
    if (argc == 2 && std::strcmp(argv[1], "--verify-video-engine") == 0) {
        QCoreApplication app(argc, argv);
        Aurora::StreamCamera::CameraManager *cameras = StreamCameraManager();
        if (!cameras) {
            std::fprintf(stderr, "Camera manager: unavailable\n");
            return 2;
        }
        const int cameraCount = cameras->getNumberOfCameras();
        std::fprintf(stdout, "Cameras: %d\n", cameraCount);
        for (int index = 0; index < cameraCount; ++index) {
            Aurora::StreamCamera::CameraInfo info;
            if (cameras->getCameraInfo(static_cast<unsigned int>(index), info))
                std::fprintf(stdout, "Camera %d: %s (%s)\n", index,
                             info.name.c_str(), info.id.c_str());
        }
        auto encoders = webrtc::CreateBuiltinVideoEncoderFactory();
        auto decoders = webrtc::CreateBuiltinVideoDecoderFactory();
        if (!encoders || !decoders) {
            std::fprintf(stderr, "Video codec factories: unavailable\n");
            return 2;
        }
        std::fprintf(stdout, "Video encoders:");
        for (const auto &format : encoders->GetSupportedFormats())
            std::fprintf(stdout, " %s", format.name.c_str());
        std::fprintf(stdout, "\nVideo decoders:");
        for (const auto &format : decoders->GetSupportedFormats())
            std::fprintf(stdout, " %s", format.name.c_str());
        std::fprintf(stdout, "\n");
        return cameraCount > 0 && !decoders->GetSupportedFormats().empty() ? 0 : 2;
    }
    if (argc == 2 && std::strcmp(argv[1], "--verify-audio-engine") == 0) {
        QCoreApplication app(argc, argv);
        if (!rtc::InitializeSSL())
            return 2;
        auto factory = webrtc::CreatePeerConnectionFactory(
                    nullptr, nullptr, nullptr, nullptr,
                    webrtc::CreateBuiltinAudioEncoderFactory(),
                    webrtc::CreateBuiltinAudioDecoderFactory(),
                    nullptr, nullptr, nullptr, nullptr);
        const bool created = static_cast<bool>(factory);
        factory = nullptr;
        rtc::CleanupSSL();
        std::fprintf(stdout, "Audio factory: %s\n", created ? "OK" : "FAILED");
        return created ? 0 : 2;
    }
    if ((argc == 3 || argc == 4 || (argc == 5)
         || (argc == 6 && std::strcmp(argv[1], "--verify-camera-preview") == 0))
            && (std::strcmp(argv[1], "--verify-jingle") == 0
                || std::strcmp(argv[1], "--verify-audio-answer") == 0
                || std::strcmp(argv[1], "--verify-audio-send-answer") == 0
                || std::strcmp(argv[1], "--verify-video-answer") == 0
                || std::strcmp(argv[1], "--verify-video-send-answer") == 0
                || std::strcmp(argv[1], "--verify-source-update") == 0
                || std::strcmp(argv[1], "--verify-muted-controls") == 0
                || std::strcmp(argv[1], "--verify-media-controls") == 0
                || std::strcmp(argv[1], "--verify-camera-preview") == 0)) {
        QCoreApplication app(argc, argv);
        QFile file(QString::fromLocal8Bit(argv[2]));
        if (!file.open(QIODevice::ReadOnly)) {
            qCritical() << "Cannot read Jingle offer";
            return 2;
        }
        QDomDocument document;
        if (!document.setContent(&file, true)) {
            qCritical() << "Invalid Jingle XML";
            return 2;
        }
        JingleAudioOffer offer;
        QString error;
        const bool verifySourceUpdate = std::strcmp(argv[1], "--verify-source-update") == 0;
        const bool verifyMutedControls = std::strcmp(argv[1], "--verify-muted-controls") == 0;
        const bool verifyControls = verifyMutedControls || std::strcmp(argv[1], "--verify-media-controls") == 0;
        const bool verifyPreview = std::strcmp(argv[1], "--verify-camera-preview") == 0;
        const bool sendVideo = verifyPreview || verifyControls
            || std::strcmp(argv[1], "--verify-video-send-answer") == 0;
        const bool includeVideo = verifySourceUpdate || sendVideo
            || std::strcmp(argv[1], "--verify-video-answer") == 0;
        if (!JingleAudioOffer::fromIq(document.documentElement(), &offer, &error, includeVideo)) {
            qCritical() << error;
            return 2;
        }
        webrtc::SdpParseError sdpError;
        std::unique_ptr<webrtc::SessionDescriptionInterface> description =
                webrtc::CreateSessionDescription(webrtc::SdpType::kOffer,
                                                  offer.sdp.toStdString(), &sdpError);
        if (!description) {
            qCritical() << "WebRTC rejected SDP:" << QString::fromStdString(sdpError.description);
            return 2;
        }
        std::fprintf(stdout, "Jingle SDP: OK\n");
        if (std::strcmp(argv[1], "--verify-audio-answer") == 0
                || std::strcmp(argv[1], "--verify-audio-send-answer") == 0
                || includeVideo) {
            const bool sendAudio = verifyControls || std::strcmp(argv[1], "--verify-audio-send-answer") == 0;
            QString answer;
            bool controlsOk = true;
            bool sourceUpdateOk = false;
            std::function<bool(const QString &)> updateSources;
            std::promise<QImage> previewPromise;
            auto previewFuture = previewPromise.get_future();
            std::atomic<bool> previewReceived{false};
            std::atomic<int> mutedPreviewFrames{0};
            QImage previewImage;
            std::function<void()> waitPreview;
            std::function<void(const QImage &)> onPreview;
            if (verifyPreview) {
                if (argc >= 5 && std::strcmp(argv[4], "0") != 0
                        && std::strcmp(argv[4], "90") != 0 && std::strcmp(argv[4], "180") != 0
                        && std::strcmp(argv[4], "270") != 0) {
                    std::fprintf(stderr, "Camera orientation must be 0, 90, 180 or 270\n");
                    return 2;
                }
                onPreview = [&](const QImage &image) {
                    if (!previewReceived.exchange(true)) previewPromise.set_value(image);
                };
                waitPreview = [&]() {
                    if (previewFuture.wait_for(std::chrono::seconds(5)) == std::future_status::ready)
                        previewImage = previewFuture.get();
                };
            }
            if (verifyMutedControls) {
                onPreview = [&](const QImage &) { ++mutedPreviewFrames; };
            }
            if (verifySourceUpdate) {
                waitPreview = [&]() {
                    QString updatedSdp = offer.sdp;
                    if (argc == 4) {
                        QFile updateFile(QString::fromLocal8Bit(argv[3]));
                        QDomDocument updateDocument;
                        JingleAudioOffer update;
                        if (!updateFile.open(QIODevice::ReadOnly) || !updateDocument.setContent(&updateFile, true)
                            || !JingleAudioOffer::fromIq(updateDocument.documentElement(), &update, &error, true)) return;
                        updatedSdp = update.sdp;
                    }
                    updatedSdp.replace("o=- 1 1 IN", "o=- 1 2 IN");
                    sourceUpdateOk = updateSources && updateSources(updatedSdp);
                };
            }
            std::function<void(const std::function<bool(bool, bool)> &)> controls;
            if (verifyControls) {
                controls = [&](const std::function<bool(bool, bool)> &apply) {
                    if (verifyMutedControls && mutedPreviewFrames.load() != 0) controlsOk = false;
                    for (int cycle = 0; cycle < 2; ++cycle) {
                        controlsOk = apply(false, false) && controlsOk;
                        const int before = mutedPreviewFrames.load();
                        controlsOk = apply(true, true) && controlsOk;
                        if (verifyMutedControls) {
                            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
                            while (mutedPreviewFrames.load() == before && std::chrono::steady_clock::now() < deadline)
                                std::this_thread::sleep_for(std::chrono::milliseconds(20));
                            controlsOk = mutedPreviewFrames.load() > before && controlsOk;
                        }
                    }
                };
            }
            if (!AudioAnswerProbe::createAnswer(offer, &answer, &error,
                                                 {}, waitPreview, {}, sendAudio, {}, sendVideo,
                                                 controls, onPreview,
                                                 [=]() { return verifyPreview && argc >= 5
                                                         ? QString::fromLocal8Bit(argv[4]).toInt() : 0; },
                                                 verifyPreview && argc == 6 ? QString::fromLocal8Bit(argv[5]) : QString(),
                                                 [&](const std::function<bool(const QString &)> &apply) { updateSources = apply; },
                                                 {}, !verifyMutedControls, !verifyMutedControls)) {
                qCritical() << "Audio answer failed:" << error;
                return 2;
            }
            if (verifySourceUpdate) {
                std::fprintf(stdout, "Source update: %s\n", sourceUpdateOk ? "OK" : "FAILED");
                return sourceUpdateOk ? 0 : 2;
            }
            if (verifyPreview) {
                if (previewImage.isNull()) {
                    std::fprintf(stderr, "Camera preview: no image\n");
                    return 2;
                }
                if (argc >= 4 && !previewImage.save(QString::fromLocal8Bit(argv[3]), "PNG"))
                    return 2;
                std::fprintf(stdout, "Camera preview: OK (%d x %d)\n",
                             previewImage.width(), previewImage.height());
                return 0;
            }
            if (verifyControls) {
                std::fprintf(stdout, "Media controls: %s\n", controlsOk ? "OK" : "FAILED");
                if (!controlsOk) return 2;
            }
            if (argc >= 4) {
                QFile output(QString::fromLocal8Bit(argv[3]));
                if (!output.open(QIODevice::WriteOnly)
                        || output.write(answer.toUtf8()) != answer.toUtf8().size()) {
                    qCritical() << "Cannot write audio answer";
                    return 2;
                }
            }
            if (argc == 5) {
                QString jingle;
                if (!JingleAudioAnswer::fromSdp(
                            answer, offer, QStringLiteral("probe@guest.meet.omp.ru/aurora"),
                            &jingle, &error)) {
                    qCritical() << "Jingle answer failed:" << error;
                    return 2;
                }
                QDomDocument verify;
                if (!verify.setContent(jingle, true)) {
                    qCritical() << "Generated Jingle XML is invalid";
                    return 2;
                }
                QFile output(QString::fromLocal8Bit(argv[4]));
                if (!output.open(QIODevice::WriteOnly)
                        || output.write(jingle.toUtf8()) != jingle.toUtf8().size()) {
                    qCritical() << "Cannot write Jingle answer";
                    return 2;
                }
                std::fprintf(stdout, "Jingle answer: OK\n");
            }
            std::fprintf(stdout, "%s answer: OK (%d bytes)\n",
                         includeVideo ? "Video" : "Audio", answer.toUtf8().size());
        }
        return 0;
    }
    if (argc == 2 && std::strcmp(argv[1], "--verify-meeting-links") == 0) {
        QCoreApplication app(argc, argv);
        MeetingLink link;
        const bool ok = MeetingLink::parse("https://meet.omp.ru/Eee#config.startWithAudioMuted=true", &link)
            && link.server == "https://meet.omp.ru" && link.room == "Eee"
            && MeetingLink::parse("http://meet.omp.ru/Room%20One", &link, {"http://meet.omp.ru"}) && link.room == "Room One"
            && !MeetingLink::parse("https://meet.omp.ru.evil.example/Eee", &link)
            && !MeetingLink::parse("https://user@meet.omp.ru/Eee", &link)
            && !MeetingLink::parse("https://meet.omp.ru/A%2FB", &link)
            && !MeetingLink::parse("file:///Eee", &link)
            && MeetingLink::parsePasted(" https://custom.example.org:8443/Room%20One?token=abc#config.startWithVideoMuted=true ", &link)
            && link.server == "https://custom.example.org:8443" && link.room == "Room One"
            && MeetingLink::parsePasted("http://meet.omp.ru/Eee", &link)
            && link.server == "http://meet.omp.ru" && link.room == "Eee"
            && !MeetingLink::parsePasted("https://custom.example.org/", &link)
            && !MeetingLink::parsePasted("https://user@custom.example.org/Eee", &link)
            && !MeetingLink::parsePasted("https://custom.example.org/A%2FB", &link)
            && !MeetingLink::parsePasted("file:///Eee", &link);
        std::fprintf(stdout, "Meeting links: %s\n", ok ? "OK" : "FAILED");
        return ok ? 0 : 2;
    }
    // Direct SDK invoker launches do not supply RuntimeManager identity.
    // Keep the packaged identity so URI intents also work in this launch mode.
    if (qgetenv("AURORA_APP_ID").isEmpty()) qputenv("AURORA_APP_ID", "ru.nighteugene.jitti");
    if (qgetenv("AURORA_APP_INSTANCE_ID").isEmpty()) qputenv("AURORA_APP_INSTANCE_ID", "ru.nighteugene.jitti");
    QGuiApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("jitti"));
    QCoreApplication::setApplicationVersion(QStringLiteral("1.1.3"));
    QGuiApplication::setApplicationDisplayName(QStringLiteral("Джитти"));
    QCoreApplication::setOrganizationName(QStringLiteral("ru.nighteugene"));

    PersistentLog::install();

    if (argc == 2 && std::strcmp(argv[1], "--verify-reactions") == 0) {
        QQuickView reactionView;
        QQmlComponent component(reactionView.engine(), QUrl(QStringLiteral("qrc:/qml/components/ReactionToast.qml")));
        std::unique_ptr<QObject> reactions(component.create());
        if (!reactions) {
            qWarning() << component.errors();
            return 2;
        }
        auto *reactionItem = qobject_cast<QQuickItem *>(reactions.get());
        if (!reactionItem) return 2;
        reactionItem->setParentItem(reactionView.contentItem());
        reactionView.resize(540, 900);
        reactionView.show();
        reactions->setProperty("width", 540);
        reactions->setProperty("height", 900);
        auto show = [&](const QString &key) {
            return QMetaObject::invokeMethod(reactions.get(), "show",
                Q_ARG(QVariant, QVariant(QStringLiteral("Test"))), Q_ARG(QVariant, QVariant(key)));
        };
        bool ok = true;
        for (int i = 0; i < 60; ++i) ok = show(QStringLiteral("like")) && ok;
        std::fprintf(stdout, "Reaction burst count: %d\n", reactions->property("activeCount").toInt());
        ok = reactions->property("activeCount").toInt() == 50 && ok;
        QMetaObject::invokeMethod(reactions.get(), "clear");
        show(QStringLiteral("invalid"));
        ok = reactions->property("activeCount").toInt() == 0 && ok;
        for (const auto &key : {"like", "clap", "laugh", "surprised", "boo", "silence", "love"})
            ok = show(QString::fromLatin1(key)) && ok;
        ok = reactions->property("activeCount").toInt() == 7 && ok;
        QTimer::singleShot(500, &app, [&]() {
            int images = 0;
            std::function<void(QQuickItem *)> inspect = [&](QQuickItem *item) {
                if (item->property("source").isValid() && item->property("status").isValid()) {
                    ++images;
                    ok = item->property("status").toInt() == 1 && ok;
                }
                for (auto *child : item->childItems()) inspect(child);
            };
            inspect(reactionItem);
            std::fprintf(stdout, "Reaction images: %d, loaded: %s\n", images, ok ? "yes" : "no");
            ok = images == 7 && ok;
        });
        QTimer::singleShot(5500, &app, [&]() {
            std::fprintf(stdout, "Reaction expiry count: %d\n", reactions->property("activeCount").toInt());
            ok = reactions->property("activeCount").toInt() == 0 && ok;
            std::fprintf(stdout, "Reactions: %s (burst limit, clear, seven images, expiry)\n", ok ? "OK" : "FAILED");
            app.exit(ok ? 0 : 2);
        });
        return app.exec();
    }

    // Keep the engine alive until after the controller's camera cleanup.
    std::unique_ptr<QQuickView> view;
    std::unique_ptr<AudioInputController> audioInputs;
    std::unique_ptr<AppController> controller;
    auto showUi = [&]() {
        if (!view) {
            view.reset(new QQuickView);
            audioInputs.reset(new AudioInputController);
            controller.reset(new AppController);
            QObject::connect(controller.get(), &AppController::inRoomChanged, audioInputs.get(), [&]() {
                audioInputs->setConferenceActive(controller->inRoom());
            });
            auto *videoProvider = new VideoFrameProvider;
            view->engine()->addImageProvider(QStringLiteral("jitsi-video"), videoProvider);
            controller->setVideoFrameProvider(videoProvider);
            view->rootContext()->setContextProperty(QStringLiteral("appController"), controller.get());
            view->rootContext()->setContextProperty(QStringLiteral("audioInputs"), audioInputs.get());
            view->setResizeMode(QQuickView::SizeRootObjectToView);
            new KeyboardGesture(view.get());
            view->setSource(QUrl(QStringLiteral("qrc:/qml/main.qml")));
            if (view->status() == QQuickView::Error) { app.exit(1); return false; }
            if (app.primaryScreen()) view->setGeometry(app.primaryScreen()->geometry());
            qInfo() << "Jitti UI created";
        }
        view->showFullScreen();
        view->requestActivate();
        return true;
    };
    auto *dispatcher = RuntimeManager::RuntimeDispatcher::instance();
    dispatcher->registerIntent(QStringLiteral("Start"), [&](const QJsonObject &, const RuntimeManager::RuntimeDispatcher::HandlerCb &reply) {
        showUi(); reply(QJsonObject());
    });
    dispatcher->registerIntent(QStringLiteral("OpenURI"), [&](const QJsonObject &params, const RuntimeManager::RuntimeDispatcher::HandlerCb &reply) {
        if (showUi()) controller->openMeetingLink(params.value(QStringLiteral("uri")).toString());
        reply(QJsonObject());
    });
    const auto dispatcherError = dispatcher->startService();
    if (dispatcherError) { qWarning() << "RuntimeDispatcher:" << dispatcherError.message(); return 1; }
    if (!showUi()) return 1;
    for (int i = 1; i < argc; ++i) {
        const QString argument = QString::fromLocal8Bit(argv[i]);
        if (argument.startsWith("https://") || argument.startsWith("http://")) controller->openMeetingLink(argument);
    }
    return app.exec();
}
