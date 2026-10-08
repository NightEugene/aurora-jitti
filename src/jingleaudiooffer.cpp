#include "jingleaudiooffer.h"
#include <QMap>
#include <QSet>

#include <QStringList>

namespace {
const QString kJingle = QStringLiteral("urn:xmpp:jingle:1");
const QString kRtp = QStringLiteral("urn:xmpp:jingle:apps:rtp:1");
const QString kIce = QStringLiteral("urn:xmpp:jingle:transports:ice-udp:1");
const QString kDtls = QStringLiteral("urn:xmpp:jingle:apps:dtls:0");
const QString kHeaderExtensions = QStringLiteral("urn:xmpp:jingle:apps:rtp:rtp-hdrext:0");
const QString kFeedback = QStringLiteral("urn:xmpp:jingle:apps:rtp:rtcp-fb:0");

QDomElement childWithNamespace(const QDomElement &parent, const QString &name,
                               const QString &nameSpace)
{
    for (QDomElement child = parent.firstChildElement(); !child.isNull();
         child = child.nextSiblingElement()) {
        if (child.localName() == name && child.namespaceURI() == nameSpace)
            return child;
    }
    return QDomElement();
}

bool require(bool condition, const QString &message, QString *error)
{
    if (!condition && error)
        *error = message;
    return condition;
}

bool appendVideo(const QDomElement &video, QStringList *lines, QString *error)
{
    const QDomElement description = childWithNamespace(video, QStringLiteral("description"), kRtp);
    const QDomElement transport = childWithNamespace(video, QStringLiteral("transport"), kIce);
    const QDomElement fingerprint = childWithNamespace(transport, QStringLiteral("fingerprint"), kDtls);
    if (!require(!description.isNull() && !transport.isNull() && !fingerprint.isNull(),
                 QStringLiteral("В видеоприглашении нет RTP, ICE или DTLS параметров."), error))
        return false;
    QString selectedId;
    for (const QString &preferred : {QStringLiteral("VP8"), QStringLiteral("VP9"),
                                     QStringLiteral("H264"), QStringLiteral("AV1")}) {
        for (QDomElement payload = description.firstChildElement(); !payload.isNull();
             payload = payload.nextSiblingElement()) {
            if (payload.localName() == QStringLiteral("payload-type")
                    && payload.namespaceURI() == kRtp
                    && payload.attribute(QStringLiteral("name")).compare(preferred,
                                                       Qt::CaseInsensitive) == 0) {
                selectedId = payload.attribute(QStringLiteral("id"));
                break;
            }
        }
        if (!selectedId.isEmpty()) break;
    }
    if (!require(!selectedId.isEmpty(), QStringLiteral("Jingle не содержит поддерживаемого видеокодека."), error))
        return false;
    QStringList acceptedIds;
    for (QDomElement payload = description.firstChildElement(); !payload.isNull(); payload = payload.nextSiblingElement()) {
        if (payload.localName() != QStringLiteral("payload-type")) continue;
        const QString codec = payload.attribute(QStringLiteral("name")).toUpper();
        if (QStringList{QStringLiteral("VP9"), QStringLiteral("VP8"), QStringLiteral("H264"), QStringLiteral("AV1")}.contains(codec))
            acceptedIds << payload.attribute(QStringLiteral("id"));
    }
    const QStringList primaryIds = acceptedIds;
    for (QDomElement payload = description.firstChildElement(); !payload.isNull(); payload = payload.nextSiblingElement()) {
        if (payload.localName() != QStringLiteral("payload-type")
            || payload.attribute(QStringLiteral("name")).compare(QStringLiteral("rtx"), Qt::CaseInsensitive) != 0) continue;
        for (QDomElement parameter = payload.firstChildElement(); !parameter.isNull(); parameter = parameter.nextSiblingElement()) {
            if (parameter.localName() == QStringLiteral("parameter")
                && parameter.attribute(QStringLiteral("name")) == QStringLiteral("apt")
                && primaryIds.contains(parameter.attribute(QStringLiteral("value"))))
                acceptedIds << payload.attribute(QStringLiteral("id"));
        }
    }
    QStringList ids, codecLines;
    for (QDomElement payload = description.firstChildElement(); !payload.isNull();
         payload = payload.nextSiblingElement()) {
        if (payload.localName() != QStringLiteral("payload-type") || payload.namespaceURI() != kRtp)
            continue;
        const QString id = payload.attribute(QStringLiteral("id"));
        const QString codec = payload.attribute(QStringLiteral("name"));
        const QString rate = payload.attribute(QStringLiteral("clockrate"));
        if (!acceptedIds.contains(id) || codec.isEmpty() || rate.isEmpty())
            continue;
        ids << id;
        codecLines << QStringLiteral("a=rtpmap:%1 %2/%3").arg(id, codec, rate);
        QStringList parameters;
        for (QDomElement item = payload.firstChildElement(); !item.isNull();
             item = item.nextSiblingElement()) {
            if (item.localName() == QStringLiteral("parameter") && item.namespaceURI() == kRtp)
                parameters << QStringLiteral("%1=%2")
                    .arg(item.attribute(QStringLiteral("name")), item.attribute(QStringLiteral("value")));
            else if (item.localName() == QStringLiteral("rtcp-fb") && item.namespaceURI() == kFeedback) {
                QString feedback = QStringLiteral("a=rtcp-fb:%1 %2")
                    .arg(id, item.attribute(QStringLiteral("type")));
                const QString subtype = item.attribute(QStringLiteral("subtype"));
                if (!subtype.isEmpty()) feedback += QStringLiteral(" %1").arg(subtype);
                codecLines << feedback;
            }
        }
        if (!parameters.isEmpty())
            codecLines << QStringLiteral("a=fmtp:%1 %2").arg(id, parameters.join(';'));
    }
    if (!require(!ids.isEmpty(), QStringLiteral("Jingle не содержит видеокодеков."), error))
        return false;
    ids.removeAll(selectedId);
    ids.prepend(selectedId);
    *lines << QStringLiteral("m=video 9 UDP/TLS/RTP/SAVPF %1").arg(ids.join(' '))
           << QStringLiteral("c=IN IP4 0.0.0.0")
           << QStringLiteral("a=mid:video")
           << QStringLiteral("a=sendrecv")
           << QStringLiteral("a=rtcp-mux")
           << QStringLiteral("a=ice-ufrag:%1").arg(transport.attribute(QStringLiteral("ufrag")))
           << QStringLiteral("a=ice-pwd:%1").arg(transport.attribute(QStringLiteral("pwd")))
           << QStringLiteral("a=fingerprint:%1 %2")
              .arg(fingerprint.attribute(QStringLiteral("hash")), fingerprint.text().trimmed())
           << QStringLiteral("a=setup:%1").arg(fingerprint.attribute(QStringLiteral("setup")));
    *lines << codecLines;
    // Plan B receives a single primary SSRC per track. Split additional
    // primary encodings into tracks while keeping each FID repair pair intact.
    QMap<QString, QString> primaryForSsrc;
    QMap<QString, QSet<QString>> primariesForMsid;
    for (QDomElement group = description.firstChildElement(); !group.isNull(); group = group.nextSiblingElement()) {
        if (group.localName() != QStringLiteral("ssrc-group")
            || group.attribute(QStringLiteral("semantics")) != QStringLiteral("FID")) continue;
        const QDomElement primary = group.firstChildElement();
        const QDomElement repair = primary.nextSiblingElement();
        if (!primary.isNull() && !repair.isNull())
            primaryForSsrc[repair.attribute(QStringLiteral("ssrc"))] = primary.attribute(QStringLiteral("ssrc"));
    }
    for (QDomElement source = description.firstChildElement(); !source.isNull(); source = source.nextSiblingElement()) {
        if (source.localName() != QStringLiteral("source")) continue;
        const QString ssrc = source.attribute(QStringLiteral("ssrc"));
        const QString primary = primaryForSsrc.value(ssrc, ssrc);
        for (QDomElement parameter = source.firstChildElement(); !parameter.isNull(); parameter = parameter.nextSiblingElement())
            if (parameter.localName() == QStringLiteral("parameter") && parameter.attribute(QStringLiteral("name")) == QStringLiteral("msid"))
                primariesForMsid[parameter.attribute(QStringLiteral("value"))].insert(primary);
    }
    QStringList primarySourceLines, repairSourceLines;
    for (QDomElement child = description.firstChildElement(); !child.isNull();
         child = child.nextSiblingElement()) {
        if (child.localName() == QStringLiteral("rtp-hdrext") && child.namespaceURI() == kHeaderExtensions)
            *lines << QStringLiteral("a=extmap:%1 %2")
                .arg(child.attribute(QStringLiteral("id")), child.attribute(QStringLiteral("uri")));
        else if (child.localName() == QStringLiteral("extmap-allow-mixed")
                 && child.namespaceURI() == kHeaderExtensions)
            *lines << QStringLiteral("a=extmap-allow-mixed");
        else if (child.localName() == QStringLiteral("ssrc-group")
                 && child.namespaceURI() == QStringLiteral("urn:xmpp:jingle:apps:rtp:ssma:0")) {
            if (child.attribute(QStringLiteral("semantics")) == QStringLiteral("SIM")) continue;
            QStringList ssrcs;
            for (QDomElement source = child.firstChildElement(); !source.isNull(); source = source.nextSiblingElement())
                if (source.localName() == QStringLiteral("source")) ssrcs << source.attribute(QStringLiteral("ssrc"));
            if (!ssrcs.isEmpty())
                *lines << QStringLiteral("a=ssrc-group:%1 %2").arg(child.attribute(QStringLiteral("semantics")), ssrcs.join(' '));
        }
        else if (child.localName() == QStringLiteral("source")
                 && child.namespaceURI() == QStringLiteral("urn:xmpp:jingle:apps:rtp:ssma:0")) {
            const QString ssrc = child.attribute(QStringLiteral("ssrc"));
            for (QDomElement item = child.firstChildElement(); !item.isNull();
                 item = item.nextSiblingElement()) {
                if (item.localName() == QStringLiteral("parameter")) {
                    QString value = item.attribute(QStringLiteral("value"));
                    if (item.attribute(QStringLiteral("name")) == QStringLiteral("msid")
                        && primariesForMsid.value(value).size() > 1) {
                        const QString suffix = QStringLiteral("--ssrc-") + primaryForSsrc.value(ssrc, ssrc);
                        const QStringList parts = value.split(' ', QString::SkipEmptyParts);
                        if (parts.size() == 2) value = parts[0] + suffix + ' ' + parts[1] + suffix;
                    }
                    QStringList &sourceLines = primaryForSsrc.contains(ssrc) ? repairSourceLines : primarySourceLines;
                    sourceLines << QStringLiteral("a=ssrc:%1 %2:%3")
                        .arg(ssrc, item.attribute(QStringLiteral("name")), value);
                }
            }
        }
    }
    *lines << primarySourceLines << repairSourceLines;
    for (QDomElement candidate = transport.firstChildElement(); !candidate.isNull();
         candidate = candidate.nextSiblingElement()) {
        if (candidate.localName() != QStringLiteral("candidate") || candidate.namespaceURI() != kIce)
            continue;
        QString line = QStringLiteral("a=candidate:%1 %2 %3 %4 %5 %6 typ %7")
            .arg(candidate.attribute(QStringLiteral("foundation")),
                 candidate.attribute(QStringLiteral("component")),
                 candidate.attribute(QStringLiteral("protocol")).toUpper(),
                 candidate.attribute(QStringLiteral("priority")),
                 candidate.attribute(QStringLiteral("ip")),
                 candidate.attribute(QStringLiteral("port")),
                 candidate.attribute(QStringLiteral("type")));
        const QString relatedAddress = candidate.attribute(QStringLiteral("rel-addr"));
        const QString relatedPort = candidate.attribute(QStringLiteral("rel-port"));
        if (!relatedAddress.isEmpty() && !relatedPort.isEmpty())
            line += QStringLiteral(" raddr %1 rport %2").arg(relatedAddress, relatedPort);
        *lines << line;
    }
    return true;
}
}

bool JingleAudioOffer::fromIq(const QDomElement &iq, JingleAudioOffer *offer, QString *error,
                              bool includeVideo)
{
    if (!require(offer && iq.localName() == QStringLiteral("iq")
                 && iq.attribute(QStringLiteral("type")) == QStringLiteral("set"),
                 QStringLiteral("Ожидался Jingle IQ типа set."), error))
        return false;
    const QDomElement jingle = childWithNamespace(iq, QStringLiteral("jingle"), kJingle);
    if (!require(!jingle.isNull()
                 && jingle.attribute(QStringLiteral("action")) == QStringLiteral("session-initiate"),
                 QStringLiteral("Ожидалось Jingle session-initiate."), error))
        return false;

    QDomElement audio;
    for (QDomElement content = jingle.firstChildElement(); !content.isNull();
         content = content.nextSiblingElement()) {
        if (content.localName() != QStringLiteral("content")
                || content.attribute(QStringLiteral("name")) != QStringLiteral("audio"))
            continue;
        audio = content;
        break;
    }
    if (!require(!audio.isNull(), QStringLiteral("В Jingle нет аудиоканала."), error))
        return false;
    QDomElement video;
    if (includeVideo) {
        for (QDomElement content = jingle.firstChildElement(); !content.isNull();
             content = content.nextSiblingElement()) {
            if (content.localName() == QStringLiteral("content")
                    && content.attribute(QStringLiteral("name")) == QStringLiteral("video")) {
                video = content;
                break;
            }
        }
        if (!require(!video.isNull(), QStringLiteral("В Jingle нет видеоканала."), error))
            return false;
    }
    const QDomElement description = childWithNamespace(audio, QStringLiteral("description"), kRtp);
    const QDomElement transport = childWithNamespace(audio, QStringLiteral("transport"), kIce);
    const QDomElement fingerprint = childWithNamespace(transport, QStringLiteral("fingerprint"), kDtls);
    if (!require(!description.isNull() && !transport.isNull() && !fingerprint.isNull()
                 && !transport.attribute(QStringLiteral("ufrag")).isEmpty()
                 && !transport.attribute(QStringLiteral("pwd")).isEmpty()
                 && !fingerprint.text().trimmed().isEmpty(),
                 QStringLiteral("В аудиоприглашении нет RTP, ICE или DTLS параметров."), error))
        return false;

    QStringList payloadIds;
    QStringList mediaLines;
    for (QDomElement payload = description.firstChildElement(); !payload.isNull();
         payload = payload.nextSiblingElement()) {
        if (payload.localName() != QStringLiteral("payload-type")
                || payload.namespaceURI() != kRtp)
            continue;
        const QString id = payload.attribute(QStringLiteral("id"));
        const QString codec = payload.attribute(QStringLiteral("name"));
        const QString rate = payload.attribute(QStringLiteral("clockrate"));
        if (id.isEmpty() || codec.isEmpty() || rate.isEmpty())
            continue;
        payloadIds << id;
        QString rtpmap = QStringLiteral("a=rtpmap:%1 %2/%3")
                .arg(id, codec, rate);
        const QString channels = payload.attribute(QStringLiteral("channels"));
        if (!channels.isEmpty() && channels != QStringLiteral("1"))
            rtpmap += QStringLiteral("/%1").arg(channels);
        mediaLines << rtpmap;
        QStringList parameters;
        for (QDomElement parameter = payload.firstChildElement(); !parameter.isNull();
             parameter = parameter.nextSiblingElement()) {
            if (parameter.localName() == QStringLiteral("parameter")
                    && parameter.namespaceURI() == kRtp)
                parameters << QStringLiteral("%1=%2")
                                  .arg(parameter.attribute(QStringLiteral("name")),
                                       parameter.attribute(QStringLiteral("value")));
        }
        if (!parameters.isEmpty())
            mediaLines << QStringLiteral("a=fmtp:%1 %2").arg(id, parameters.join(';'));
    }
    if (!require(!payloadIds.isEmpty(), QStringLiteral("Jingle не содержит аудиокодеков."), error))
        return false;

    QStringList lines;
    lines << QStringLiteral("v=0")
          << QStringLiteral("o=- 1 1 IN IP4 0.0.0.0")
          << QStringLiteral("s=-")
          << QStringLiteral("t=0 0")
          << (includeVideo ? QStringLiteral("a=group:BUNDLE audio video")
                           : QStringLiteral("a=group:BUNDLE audio"))
          << QStringLiteral("a=msid-semantic: WMS *")
          << QStringLiteral("m=audio 9 UDP/TLS/RTP/SAVPF %1").arg(payloadIds.join(' '))
          << QStringLiteral("c=IN IP4 0.0.0.0")
          << QStringLiteral("a=mid:audio")
          << QStringLiteral("a=sendrecv")
          << QStringLiteral("a=rtcp-mux")
          << QStringLiteral("a=ice-ufrag:%1").arg(transport.attribute(QStringLiteral("ufrag")))
          << QStringLiteral("a=ice-pwd:%1").arg(transport.attribute(QStringLiteral("pwd")))
          << QStringLiteral("a=fingerprint:%1 %2")
                 .arg(fingerprint.attribute(QStringLiteral("hash")), fingerprint.text().trimmed())
          << QStringLiteral("a=setup:%1").arg(fingerprint.attribute(QStringLiteral("setup")));
    lines << mediaLines;

    for (QDomElement child = description.firstChildElement(); !child.isNull();
         child = child.nextSiblingElement()) {
        if (child.localName() == QStringLiteral("rtp-hdrext")
                && child.namespaceURI() == kHeaderExtensions) {
            lines << QStringLiteral("a=extmap:%1 %2")
                         .arg(child.attribute(QStringLiteral("id")),
                              child.attribute(QStringLiteral("uri")));
        } else if (child.localName() == QStringLiteral("extmap-allow-mixed")
                   && child.namespaceURI() == kHeaderExtensions) {
            lines << QStringLiteral("a=extmap-allow-mixed");
        } else if (child.localName() == QStringLiteral("source")
                   && child.namespaceURI() == QStringLiteral("urn:xmpp:jingle:apps:rtp:ssma:0")) {
            const QString ssrc = child.attribute(QStringLiteral("ssrc"));
            const QDomElement msid = childWithNamespace(child, QStringLiteral("parameter"), kRtp);
            if (!ssrc.isEmpty() && msid.attribute(QStringLiteral("name")) == QStringLiteral("msid"))
                lines << QStringLiteral("a=ssrc:%1 msid:%2")
                             .arg(ssrc, msid.attribute(QStringLiteral("value")));
        }
    }

    for (QDomElement candidate = transport.firstChildElement(); !candidate.isNull();
         candidate = candidate.nextSiblingElement()) {
        if (candidate.localName() != QStringLiteral("candidate")
                || candidate.namespaceURI() != kIce)
            continue;
        QString line = QStringLiteral("a=candidate:%1 %2 %3 %4 %5 %6 typ %7")
                .arg(candidate.attribute(QStringLiteral("foundation")),
                     candidate.attribute(QStringLiteral("component")),
                     candidate.attribute(QStringLiteral("protocol")).toUpper(),
                     candidate.attribute(QStringLiteral("priority")),
                     candidate.attribute(QStringLiteral("ip")),
                     candidate.attribute(QStringLiteral("port")),
                     candidate.attribute(QStringLiteral("type")));
        const QString relatedAddress = candidate.attribute(QStringLiteral("rel-addr"));
        const QString relatedPort = candidate.attribute(QStringLiteral("rel-port"));
        if (!relatedAddress.isEmpty() && !relatedPort.isEmpty())
            line += QStringLiteral(" raddr %1 rport %2").arg(relatedAddress, relatedPort);
        lines << line;
    }
    if (includeVideo && !appendVideo(video, &lines, error))
        return false;

    JingleAudioOffer parsed;
    parsed.iqId = iq.attribute(QStringLiteral("id"));
    parsed.from = iq.attribute(QStringLiteral("from"));
    parsed.initiator = jingle.attribute(QStringLiteral("initiator"));
    parsed.sid = jingle.attribute(QStringLiteral("sid"));
    parsed.sdp = lines.join(QStringLiteral("\r\n")) + QStringLiteral("\r\n");
    parsed.includesVideo = includeVideo;
    *offer = parsed;
    return true;
}
