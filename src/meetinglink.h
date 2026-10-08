#pragma once
#include <QUrl>
#include <QString>

struct MeetingLink {
    QString server;
    QString room;
    static bool parse(const QString &text, MeetingLink *result) {
        if (!result || text.size() > 2048) return false;
        const QUrl url(text, QUrl::StrictMode);
        const auto host = url.host().toLower();
        if (!url.isValid() || (url.scheme() != "https" && url.scheme() != "http")
            || (host != "meet.omp.ru" && host != "jitsi.omp.ru")
            || !url.userInfo().isEmpty() || (url.port() != -1 && url.port() != 443 && url.port() != 80)) return false;
        QString room = url.path(QUrl::FullyDecoded);
        if (room.startsWith('/')) room.remove(0, 1);
        if (room.endsWith('/')) room.chop(1);
        if (room.contains('/') || room.contains('\\') || room.size() > 256) return false;
        for (const auto ch : room) if (ch.isNull() || ch.category() == QChar::Other_Control) return false;
        result->server = QStringLiteral("https://") + host;
        result->room = room;
        return true;
    }
};
