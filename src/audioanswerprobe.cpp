#include "audioanswerprobe.h"
#include "persistentsettings.h"

#undef emit
#include <api/audio_codecs/builtin_audio_decoder_factory.h>
#include <api/audio_codecs/builtin_audio_encoder_factory.h>
#include <api/audio_options.h>
#include <api/transport/bitrate_settings.h>
#include <api/video_codecs/builtin_video_decoder_factory.h>
#include <api/video_codecs/builtin_video_encoder_factory.h>
#include <api/video_codecs/video_encoder.h>
#include <algorithm>
#include <api/create_peerconnection_factory.h>
#include <api/jsep.h>
#include <api/peer_connection_interface.h>
#include <api/set_local_description_observer_interface.h>
#include <api/set_remote_description_observer_interface.h>
#include <rtc_base/ref_counted_object.h>
#include <rtc_base/ssl_adapter.h>
#include <rtc_base/thread.h>
#include <libyuv/convert_argb.h>
#include <aurora/VideoSourceStreamCamera.h>
#include <pc/video_track_source.h>
#include <api/video/i420_buffer.h>
#include <aurora/StreamCameraVideoBufferNative.h>
#include <rtc_base/time_utils.h>
#include <QDebug>
#include <QTransform>
#include <QUuid>

#include <chrono>
#include <atomic>
#include <future>
#include <memory>
#include <mutex>
#include <vector>

namespace {
QString videoCodecAnswer(const QString &answer, const QString &offer)
{
    QStringList codecLines;
    QStringList payloads;
    bool video = false;
    for (const QString &line : offer.split(QStringLiteral("\r\n"), QString::SkipEmptyParts)) {
        if (line.startsWith(QStringLiteral("m="))) video = line.startsWith(QStringLiteral("m=video "));
        if (!video) continue;
        if (line.startsWith(QStringLiteral("m=video "))) payloads = line.split(' ').mid(3);
        if (line.startsWith(QStringLiteral("a=rtpmap:")) || line.startsWith(QStringLiteral("a=fmtp:"))
            || line.startsWith(QStringLiteral("a=rtcp-fb:"))) codecLines << line;
    }
    if (payloads.isEmpty()) return answer;
    QStringList result;
    video = false;
    for (const QString &line : answer.split(QStringLiteral("\r\n"), QString::SkipEmptyParts)) {
        if (line.startsWith(QStringLiteral("m="))) video = line.startsWith(QStringLiteral("m=video "));
        if (video && line.startsWith(QStringLiteral("m=video "))) {
            result << line.split(' ').mid(0, 3).join(' ') + ' ' + payloads.join(' ');
            result << codecLines;
        } else if (!video || (!line.startsWith(QStringLiteral("a=rtpmap:"))
                             && !line.startsWith(QStringLiteral("a=fmtp:"))
                             && !line.startsWith(QStringLiteral("a=rtcp-fb:")))) result << line;
    }
    return result.join(QStringLiteral("\r\n")) + QStringLiteral("\r\n");
}

class PreferredVideoEncoderFactory final : public webrtc::VideoEncoderFactory
{
public:
    explicit PreferredVideoEncoderFactory(std::unique_ptr<webrtc::VideoEncoderFactory> factory)
        : wrapped(std::move(factory)) {}
    std::vector<webrtc::SdpVideoFormat> GetSupportedFormats() const override
    {
        auto formats = wrapped->GetSupportedFormats();
        auto rank = [](const webrtc::SdpVideoFormat &format) {
            const QString name = QString::fromStdString(format.name).toUpper();
            const int index = QStringList{QStringLiteral("VP8"), QStringLiteral("VP9"),
                QStringLiteral("H264"), QStringLiteral("AV1")}.indexOf(name);
            return index < 0 ? 4 : index;
        };
        std::stable_sort(formats.begin(), formats.end(), [&](const webrtc::SdpVideoFormat &a, const webrtc::SdpVideoFormat &b) {
            return rank(a) < rank(b);
        });
        return formats;
    }
    CodecSupport QueryCodecSupport(const webrtc::SdpVideoFormat &format,
                                   absl::optional<std::string> mode) const override
    { return wrapped->QueryCodecSupport(format, mode); }
    std::unique_ptr<webrtc::VideoEncoder> CreateVideoEncoder(const webrtc::SdpVideoFormat &format) override
    { return wrapped->CreateVideoEncoder(format); }
private:
    std::unique_ptr<webrtc::VideoEncoderFactory> wrapped;
};

class VideoSink final : public rtc::VideoSinkInterface<webrtc::VideoFrame>
{
public:
    explicit VideoSink(std::function<void(const QImage &)> callback, const QString &name = QStringLiteral("remote"))
        : onImage(std::move(callback)), label(name) {}
    void OnFrame(const webrtc::VideoFrame &frame) override
    {
        if (!onImage) return;
        if (!firstFrameLogged.exchange(true))
            qWarning() << "Jitsi video: first" << label << "frame" << frame.width() << frame.height();
        const auto now = std::chrono::steady_clock::now();
        {
            std::lock_guard<std::mutex> lock(frameMutex);
            if (now - lastFrame < std::chrono::milliseconds(100)) return;
            lastFrame = now;
        }
        const auto buffer = frame.video_frame_buffer()->ToI420();
        if (!buffer) return;
        QImage image(buffer->width(), buffer->height(), QImage::Format_ARGB32);
        if (image.isNull()) return;
        if (libyuv::I420ToARGB(buffer->DataY(), buffer->StrideY(),
                               buffer->DataU(), buffer->StrideU(),
                               buffer->DataV(), buffer->StrideV(),
                               image.bits(), image.bytesPerLine(),
                               buffer->width(), buffer->height()) == 0)
            onImage(frame.rotation() == webrtc::kVideoRotation_0 ? image
                    : image.transformed(QTransform().rotate(static_cast<int>(frame.rotation()))));
    }
private:
    std::function<void(const QImage &)> onImage;
    QString label;
    std::chrono::steady_clock::time_point lastFrame{};
    std::atomic<bool> firstFrameLogged{false};
    std::mutex frameMutex;
};

class CameraFrameProbe final : public rtc::VideoSinkInterface<webrtc::VideoFrame>
{
public:
    void OnFrame(const webrtc::VideoFrame &frame) override
    {
        if (!firstFrameLogged.exchange(true))
            qWarning() << "Jitsi video: first camera frame" << frame.width() << frame.height();
    }
private:
    std::atomic<bool> firstFrameLogged{false};
};

class CameraTrackSource : public webrtc::VideoTrackSource,
                          public rtc::VideoSinkInterface<webrtc::VideoFrame>,
                          public Aurora::StreamCamera::CameraListener
{
public:
    CameraTrackSource(const std::function<void(const QImage &)> &preview,
                      const std::function<int()> &orientation, const QString &id)
        : webrtc::VideoTrackSource(false), previewSink(preview, QStringLiteral("preview")),
          deviceOrientation(orientation), selectedCameraId(id) {}
    ~CameraTrackSource() override { stop(); }
    bool is_screencast() const override { return screenCamera; }
    void onCameraFrame(std::shared_ptr<Aurora::StreamCamera::GraphicBuffer> buffer) override
    {
        auto frame = webrtc::VideoFrame::Builder()
            .set_video_frame_buffer(StreamCameraVideoBufferNative::Create(buffer))
            .set_timestamp_us(rtc::TimeMicros()).set_rotation(webrtc::kVideoRotation_0).build();
        OnFrame(frame);
    }
    void onCameraError(const std::string &error) override
    { qWarning() << "Jitsi camera error:" << QString::fromStdString(error); }
    void onCameraParameterChanged(Aurora::StreamCamera::CameraParameter, const std::string &) override {}
    void OnFrame(const webrtc::VideoFrame &frame) override
    {
        // Mount angle is the correction to apply; GraphicBuffer reports the
        // opposite convention, the rotation already present in its pixels.
        int bufferRotation = (360 - cameraMountAngle) % 360;
        const auto buffer = frame.video_frame_buffer();
        if (buffer->type() == webrtc::VideoFrameBuffer::Type::kNative) {
            const auto *native = static_cast<const StreamCameraVideoBufferNative *>(buffer.get());
            if (native->graphicBuffer_ && native->graphicBuffer_->rotation() != 0)
                bufferRotation = native->graphicBuffer_->rotation();
        }
        const int deviceAngle = deviceOrientation ? deviceOrientation() : 0;
        // ScreenGrab supplies the display correction directly, unlike the
        // physical camera's mount/buffer convention. Use it even in background.
        const int angle = screenCamera ? bufferRotation % 360
            : (720 - bufferRotation + (rearCamera ? -deviceAngle : deviceAngle)) % 360;
        if (angle != lastRotation.exchange(angle))
            qWarning() << "Jitsi camera: rotation" << angle << "device" << deviceAngle
                       << "buffer" << bufferRotation << "screen" << bool(screenCamera);
        webrtc::VideoFrame oriented = frame;
        if (angle != 0) {
            const auto i420 = buffer->ToI420();
            if (!i420) return;
            oriented.set_video_frame_buffer(webrtc::I420Buffer::Rotate(*i420,
                                      static_cast<webrtc::VideoRotation>(angle)));
        }
        oriented.set_rotation(webrtc::kVideoRotation_0);
        broadcaster.OnFrame(oriented);
    }
    void setCameraId(const QString &id)
    {
        if (selectedCameraId == id) return;
        stop();
        selectedCameraId = id;
        lastRotation.store(-1);
    }
    bool start()
    {
        if (started) return true;
        using namespace Aurora::StreamCamera;
        auto *manager = StreamCameraManager();
        CameraInfo selected;
        bool found = false;
        for (int i = 0; i < manager->getNumberOfCameras(); ++i) {
            CameraInfo info;
            if (!manager->getCameraInfo(i, info)) continue;
            if ((!selectedCameraId.isEmpty() && QString::fromStdString(info.id) == selectedCameraId)
                || (selectedCameraId.isEmpty() && info.facing == CameraFacing::Front)) {
                selected = info;
                found = true;
                break;
            }
        }
        if (!found) return false;
        std::vector<CameraCapability> caps;
        if (!manager->queryCapabilities(selected.id, caps) || caps.empty()) return false;
        const int quality = qBound(0, PersistentSettings().value("videoQuality", 1).toInt(), 2);
        screenCamera = selected.facing == CameraFacing::Screen;
        const int targetWidth = screenCamera ? 1280 : quality == 0 ? 320 : quality == 1 ? 640 : 1280;
        const int targetHeight = screenCamera ? 720 : quality == 0 ? 240 : quality == 1 ? 480 : 720;
        const int targetFps = screenCamera ? 15 : quality == 0 ? 15 : 30;
        const auto best = std::min_element(caps.begin(), caps.end(),
            [=](const CameraCapability &a, const CameraCapability &b) {
                auto score = [=](const CameraCapability &c) {
                    return std::abs(int(c.width) - targetWidth) + std::abs(int(c.height) - targetHeight)
                         + 10*std::abs(int(c.fps) - targetFps);
                };
                return score(a) < score(b);
            });
        camera = manager->openCamera(selected.id);
        if (!camera) return false;
        cameraMountAngle = selected.mountAngle;
        rearCamera = selected.facing == CameraFacing::Rear;
        broadcaster.AddOrUpdateSink(&frameProbe, rtc::VideoSinkWants());
        broadcaster.AddOrUpdateSink(&previewSink, rtc::VideoSinkWants());
        camera->setListener(this);
        if (!camera->startCapture(*best)) {
            camera->setListener(nullptr);
            camera.reset();
            return false;
        }
        qWarning() << "Jitsi camera selected:" << QString::fromStdString(selected.id);
        started = true;
        return true;
    }
    void stop()
    {
        if (!started) return;
        camera->stopCapture();
        camera->setListener(nullptr);
        camera.reset();
        started = false;
    }
protected:
    rtc::VideoSourceInterface<webrtc::VideoFrame> *source() override { return &broadcaster; }
private:
    std::shared_ptr<Aurora::StreamCamera::Camera> camera;
    QString selectedCameraId;
    int cameraMountAngle = 0;
    bool rearCamera = false;
    std::atomic<bool> screenCamera{false};
    CameraFrameProbe frameProbe;
    VideoSink previewSink;
    rtc::VideoBroadcaster broadcaster;
    std::function<int()> deviceOrientation;
    std::atomic<int> lastRotation{-1};
    bool started = false;
};

struct PeerObserver final : webrtc::PeerConnectionObserver {
    explicit PeerObserver(std::shared_ptr<std::promise<void>> ice,
                          std::function<void(const QString &)> state,
                          std::function<void(const QString &, const QImage &)> frame)
        : iceCompletion(std::move(ice)), onState(std::move(state)), onVideoFrame(std::move(frame)) {}
    void OnSignalingChange(webrtc::PeerConnectionInterface::SignalingState) override {}
    void OnDataChannel(rtc::scoped_refptr<webrtc::DataChannelInterface>) override {}
    void OnIceGatheringChange(webrtc::PeerConnectionInterface::IceGatheringState state) override
    {
        if (state == webrtc::PeerConnectionInterface::kIceGatheringComplete
                && !iceSignaled.exchange(true))
            iceCompletion->set_value();
    }
    void OnIceCandidate(const webrtc::IceCandidateInterface *) override {}
    void OnAddTrack(rtc::scoped_refptr<webrtc::RtpReceiverInterface> receiver,
                    const std::vector<rtc::scoped_refptr<webrtc::MediaStreamInterface>> &) override
    {
        const auto track = receiver->track();
        qWarning() << "Jitsi media: remote track"
                << (track ? track->kind().c_str() : "null");
        if (!track || track->kind() != webrtc::MediaStreamTrackInterface::kVideoKind)
            return;
        auto videoTrack = rtc::scoped_refptr<webrtc::VideoTrackInterface>(
                    static_cast<webrtc::VideoTrackInterface *>(track.get()));
        for (const auto &attached : videoTracks) {
            if (attached.get() == videoTrack.get()) return;
        }
        const QString id = QString::fromStdString(track->id()).section(QStringLiteral("--ssrc-"), 0, 0);
        auto sink = std::unique_ptr<VideoSink>(new VideoSink(
            [this, id](const QImage &frame) { if (onVideoFrame) onVideoFrame(id, frame); }, id));
        videoTrack->AddOrUpdateSink(sink.get(), rtc::VideoSinkWants());
        videoTracks.push_back(videoTrack);
        videoSinks.push_back(std::move(sink));
        qWarning() << "Jitsi video: remote sink attached" << id;
    }
    void detachVideo()
    {
        for (size_t i = 0; i < videoTracks.size(); ++i)
            videoTracks[i]->RemoveSink(videoSinks[i].get());
        videoTracks.clear();
        videoSinks.clear();
    }
    void OnRemoveTrack(rtc::scoped_refptr<webrtc::RtpReceiverInterface> receiver) override
    {
        for (size_t i = 0; i < videoTracks.size(); ++i) {
            if (videoTracks[i].get() != receiver->track().get()) continue;
            videoTracks[i]->RemoveSink(videoSinks[i].get());
            videoTracks.erase(videoTracks.begin() + i);
            videoSinks.erase(videoSinks.begin() + i);
            break;
        }
    }
    void OnIceConnectionChange(webrtc::PeerConnectionInterface::IceConnectionState state) override
    {
        qWarning() << "Jitsi media: ICE state" << static_cast<int>(state);
        if (onConnectivity) {
            if (state == webrtc::PeerConnectionInterface::kIceConnectionConnected
                    || state == webrtc::PeerConnectionInterface::kIceConnectionCompleted)
                onConnectivity(true);
            else if (state == webrtc::PeerConnectionInterface::kIceConnectionFailed
                     || state == webrtc::PeerConnectionInterface::kIceConnectionDisconnected)
                onConnectivity(false);
        }
        if (!onState) return;
        switch (state) {
        case webrtc::PeerConnectionInterface::kIceConnectionChecking:
            onState(QStringLiteral("Проверяю сетевой путь для медиа…")); break;
        case webrtc::PeerConnectionInterface::kIceConnectionConnected:
        case webrtc::PeerConnectionInterface::kIceConnectionCompleted:
            onState(QStringLiteral("Медиаканал ICE подключён.")); break;
        case webrtc::PeerConnectionInterface::kIceConnectionFailed:
            onState(QStringLiteral("Не удалось подключить медиаканал ICE.")); break;
        case webrtc::PeerConnectionInterface::kIceConnectionDisconnected:
            onState(QStringLiteral("Медиаканал ICE разорван.")); break;
        default: break;
        }
    }
    std::shared_ptr<std::promise<void>> iceCompletion;
    std::function<void(const QString &)> onState;
    std::function<void(bool)> onConnectivity;
    std::function<void(const QString &, const QImage &)> onVideoFrame;
    std::vector<std::unique_ptr<VideoSink>> videoSinks;
    std::vector<rtc::scoped_refptr<webrtc::VideoTrackInterface>> videoTracks;
    std::atomic<bool> iceSignaled{false};
};

class RemoteObserver : public webrtc::SetRemoteDescriptionObserverInterface
{
public:
    explicit RemoteObserver(std::shared_ptr<std::promise<QString>> completion)
        : m_completion(std::move(completion)) {}
    void OnSetRemoteDescriptionComplete(webrtc::RTCError result) override
    {
        m_completion->set_value(result.ok() ? QString()
                           : QString::fromStdString(result.message()));
    }
private:
    std::shared_ptr<std::promise<QString>> m_completion;
};

class AnswerObserver : public webrtc::CreateSessionDescriptionObserver
{
public:
    explicit AnswerObserver(std::shared_ptr<std::promise<QString>> completion)
        : m_completion(std::move(completion)) {}
    void OnSuccess(webrtc::SessionDescriptionInterface *description) override
    {
        std::unique_ptr<webrtc::SessionDescriptionInterface> owned(description);
        std::string sdp;
        owned->ToString(&sdp);
        m_completion->set_value(QString::fromStdString(sdp));
    }
    void OnFailure(webrtc::RTCError result) override
    {
        m_completion->set_value(QStringLiteral("ERROR: ")
                                + QString::fromStdString(result.message()));
    }
private:
    std::shared_ptr<std::promise<QString>> m_completion;
};

class LocalObserver : public webrtc::SetLocalDescriptionObserverInterface
{
public:
    explicit LocalObserver(std::shared_ptr<std::promise<QString>> completion)
        : m_completion(std::move(completion)) {}
    void OnSetLocalDescriptionComplete(webrtc::RTCError result) override
    {
        m_completion->set_value(result.ok() ? QString()
                           : QString::fromStdString(result.message()));
    }
private:
    std::shared_ptr<std::promise<QString>> m_completion;
};
}

bool AudioAnswerProbe::createAnswer(const JingleAudioOffer &offer, QString *answer, QString *error,
                                    const std::function<void(const QString &)> &ready,
                                    const std::function<void()> &keepAlive,
                                    const std::function<void(const QString &)> &stateChanged,
                                    bool sendAudio,
                                    const std::function<void(const QString &, const QImage &)> &videoFrame,
                                    bool sendVideo,
                                    const std::function<void(const std::function<bool(bool, bool)> &)> &mediaLoop,
                                    const std::function<void(const QImage &)> &localVideoFrame,
                                    const std::function<int()> &cameraOrientation, const QString &cameraId,
                                    const std::function<void(const std::function<bool(const QString &)> &)> &sourceUpdater,
                                    const std::function<void(bool)> &mediaConnectivity,
                                    bool initialAudioEnabled, bool initialVideoEnabled,
                                    const std::function<QString()> &cameraIdProvider)
{
    if (!rtc::InitializeSSL()) {
        if (error) *error = QStringLiteral("Не удалось инициализировать WebRTC TLS.");
        return false;
    }

    auto network = rtc::Thread::CreateWithSocketServer();
    auto worker = rtc::Thread::Create();
    auto signaling = rtc::Thread::Create();
    if (!network->Start() || !worker->Start() || !signaling->Start()) {
        if (error) *error = QStringLiteral("Не удалось запустить потоки WebRTC.");
        rtc::CleanupSSL();
        return false;
    }

    bool success = false;
    std::unique_ptr<PeerObserver> observer;
    {
        auto videoEncoder = offer.includesVideo ? webrtc::CreateBuiltinVideoEncoderFactory()
            : std::unique_ptr<webrtc::VideoEncoderFactory>();
        if (videoEncoder)
            videoEncoder.reset(new PreferredVideoEncoderFactory(std::move(videoEncoder)));
        auto videoDecoder = offer.includesVideo ? webrtc::CreateBuiltinVideoDecoderFactory()
            : std::unique_ptr<webrtc::VideoDecoderFactory>();
        auto factory = webrtc::CreatePeerConnectionFactory(
                    network.get(), worker.get(), signaling.get(), nullptr,
                    webrtc::CreateBuiltinAudioEncoderFactory(),
                    webrtc::CreateBuiltinAudioDecoderFactory(),
                    std::move(videoEncoder), std::move(videoDecoder), nullptr, nullptr);
        if (!factory) {
            if (error) *error = QStringLiteral("WebRTC не создал аудиофабрику.");
        } else {
            auto icePromise = std::make_shared<std::promise<void>>();
            auto iceFuture = icePromise->get_future();
            observer.reset(new PeerObserver(icePromise, stateChanged, videoFrame));
            observer->onConnectivity = mediaConnectivity;
            webrtc::PeerConnectionInterface::RTCConfiguration config;
            config.sdp_semantics = webrtc::SdpSemantics::kPlanB_DEPRECATED;
            config.allow_codec_switching = true;
            auto connection = factory->CreatePeerConnectionOrError(
                        config, webrtc::PeerConnectionDependencies(observer.get()));
            if (!connection.ok()) {
                if (error) *error = QString::fromStdString(connection.error().message());
            } else {
                auto peer = connection.value();
                webrtc::BitrateSettings bitrate;
                bitrate.min_bitrate_bps = 64000;
                const int quality = qBound(0, PersistentSettings().value("videoQuality", 1).toInt(), 2);
                bitrate.start_bitrate_bps = quality == 0 ? 200000 : quality == 1 ? 500000 : 1000000;
                bitrate.max_bitrate_bps = quality == 0 ? 400000 : quality == 1 ? 1500000 : 2500000;
                const auto bitrateResult = peer->SetBitrate(bitrate);
                qWarning() << "Jitsi media: send bitrate capped at" << bitrate.max_bitrate_bps.value() << bitrateResult.ok();
                const std::string mediaId = "aurora-" + QUuid::createUuid()
                        .toString().remove('{').remove('}').remove('-').toStdString();
                rtc::scoped_refptr<webrtc::AudioSourceInterface> microphoneSource;
                rtc::scoped_refptr<webrtc::AudioTrackInterface> microphoneTrack;
                rtc::scoped_refptr<CameraTrackSource> cameraSource;
                rtc::scoped_refptr<webrtc::VideoTrackInterface> cameraTrack;
                auto remotePromise = std::make_shared<std::promise<QString>>();
                auto remoteFuture = remotePromise->get_future();
                auto remote = webrtc::CreateSessionDescription(webrtc::SdpType::kOffer,
                                                               offer.sdp.toStdString());
                rtc::scoped_refptr<RemoteObserver> remoteObserver(
                        new rtc::RefCountedObject<RemoteObserver>(remotePromise));
                peer->SetRemoteDescription(std::move(remote),
                                           remoteObserver);
                if (remoteFuture.wait_for(std::chrono::seconds(10)) != std::future_status::ready) {
                    if (error) *error = QStringLiteral("WebRTC не ответил на установку SDP.");
                } else {
                    const QString remoteError = remoteFuture.get();
                    if (!remoteError.isEmpty()) {
                        if (error) *error = remoteError;
                    } else {
                        bool trackReady = true;
                        if (sendAudio) {
                            microphoneSource = factory->CreateAudioSource(cricket::AudioOptions());
                            if (microphoneSource)
                                microphoneTrack = factory->CreateAudioTrack(mediaId + "-microphone",
                                                                             microphoneSource.get());
                            if (!microphoneTrack) {
                                if (error) *error = QStringLiteral("WebRTC не создал дорожку микрофона.");
                                trackReady = false;
                            } else {
                                microphoneTrack->set_enabled(initialAudioEnabled);
                                auto sender = peer->AddTrack(microphoneTrack, {mediaId});
                                if (!sender.ok()) {
                                    if (error) *error = QString::fromStdString(sender.error().message());
                                    trackReady = false;
                                }
                            }
                        }
                        if (trackReady && sendVideo) {
                            cameraSource = new rtc::RefCountedObject<CameraTrackSource>(localVideoFrame,
                                                                                       cameraOrientation, cameraId);
                            if (initialVideoEnabled && !cameraSource->start()) {
                                qWarning() << "Jitsi video: camera start failed";
                                if (error) *error = QStringLiteral("Не удалось запустить выбранную камеру.");
                                trackReady = false;
                            } else {
                                qWarning() << "Jitsi video: camera track prepared; capture enabled" << initialVideoEnabled;
                                cameraTrack = factory->CreateVideoTrack(mediaId + "-camera", cameraSource.get());
                                if (!cameraTrack) {
                                    if (error) *error = QStringLiteral("WebRTC не создал видеодорожку.");
                                    trackReady = false;
                                } else {
                                    cameraTrack->set_enabled(initialVideoEnabled);
                                    auto sender = peer->AddTrack(cameraTrack, {mediaId});
                                    if (!sender.ok()) {
                                        if (error) *error = QString::fromStdString(sender.error().message());
                                        trackReady = false;
                                    } else qWarning() << "Jitsi video: local track added";
                                }
                            }
                        }
                        if (trackReady) {
                        auto answerPromise = std::make_shared<std::promise<QString>>();
                        auto answerFuture = answerPromise->get_future();
                        rtc::scoped_refptr<AnswerObserver> answerObserver(
                                new rtc::RefCountedObject<AnswerObserver>(answerPromise));
                        peer->CreateAnswer(answerObserver.get(),
                                           webrtc::PeerConnectionInterface::RTCOfferAnswerOptions());
                        if (answerFuture.wait_for(std::chrono::seconds(10)) != std::future_status::ready) {
                            if (error) *error = QStringLiteral("WebRTC не создал аудиоответ.");
                        } else {
                            const QString generated = videoCodecAnswer(answerFuture.get(), offer.sdp);
                            if (generated.startsWith(QStringLiteral("ERROR: "))) {
                                if (error) *error = generated;
                            } else {
                                auto localPromise = std::make_shared<std::promise<QString>>();
                                auto localFuture = localPromise->get_future();
                                rtc::scoped_refptr<LocalObserver> localObserver(
                                        new rtc::RefCountedObject<LocalObserver>(localPromise));
                                auto local = webrtc::CreateSessionDescription(
                                            webrtc::SdpType::kAnswer, generated.toStdString());
                                peer->SetLocalDescription(std::move(local), localObserver);
                                if (localFuture.wait_for(std::chrono::seconds(10))
                                        != std::future_status::ready) {
                                    if (error) *error = QStringLiteral("WebRTC не установил аудиоответ.");
                                } else {
                                    const QString localError = localFuture.get();
                                    if (!localError.isEmpty()) {
                                        if (error) *error = localError;
                                    } else if (iceFuture.wait_for(std::chrono::seconds(10))
                                               != std::future_status::ready) {
                                        if (error) *error = QStringLiteral("WebRTC не завершил сбор ICE.");
                                    } else {
                                        std::string finalSdp;
                                        if (peer->local_description()
                                                && peer->local_description()->ToString(&finalSdp)) {
                                            const QString finalAnswer = QString::fromStdString(finalSdp);
                                            qWarning() << "Jitsi media: answer ready; video"
                                                    << offer.includesVideo << "camera" << sendVideo;
                                            if (answer) *answer = finalAnswer;
                                            success = true;
                                            if (ready) ready(finalAnswer);
                                            if (sourceUpdater) sourceUpdater([&](const QString &sdp) {
                                                auto remote = webrtc::CreateSessionDescription(
                                                    webrtc::SdpType::kOffer, sdp.toStdString());
                                                if (!remote) return false;
                                                auto rp = std::make_shared<std::promise<QString>>();
                                                auto rf = rp->get_future();
                                                rtc::scoped_refptr<RemoteObserver> ro(
                                                    new rtc::RefCountedObject<RemoteObserver>(rp));
                                                peer->SetRemoteDescription(std::move(remote), ro);
                                                if (rf.wait_for(std::chrono::seconds(10)) != std::future_status::ready)
                                                    return false;
                                                const QString re = rf.get();
                                                if (!re.isEmpty()) { qWarning() << "Jitsi sources remote:" << re; return false; }
                                                auto ap = std::make_shared<std::promise<QString>>();
                                                auto af = ap->get_future();
                                                rtc::scoped_refptr<AnswerObserver> ao(
                                                    new rtc::RefCountedObject<AnswerObserver>(ap));
                                                peer->CreateAnswer(ao.get(), webrtc::PeerConnectionInterface::RTCOfferAnswerOptions());
                                                if (af.wait_for(std::chrono::seconds(10)) != std::future_status::ready)
                                                    return false;
                                                const QString answer = videoCodecAnswer(af.get(), sdp);
                                                if (answer.startsWith("ERROR: ")) { qWarning() << "Jitsi sources answer:" << answer; return false; }
                                                auto local = webrtc::CreateSessionDescription(
                                                    webrtc::SdpType::kAnswer, answer.toStdString());
                                                if (!local) return false;
                                                auto lp = std::make_shared<std::promise<QString>>();
                                                auto lf = lp->get_future();
                                                rtc::scoped_refptr<LocalObserver> lo(
                                                    new rtc::RefCountedObject<LocalObserver>(lp));
                                                peer->SetLocalDescription(std::move(local), lo);
                                                if (lf.wait_for(std::chrono::seconds(10)) != std::future_status::ready)
                                                    return false;
                                                const QString le = lf.get();
                                                qWarning() << "Jitsi sources updated:" << (le.isEmpty() ? "OK" : le);
                                                return le.isEmpty();
                                            });
                                            if (mediaLoop) {
                                                mediaLoop([&](bool audioEnabled, bool videoEnabled) {
                                                    if (microphoneTrack) microphoneTrack->set_enabled(audioEnabled);
                                                    if (!cameraTrack) return !videoEnabled;
                                                    if (cameraIdProvider) cameraSource->setCameraId(cameraIdProvider());
                                                    if (!videoEnabled) {
                                                        cameraTrack->set_enabled(false);
                                                        cameraSource->stop();
                                                        return true;
                                                    }
                                                    if (!cameraSource->start()) return false;
                                                    cameraTrack->set_enabled(true);
                                                    return true;
                                                });
                                            } else if (keepAlive) keepAlive();
                                        } else if (error) {
                                            *error = QStringLiteral("WebRTC не вернул локальный SDP.");
                                        }
                                    }
                                }
                            }
                        }
                        }
                    }
                }
                observer->detachVideo();
                if (cameraSource) cameraSource->stop();
                peer->Close();
                peer = nullptr;
                cameraTrack = nullptr;
                cameraSource = nullptr;
                microphoneTrack = nullptr;
                microphoneSource = nullptr;
            }
        }
    }
    signaling->Stop();
    worker->Stop();
    network->Stop();
    observer.reset();
    rtc::CleanupSSL();
    return success;
}

bool AudioAnswerProbe::capturePreview(const QString &cameraId, const std::function<int()> &orientation,
                                      const std::function<void(const QImage &)> &frame,
                                      const std::function<void()> &keepAlive, QString *error)
{
    rtc::scoped_refptr<CameraTrackSource> source(new rtc::RefCountedObject<CameraTrackSource>(frame, orientation, cameraId));
    if (!source->start()) {
        if (error) *error = QStringLiteral("Не удалось открыть камеру для предпросмотра.");
        return false;
    }
    if (keepAlive) keepAlive();
    source->stop();
    return true;
}
