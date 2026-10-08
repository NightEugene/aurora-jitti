#pragma once
#include <QJsonObject>
#include <QVariantList>
#include <QString>
#include <QMap>
#include <QSet>

class RoomPolls
{
public:
    void clear() { m_polls.clear(); m_liveVoters.clear(); }
    void setOwnId(const QString &id) { m_ownId = id; }
    QVariantList polls() const;
    bool apply(const QJsonObject &payload, const QString &sender, const QString &name);
    bool contains(const QString &id) const;
    int answerCount(const QString &id) const;
private:
    QMap<QString, QSet<QString>> m_liveVoters;
    QVariantList m_polls;
    QString m_ownId;
};
