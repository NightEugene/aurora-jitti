#pragma once

#include "jingleaudiooffer.h"
#include <QImage>
#include <functional>

class AudioAnswerProbe
{
public:
    static bool capturePreview(const QString &cameraId, const std::function<int()> &orientation,
                               const std::function<void(const QImage &)> &frame,
                               const std::function<void()> &keepAlive, QString *error);
    static bool createAnswer(const JingleAudioOffer &offer, QString *answer, QString *error,
                             const std::function<void(const QString &)> &ready = {},
                             const std::function<void()> &keepAlive = {},
                             const std::function<void(const QString &)> &stateChanged = {},
                             bool sendAudio = false,
                             const std::function<void(const QString &, const QImage &)> &videoFrame = {},
                             bool sendVideo = false,
                             const std::function<void(const std::function<bool(bool, bool)> &)> &mediaLoop = {},
                             const std::function<void(const QImage &)> &localVideoFrame = {},
                             const std::function<int()> &cameraOrientation = {},
                             const QString &cameraId = {},
                             const std::function<void(const std::function<bool(const QString &)> &)> &sourceUpdater = {},
                             const std::function<void(bool)> &mediaConnectivity = {},
                             bool initialAudioEnabled = true, bool initialVideoEnabled = true,
                             const std::function<QString()> &cameraIdProvider = {});
};
