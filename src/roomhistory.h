#pragma once
#include <QSettings>
#include <QVariantList>
#include <functional>

class RoomHistory
{
public:
    template<class Settings> explicit RoomHistory(Settings &settings)
        : m_read([&settings](const QString &key) { return settings.value(key); }),
          m_write([&settings](const QString &key, const QVariant &value) { settings.setValue(key, value); })
    { limitStored(); }
    QVariantList rooms() const;
    void visit(const QString &server, const QString &room);
    void remove(const QString &server, const QString &room);
    void toggleFavorite(const QString &server, const QString &room);
    bool isFavorite(const QString &server, const QString &room) const;
private:
    static QVariantList bounded(QVariantList entries);
    static QString key(const QString &server, const QString &room);
    void update(const QString &server, const QString &room, bool visited);
    void limitStored();
    std::function<QVariant(const QString &)> m_read;
    std::function<void(const QString &, const QVariant &)> m_write;
};
