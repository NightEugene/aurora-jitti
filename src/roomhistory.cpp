#include "roomhistory.h"
#include <QDateTime>
#include <QUrl>
#include <algorithm>

void RoomHistory::limitStored()
{
    const auto stored=m_read(QStringLiteral("rooms/history")).toList();
    const auto limited=bounded(stored);
    if(stored!=limited) m_write(QStringLiteral("rooms/history"),limited);
}
QVariantList RoomHistory::bounded(QVariantList entries)
{
    // Merge legacy records before applying the two disjoint display limits.
    QVariantList unique;
    for (const auto &value : entries) {
        auto entry = value.toMap();
        const QString id = key(entry.value("server").toString(), entry.value("room").toString());
        entry["key"] = id;
        bool merged = false;
        for (auto &existing : unique) {
            auto previous = existing.toMap();
            if (previous.value("key").toString() != id) continue;
            auto newest = entry.value("visited").toLongLong() > previous.value("visited").toLongLong() ? entry : previous;
            newest["favorite"] = entry.value("favorite").toBool() || previous.value("favorite").toBool();
            newest["favoriteAt"] = qMax(entry.value("favoriteAt").toLongLong(), previous.value("favoriteAt").toLongLong());
            newest["visited"] = qMax(entry.value("visited").toLongLong(), previous.value("visited").toLongLong());
            existing = newest;
            merged = true;
            break;
        }
        if (!merged) unique.append(entry);
    }
    entries = unique;
    std::stable_sort(entries.begin(), entries.end(), [](const QVariant &a,const QVariant &b) {
        const auto x=a.toMap(),y=b.toMap();
        return x.value("favoriteAt",x.value("visited")).toLongLong() > y.value("favoriteAt",y.value("visited")).toLongLong();
    });
    int favorites=0;
    for(auto &value:entries) {
        auto entry=value.toMap();
        if(entry.value("favorite").toBool() && ++favorites>5) entry["favorite"]=false;
        value=entry;
    }
    std::stable_sort(entries.begin(),entries.end(),[](const QVariant &a,const QVariant &b) {
        return a.toMap().value("visited").toLongLong()>b.toMap().value("visited").toLongLong();
    });
    int recent=0;
    for(int i=0;i<entries.size();) {
        auto entry=entries[i].toMap();
        if(!entry.value("favorite").toBool() && entry.value("visited").toLongLong()>0 && ++recent>5) entry["visited"]=0;
        if(!entry.value("favorite").toBool() && entry.value("visited").toLongLong()==0) entries.removeAt(i);
        else { entries[i]=entry; ++i; }
    }
    return entries;
}

QString RoomHistory::key(const QString &server, const QString &room)
{
    QUrl url(server.trimmed());
    // HTTP and HTTPS links to the same host/room refer to one history item.
    url.setHost(url.host().toLower());
    if ((url.scheme() == "http" && url.port() == 80) || (url.scheme() == "https" && url.port() == 443))
        url.setPort(-1);
    url.setScheme("https");
    url.setQuery(QString());
    url.setFragment(QString());
    QString path = url.path();
    while (path.endsWith('/')) path.chop(1);
    url.setPath(path);
    return url.toString() + '\n' + room.trimmed().toLower();
}
QVariantList RoomHistory::rooms() const
{
    QVariantList entries = m_read(QStringLiteral("rooms/history")).toList();
    std::stable_sort(entries.begin(), entries.end(), [](const QVariant &a, const QVariant &b) {
        const auto left = a.toMap(), right = b.toMap();
        if (left.value("favorite").toBool() != right.value("favorite").toBool())
            return left.value("favorite").toBool();
        if (left.value("visited").toLongLong() != right.value("visited").toLongLong())
            return left.value("visited").toLongLong() > right.value("visited").toLongLong();
        return QString::localeAwareCompare(left.value("room").toString(), right.value("room").toString()) < 0;
    });
    return entries;
}
bool RoomHistory::isFavorite(const QString &server, const QString &room) const
{
    const QString id = key(server, room);
    for (const auto &entry : rooms())
        if (entry.toMap().value("key").toString() == id) return entry.toMap().value("favorite").toBool();
    return false;
}
void RoomHistory::remove(const QString &server, const QString &room)
{
    const QString id=key(server,room);
    auto entries=rooms();
    for(int i=entries.size()-1;i>=0;--i)
        if(entries[i].toMap().value("key").toString()==id) entries.removeAt(i);
    m_write(QStringLiteral("rooms/history"),entries);
}
void RoomHistory::visit(const QString &server, const QString &room) { update(server, room, true); }
void RoomHistory::toggleFavorite(const QString &server, const QString &room) { update(server, room, false); }
void RoomHistory::update(const QString &server, const QString &room, bool visited)
{
    const QUrl url(server.trimmed());
    if (room.trimmed().isEmpty() || url.host().isEmpty()
            || (url.scheme() != QStringLiteral("https") && url.scheme() != QStringLiteral("http"))) return;
    auto entries = rooms();
    const QString id = key(server, room);
    QVariantMap entry;
    qint64 latest = 0;
    for (int i = entries.size() - 1; i >= 0; --i) {
        const auto current = entries.at(i).toMap();
        latest = qMax(latest, current.value("visited").toLongLong());
        if (current.value("key").toString() == id) { entry = current; entries.removeAt(i); }
    }
    entry[QStringLiteral("key")] = id;
    entry[QStringLiteral("server")] = server.trimmed();
    entry[QStringLiteral("room")] = room.trimmed();
    if (visited) entry[QStringLiteral("visited")] = qMax(QDateTime::currentMSecsSinceEpoch(), latest + 1);
    else {
        entry[QStringLiteral("favorite")] = !entry.value("favorite").toBool();
        qint64 newest=0;
        for(const auto &value:entries) newest=qMax(newest,value.toMap().value("favoriteAt").toLongLong());
        entry[QStringLiteral("favoriteAt")]=qMax(QDateTime::currentMSecsSinceEpoch(),newest+1);
    }
    if (entry.value("favorite").toBool() || entry.value("visited").toLongLong() > 0) entries.prepend(entry);
    m_write(QStringLiteral("rooms/history"), bounded(entries));
}
