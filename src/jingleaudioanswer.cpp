#include "jingleaudioanswer.h"

#include <QDomDocument>
#include <QMap>
#include <QRegExp>
#include <QStringList>
#include <QUuid>

namespace {
QDomElement element(QDomDocument &document, const QString &name, const QString &nameSpace)
{
    return document.createElementNS(nameSpace, name);
}

bool fail(const QString &message, QString *error)
{
    if (error)
        *error = message;
    return false;
}

bool appendVideo(QDomDocument &document, QDomElement &jingle, const QString &sdp,
                 const QString &sourceOwner, QString *error)
{
    QStringList lines;
    bool inVideo = false;
    for (const QString &line : sdp.split(QRegExp(QStringLiteral("[\r\n]+")), QString::SkipEmptyParts)) {
        if (line.startsWith(QStringLiteral("m=")))
            inVideo = line.startsWith(QStringLiteral("m=video "));
        if (inVideo) lines << line;
    }
    QStringList ids, candidates, extensions;
    QMap<QString, QStringList> codecs, parameters, feedback;
    QMap<QString, QMap<QString, QString>> sources;
    QString ufrag, pwd, fingerprint, setup;
    bool receiveOnly = false, sendReceive = false;
    for (const QString &line : lines) {
        if (line.startsWith(QStringLiteral("m=video "))) {
            const QStringList parts = line.split(' ', QString::SkipEmptyParts);
            if (parts.size() > 3) ids = parts.mid(3);
        } else if (line == QStringLiteral("a=recvonly")) {
            receiveOnly = true;
        } else if (line == QStringLiteral("a=sendrecv")) {
            sendReceive = true;
        } else if (line.startsWith(QStringLiteral("a=ice-ufrag:"))) {
            ufrag = line.mid(12);
        } else if (line.startsWith(QStringLiteral("a=ice-pwd:"))) {
            pwd = line.mid(10);
        } else if (line.startsWith(QStringLiteral("a=fingerprint:"))) {
            fingerprint = line.mid(14);
        } else if (line.startsWith(QStringLiteral("a=setup:"))) {
            setup = line.mid(8);
        } else if (line.startsWith(QStringLiteral("a=rtpmap:"))) {
            const QString value = line.mid(9);
            const int space = value.indexOf(' ');
            if (space > 0) codecs.insert(value.left(space), value.mid(space + 1).split('/'));
        } else if (line.startsWith(QStringLiteral("a=fmtp:"))) {
            const QString value = line.mid(7);
            const int space = value.indexOf(' ');
            if (space > 0)
                parameters.insert(value.left(space),
                                  value.mid(space + 1).split(';', QString::SkipEmptyParts));
        } else if (line.startsWith(QStringLiteral("a=rtcp-fb:"))) {
            const QString value = line.mid(10);
            const int space = value.indexOf(' ');
            if (space > 0) feedback[value.left(space)] << value.mid(space + 1);
        } else if (line.startsWith(QStringLiteral("a=extmap:"))) {
            extensions << line.mid(9);
        } else if (line.startsWith(QStringLiteral("a=candidate:"))) {
            candidates << line.mid(12);
        } else if (line.startsWith(QStringLiteral("a=ssrc:"))) {
            const QString value = line.mid(7);
            const int space = value.indexOf(' ');
            const int colon = value.indexOf(':', space + 1);
            if (space > 0 && colon > space)
                sources[value.left(space)].insert(value.mid(space + 1, colon - space - 1),
                                                  value.mid(colon + 1));
        }
    }
    if ((!receiveOnly && !sendReceive) || ids.isEmpty() || ufrag.isEmpty() || pwd.isEmpty()
            || setup.isEmpty() || fingerprint.isEmpty())
        return fail(QStringLiteral("Локальный SDP не содержит полного видеоответа."), error);
    if (sendReceive && sources.isEmpty())
        return fail(QStringLiteral("В SDP нет SSRC камеры."), error);
    const int hashSpace = fingerprint.indexOf(' ');
    if (hashSpace < 1)
        return fail(QStringLiteral("Некорректный DTLS fingerprint видео."), error);
    QDomElement content = document.createElement(QStringLiteral("content"));
    content.setAttribute(QStringLiteral("creator"), QStringLiteral("initiator"));
    content.setAttribute(QStringLiteral("name"), QStringLiteral("video"));
    content.setAttribute(QStringLiteral("senders"), sendReceive
                         ? QStringLiteral("both") : QStringLiteral("initiator"));
    jingle.appendChild(content);
    QDomElement description = element(document, QStringLiteral("description"),
                                      QStringLiteral("urn:xmpp:jingle:apps:rtp:1"));
    description.setAttribute(QStringLiteral("media"), QStringLiteral("video"));
    if (sendReceive && !sources.isEmpty())
        description.setAttribute(QStringLiteral("ssrc"), sources.constBegin().key());
    content.appendChild(description);
    for (const QString &id : ids) {
        const QStringList codec = codecs.value(id);
        if (codec.size() < 2)
            return fail(QStringLiteral("В SDP нет видеокодека %1.").arg(id), error);
        QDomElement payload = document.createElement(QStringLiteral("payload-type"));
        payload.setAttribute(QStringLiteral("id"), id);
        payload.setAttribute(QStringLiteral("name"), codec.at(0));
        payload.setAttribute(QStringLiteral("clockrate"), codec.at(1));
        description.appendChild(payload);
        for (const QString &value : parameters.value(id)) {
            const int equal = value.indexOf('=');
            if (equal < 1) continue;
            QDomElement parameter = document.createElement(QStringLiteral("parameter"));
            parameter.setAttribute(QStringLiteral("name"), value.left(equal).trimmed());
            parameter.setAttribute(QStringLiteral("value"), value.mid(equal + 1).trimmed());
            payload.appendChild(parameter);
        }
        for (const QString &value : feedback.value(id)) {
            const QStringList parts = value.split(' ', QString::SkipEmptyParts);
            if (parts.isEmpty()) continue;
            QDomElement item = element(document, QStringLiteral("rtcp-fb"),
                                      QStringLiteral("urn:xmpp:jingle:apps:rtp:rtcp-fb:0"));
            item.setAttribute(QStringLiteral("type"), parts.at(0));
            if (parts.size() > 1) item.setAttribute(QStringLiteral("subtype"), parts.at(1));
            payload.appendChild(item);
        }
    }
    for (const QString &extension : extensions) {
        const int space = extension.indexOf(' ');
        if (space < 1) continue;
        QDomElement item = element(document, QStringLiteral("rtp-hdrext"),
                                  QStringLiteral("urn:xmpp:jingle:apps:rtp:rtp-hdrext:0"));
        item.setAttribute(QStringLiteral("id"), extension.left(space));
        item.setAttribute(QStringLiteral("uri"), extension.mid(space + 1));
        description.appendChild(item);
    }
    description.appendChild(document.createElement(QStringLiteral("rtcp-mux")));
    for (auto sourceIt = sources.constBegin(); sendReceive && sourceIt != sources.constEnd(); ++sourceIt) {
        QDomElement source = element(document, QStringLiteral("source"),
                                    QStringLiteral("urn:xmpp:jingle:apps:rtp:ssma:0"));
        source.setAttribute(QStringLiteral("ssrc"), sourceIt.key());
        if (!sourceOwner.isEmpty()) {
            source.setAttribute(QStringLiteral("name"),
                                sourceOwner.section('/', 1) + QStringLiteral("-v0"));
            QDomElement owner = element(document, QStringLiteral("ssrc-info"),
                                        QStringLiteral("http://jitsi.org/jitmeet"));
            owner.setAttribute(QStringLiteral("owner"), sourceOwner);
            source.appendChild(owner);
        }
        for (auto parameterIt = sourceIt.value().constBegin();
             parameterIt != sourceIt.value().constEnd(); ++parameterIt) {
            QDomElement parameter = element(document, QStringLiteral("parameter"),
                                    QStringLiteral("urn:xmpp:jingle:apps:rtp:1"));
            parameter.setAttribute(QStringLiteral("name"), parameterIt.key());
            parameter.setAttribute(QStringLiteral("value"), parameterIt.value());
            source.appendChild(parameter);
        }
        description.appendChild(source);
    }
    QDomElement transport = element(document, QStringLiteral("transport"),
                                    QStringLiteral("urn:xmpp:jingle:transports:ice-udp:1"));
    transport.setAttribute(QStringLiteral("ufrag"), ufrag);
    transport.setAttribute(QStringLiteral("pwd"), pwd);
    content.appendChild(transport);
    QDomElement dtls = element(document, QStringLiteral("fingerprint"),
                               QStringLiteral("urn:xmpp:jingle:apps:dtls:0"));
    dtls.setAttribute(QStringLiteral("hash"), fingerprint.left(hashSpace));
    dtls.setAttribute(QStringLiteral("setup"), setup);
    dtls.appendChild(document.createTextNode(fingerprint.mid(hashSpace + 1)));
    transport.appendChild(dtls);
    transport.appendChild(document.createElement(QStringLiteral("rtcp-mux")));
    for (const QString &candidateLine : candidates) {
        const QStringList parts = candidateLine.split(' ', QString::SkipEmptyParts);
        if (parts.size() < 8 || parts.at(6) != QStringLiteral("typ")) continue;
        QDomElement candidate = document.createElement(QStringLiteral("candidate"));
        candidate.setAttribute(QStringLiteral("foundation"), parts.at(0));
        candidate.setAttribute(QStringLiteral("component"), parts.at(1));
        candidate.setAttribute(QStringLiteral("protocol"), parts.at(2));
        candidate.setAttribute(QStringLiteral("priority"), parts.at(3));
        candidate.setAttribute(QStringLiteral("ip"), parts.at(4));
        candidate.setAttribute(QStringLiteral("port"), parts.at(5));
        candidate.setAttribute(QStringLiteral("type"), parts.at(7));
        candidate.setAttribute(QStringLiteral("generation"), QStringLiteral("0"));
        candidate.setAttribute(QStringLiteral("id"), QUuid::createUuid().toString()
                               .remove('{').remove('}'));
        transport.appendChild(candidate);
    }
    return true;
}
}

bool JingleAudioAnswer::fromSdp(const QString &sdp, const JingleAudioOffer &offer,
                                const QString &responderJid, QString *xml, QString *error,
                                const QString &sourceOwner)
{
    if (!xml || offer.sid.isEmpty() || offer.from.isEmpty() || responderJid.isEmpty())
        return fail(QStringLiteral("Недостаточно данных для Jingle ответа."), error);

    QString iceUfrag, icePwd, fingerprint, setup;
    QStringList payloadIds, candidateLines, extensionLines;
    QMap<QString, QStringList> rtpMaps, fmtpMaps;
    QMap<QString, QMap<QString, QString>> sources;
    bool receiveOnly = false, sendReceive = false;
    bool inAudio = true;
    const QStringList lines = sdp.split(QRegExp(QStringLiteral("[\r\n]+")),
                                        QString::SkipEmptyParts);
    for (const QString &line : lines) {
        if (line.startsWith(QStringLiteral("m=")))
            inAudio = line.startsWith(QStringLiteral("m=audio "));
        if (!inAudio) continue;
        if (line.startsWith(QStringLiteral("m=audio "))) {
            const QStringList parts = line.split(' ', QString::SkipEmptyParts);
            if (parts.size() > 3)
                payloadIds = parts.mid(3);
        } else if (line.startsWith(QStringLiteral("a=ice-ufrag:"))) {
            iceUfrag = line.mid(12);
        } else if (line.startsWith(QStringLiteral("a=ice-pwd:"))) {
            icePwd = line.mid(10);
        } else if (line.startsWith(QStringLiteral("a=fingerprint:"))) {
            fingerprint = line.mid(14);
        } else if (line.startsWith(QStringLiteral("a=setup:"))) {
            setup = line.mid(8);
        } else if (line == QStringLiteral("a=recvonly")) {
            receiveOnly = true;
        } else if (line == QStringLiteral("a=sendrecv")) {
            sendReceive = true;
        } else if (line.startsWith(QStringLiteral("a=ssrc:"))) {
            const QString value = line.mid(7);
            const int space = value.indexOf(' ');
            const int colon = value.indexOf(':', space + 1);
            if (space > 0 && colon > space)
                sources[value.left(space)].insert(value.mid(space + 1, colon - space - 1),
                                                  value.mid(colon + 1));
        } else if (line.startsWith(QStringLiteral("a=rtpmap:"))) {
            const QString value = line.mid(9);
            const int separator = value.indexOf(' ');
            if (separator > 0)
                rtpMaps.insert(value.left(separator), value.mid(separator + 1).split('/'));
        } else if (line.startsWith(QStringLiteral("a=fmtp:"))) {
            const QString value = line.mid(7);
            const int separator = value.indexOf(' ');
            if (separator > 0)
                fmtpMaps.insert(value.left(separator),
                                value.mid(separator + 1).split(';', QString::SkipEmptyParts));
        } else if (line.startsWith(QStringLiteral("a=candidate:"))) {
            candidateLines << line.mid(12);
        } else if (line.startsWith(QStringLiteral("a=extmap:"))) {
            extensionLines << line.mid(9);
        }
    }
    if (iceUfrag.isEmpty() || icePwd.isEmpty() || fingerprint.isEmpty()
            || setup.isEmpty() || payloadIds.isEmpty() || (!receiveOnly && !sendReceive))
        return fail(QStringLiteral("Локальный SDP не содержит полного аудиоответа."), error);

    const int fingerprintSeparator = fingerprint.indexOf(' ');
    if (fingerprintSeparator <= 0)
        return fail(QStringLiteral("Некорректный DTLS fingerprint."), error);

    QDomDocument document;
    QDomElement iq = element(document, QStringLiteral("iq"), QStringLiteral("jabber:client"));
    iq.setAttribute(QStringLiteral("to"), offer.from);
    iq.setAttribute(QStringLiteral("type"), QStringLiteral("set"));
    iq.setAttribute(QStringLiteral("id"), QStringLiteral("aurora-accept-%1")
                    .arg(QUuid::createUuid().toString()));
    document.appendChild(iq);
    QDomElement jingle = element(document, QStringLiteral("jingle"), QStringLiteral("urn:xmpp:jingle:1"));
    jingle.setAttribute(QStringLiteral("action"), QStringLiteral("session-accept"));
    jingle.setAttribute(QStringLiteral("sid"), offer.sid);
    jingle.setAttribute(QStringLiteral("initiator"), offer.initiator);
    jingle.setAttribute(QStringLiteral("responder"), responderJid);
    iq.appendChild(jingle);

    QDomElement content = document.createElement(QStringLiteral("content"));
    content.setAttribute(QStringLiteral("creator"), QStringLiteral("initiator"));
    content.setAttribute(QStringLiteral("name"), QStringLiteral("audio"));
    content.setAttribute(QStringLiteral("senders"), sendReceive
                         ? QStringLiteral("both") : QStringLiteral("initiator"));
    jingle.appendChild(content);
    QDomElement description = element(document, QStringLiteral("description"),
                                      QStringLiteral("urn:xmpp:jingle:apps:rtp:1"));
    description.setAttribute(QStringLiteral("media"), QStringLiteral("audio"));
    content.appendChild(description);
    for (const QString &id : payloadIds) {
        const QStringList rtp = rtpMaps.value(id);
        if (rtp.size() < 2)
            return fail(QStringLiteral("В SDP нет описания аудиокодека %1.").arg(id), error);
        QDomElement payload = document.createElement(QStringLiteral("payload-type"));
        payload.setAttribute(QStringLiteral("id"), id);
        payload.setAttribute(QStringLiteral("name"), rtp.at(0));
        payload.setAttribute(QStringLiteral("clockrate"), rtp.at(1));
        if (rtp.size() > 2)
            payload.setAttribute(QStringLiteral("channels"), rtp.at(2));
        description.appendChild(payload);
        for (const QString &parameter : fmtpMaps.value(id)) {
            const int separator = parameter.indexOf('=');
            if (separator <= 0)
                continue;
            QDomElement item = document.createElement(QStringLiteral("parameter"));
            item.setAttribute(QStringLiteral("name"), parameter.left(separator).trimmed());
            item.setAttribute(QStringLiteral("value"), parameter.mid(separator + 1).trimmed());
            payload.appendChild(item);
        }
    }
    for (const QString &extension : extensionLines) {
        const int separator = extension.indexOf(' ');
        if (separator <= 0)
            continue;
        QDomElement item = element(document, QStringLiteral("rtp-hdrext"),
                                   QStringLiteral("urn:xmpp:jingle:apps:rtp:rtp-hdrext:0"));
        item.setAttribute(QStringLiteral("id"), extension.left(separator));
        item.setAttribute(QStringLiteral("uri"), extension.mid(separator + 1));
        description.appendChild(item);
    }
    description.appendChild(document.createElement(QStringLiteral("rtcp-mux")));
    if (sendReceive) {
        if (sources.isEmpty())
            return fail(QStringLiteral("В SDP нет SSRC микрофона."), error);
        for (auto sourceIt = sources.constBegin(); sourceIt != sources.constEnd(); ++sourceIt) {
            QDomElement source = element(document, QStringLiteral("source"),
                QStringLiteral("urn:xmpp:jingle:apps:rtp:ssma:0"));
            source.setAttribute(QStringLiteral("ssrc"), sourceIt.key());
            if (!sourceOwner.isEmpty()) {
                source.setAttribute(QStringLiteral("name"), sourceOwner.section('/', 1) + QStringLiteral("-a0"));
                QDomElement owner = element(document, QStringLiteral("ssrc-info"), QStringLiteral("http://jitsi.org/jitmeet"));
                owner.setAttribute(QStringLiteral("owner"), sourceOwner);
                source.appendChild(owner);
            }
            for (auto parameterIt = sourceIt.value().constBegin();
                 parameterIt != sourceIt.value().constEnd(); ++parameterIt) {
                QDomElement parameter = document.createElement(QStringLiteral("parameter"));
                parameter.setAttribute(QStringLiteral("name"), parameterIt.key());
                parameter.setAttribute(QStringLiteral("value"), parameterIt.value());
                source.appendChild(parameter);
            }
            description.appendChild(source);
        }
    }

    QDomElement transport = element(document, QStringLiteral("transport"),
                                    QStringLiteral("urn:xmpp:jingle:transports:ice-udp:1"));
    transport.setAttribute(QStringLiteral("ufrag"), iceUfrag);
    transport.setAttribute(QStringLiteral("pwd"), icePwd);
    content.appendChild(transport);
    QDomElement dtls = element(document, QStringLiteral("fingerprint"),
                               QStringLiteral("urn:xmpp:jingle:apps:dtls:0"));
    dtls.setAttribute(QStringLiteral("hash"), fingerprint.left(fingerprintSeparator));
    dtls.setAttribute(QStringLiteral("setup"), setup);
    dtls.appendChild(document.createTextNode(fingerprint.mid(fingerprintSeparator + 1)));
    transport.appendChild(dtls);
    transport.appendChild(document.createElement(QStringLiteral("rtcp-mux")));

    for (const QString &candidateLine : candidateLines) {
        const QStringList parts = candidateLine.split(' ', QString::SkipEmptyParts);
        if (parts.size() < 8 || parts.at(6) != QStringLiteral("typ"))
            continue;
        QDomElement candidate = document.createElement(QStringLiteral("candidate"));
        candidate.setAttribute(QStringLiteral("foundation"), parts.at(0));
        candidate.setAttribute(QStringLiteral("component"), parts.at(1));
        candidate.setAttribute(QStringLiteral("protocol"), parts.at(2));
        candidate.setAttribute(QStringLiteral("priority"), parts.at(3));
        candidate.setAttribute(QStringLiteral("ip"), parts.at(4));
        candidate.setAttribute(QStringLiteral("port"), parts.at(5));
        candidate.setAttribute(QStringLiteral("type"), parts.at(7));
        candidate.setAttribute(QStringLiteral("generation"), QStringLiteral("0"));
        candidate.setAttribute(QStringLiteral("id"), QUuid::createUuid().toString()
                               .remove('{').remove('}'));
        for (int i = 8; i + 1 < parts.size(); i += 2) {
            if (parts.at(i) == QStringLiteral("raddr"))
                candidate.setAttribute(QStringLiteral("rel-addr"), parts.at(i + 1));
            else if (parts.at(i) == QStringLiteral("rport"))
                candidate.setAttribute(QStringLiteral("rel-port"), parts.at(i + 1));
            else if (parts.at(i) == QStringLiteral("tcptype"))
                candidate.setAttribute(QStringLiteral("tcptype"), parts.at(i + 1));
        }
        transport.appendChild(candidate);
    }

    if (offer.includesVideo && !appendVideo(document, jingle, sdp, sourceOwner, error))
        return false;
    QDomElement group = element(document, QStringLiteral("group"),
                                QStringLiteral("urn:xmpp:jingle:apps:grouping:0"));
    group.setAttribute(QStringLiteral("semantics"), QStringLiteral("BUNDLE"));
    QDomElement grouped = document.createElement(QStringLiteral("content"));
    grouped.setAttribute(QStringLiteral("name"), QStringLiteral("audio"));
    group.appendChild(grouped);
    if (offer.includesVideo) {
        QDomElement video = document.createElement(QStringLiteral("content"));
        video.setAttribute(QStringLiteral("name"), QStringLiteral("video"));
        group.appendChild(video);
    }
    jingle.appendChild(group);
    *xml = document.toString(-1);
    return true;
}
