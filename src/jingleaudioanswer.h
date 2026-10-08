#pragma once

#include "jingleaudiooffer.h"

struct JingleAudioAnswer
{
    static bool fromSdp(const QString &sdp, const JingleAudioOffer &offer,
                        const QString &responderJid, QString *xml, QString *error,
                        const QString &sourceOwner = QString());
};
