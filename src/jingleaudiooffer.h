#pragma once

#include <QDomElement>
#include <QString>

struct JingleAudioOffer
{
    QString iqId;
    QString from;
    QString initiator;
    QString sid;
    QString sdp;
    bool includesVideo = false;

    static bool fromIq(const QDomElement &iq, JingleAudioOffer *offer, QString *error,
                       bool includeVideo = false);
};
