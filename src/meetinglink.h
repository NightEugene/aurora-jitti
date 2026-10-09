#pragma once
#include <QUrl>
#include <QString>
#include <QStringList>

struct MeetingLink {
    QString server;
    QString room;
    static QString normalizeServer(QString text) {
        text = text.trimmed();
        if (text.isEmpty() || text.size() > 2048) return QString();
        if (!text.contains("://")) text.prepend("https://");
        QUrl url(text, QUrl::StrictMode);
        if (!url.isValid() || (url.scheme() != "https" && url.scheme() != "http") || url.host().isEmpty()
                || !url.userInfo().isEmpty() || url.hasQuery() || url.hasFragment()
                || (!url.path().isEmpty() && url.path() != "/") || url.port() == 0) return QString();
        url.setHost(url.host().toLower());
        if ((url.scheme() == "https" && url.port() == 443) || (url.scheme() == "http" && url.port() == 80)) url.setPort(-1);
        url.setPath(QString());
        return url.toString(QUrl::FullyEncoded);
    }
    // Explicitly pasted links may use any valid HTTP/HTTPS meeting server.
    static bool parsePasted(const QString &text, MeetingLink *result) {
        QUrl origin(text.trimmed(), QUrl::StrictMode);
        origin.setPath(QString()); origin.setQuery(QString()); origin.setFragment(QString());
        const QString server = normalizeServer(origin.toString());
        return !server.isEmpty() && parse(text.trimmed(), result, {server}) && !result->room.isEmpty();
    }
    static bool parse(const QString &text, MeetingLink *result,
                      const QStringList &servers = QStringList{"https://meet.omp.ru", "https://jitsi.omp.ru"}) {
        if (!result || text.size() > 2048) return false;
        const QUrl url(text, QUrl::StrictMode);
        QUrl origin = url;
        origin.setPath(QString()); origin.setQuery(QString()); origin.setFragment(QString());
        const QString server = normalizeServer(origin.toString());
        if (!url.isValid() || (url.scheme() != "https" && url.scheme() != "http")
            || !servers.contains(server) || !url.userInfo().isEmpty()) return false;
        QString room = url.path(QUrl::FullyDecoded);
        if (room.startsWith('/')) room.remove(0, 1);
        if (room.endsWith('/')) room.chop(1);
        if (room.contains('/') || room.contains('\\') || room.size() > 256) return false;
        for (const auto ch : room) if (ch.isNull() || ch.category() == QChar::Other_Control) return false;
        result->server = server;
        result->room = room;
        return true;
    }
};
