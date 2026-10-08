#pragma once
#include <QSettings>
#include <QVariantList>

class RoomHistory
{
public:
    explicit RoomHistory(QSettings &settings);
    QVariantList rooms() const;
    void visit(const QString &server, const QString &room);
    void remove(const QString &server, const QString &room);
    void toggleFavorite(const QString &server, const QString &room);
    bool isFavorite(const QString &server, const QString &room) const;
private:
    static QVariantList bounded(QVariantList entries);
    static QString key(const QString &server, const QString &room);
    void update(const QString &server, const QString &room, bool visited);
    QSettings &m_settings;
};
