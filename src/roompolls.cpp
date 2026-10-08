#include "roompolls.h"
#include <QJsonArray>
#include <QSet>

bool RoomPolls::contains(const QString &id) const
{
    for (const auto &poll : m_polls) if (poll.toMap().value("id").toString() == id) return true;
    return false;
}
int RoomPolls::answerCount(const QString &id) const
{
    for (const auto &poll : m_polls) if (poll.toMap().value("id").toString() == id) return poll.toMap().value("answers").toList().size();
    return 0;
}
QVariantList RoomPolls::polls() const
{
    QVariantList result;
    for (const auto &value : m_polls) {
        auto poll = value.toMap();
        auto answers = poll.value("answers").toList();
        QSet<QString> allVoters;
        bool voted = false;
        for (int i = 0; i < answers.size(); ++i) {
            auto answer = answers[i].toMap();
            const auto voters = answer.value("voters").toStringList();
            for (const auto &voter : voters) allVoters.insert(voter);
            const bool own = !m_ownId.isEmpty() && voters.contains(m_ownId);
            answer["selected"] = own; answer["count"] = voters.size(); voted |= own;
            answers[i] = answer;
        }
        poll["answers"] = answers; poll["voted"] = voted; poll["voterCount"] = allVoters.size();
        result << poll;
    }
    return result;
}
bool RoomPolls::apply(const QJsonObject &payload, const QString &sender, const QString &name)
{
    const QString type = payload.value("type").toString();
    if (type == QStringLiteral("old-polls")) {
        bool changed = false;
        const auto history = payload.value("polls").toArray();
        for (int i = 0; i < history.size() && i < 100; ++i) {
            auto poll = history[i].toObject();
            poll["type"] = QStringLiteral("new-poll"); poll["pollId"] = poll.value("id"); poll["history"] = true;
            changed |= apply(poll, poll.value("senderId").toString(), name);
        }
        return changed;
    }
    const QString id = payload.value("pollId").toString();
    if (id.isEmpty() || id.size() > 128 || sender.isEmpty() || sender.size() > 256) return false;
    const auto rawAnswers = payload.value("answers").toArray();
    if (type == QStringLiteral("new-poll")) {
        const QString question = payload.value("question").toString().trimmed();
        if (question.isEmpty() || question.size() > 500 || rawAnswers.size() < 2 || rawAnswers.size() > 32) return false;
        QVariantList answers;
        for (const auto &raw : rawAnswers) {
            const QString text = (raw.isString() ? raw.toString() : raw.toObject().value("name").toString()).trimmed();
            if (text.isEmpty() || text.size() > 200) return false;
            QStringList voters;
            if (payload.value("history").toBool()) {
                const auto rawVoters = raw.toObject().value("voters");
                if (rawVoters.isArray()) for (const auto &voter : rawVoters.toArray()) {
                    const QString voterId = voter.isString() ? voter.toString() : voter.toObject().value("id").toString();
                    if (!voterId.isEmpty() && voterId.size() <= 256 && !voters.contains(voterId) && voters.size() < 1000) voters << voterId;
                }
                else if (rawVoters.isObject()) voters = rawVoters.toObject().keys().mid(0, 1000);
            }
            answers << QVariantMap{{"name", text}, {"voters", voters}};
        }
        if (contains(id)) {
            if (!payload.value("history").toBool()) return false;
            for (int i = 0; i < m_polls.size(); ++i) {
                auto poll = m_polls[i].toMap();
                if (poll.value("id").toString() != id) continue;
                auto existing = poll.value("answers").toList();
                if (poll.value("creatorId").toString() != sender || poll.value("question").toString() != question || existing.size() != answers.size()) return false;
                for (int j = 0; j < answers.size(); ++j)
                    if (existing[j].toMap().value("name") != answers[j].toMap().value("name")) return false;
                for (int j = 0; j < answers.size(); ++j) {
                    auto answer = existing[j].toMap();
                    auto voters = answer.value("voters").toStringList();
                    for (const auto &voter : answers[j].toMap().value("voters").toStringList())
                        if (!m_liveVoters.value(id).contains(voter) && !voters.contains(voter) && voters.size() < 1000) voters << voter;
                    answer["voters"] = voters; existing[j] = answer;
                }
                if (poll.value("answers").toList() == existing) return false;
                poll["answers"] = existing; m_polls[i] = poll;
                return true;
            }
            return false;
        }
        m_polls.prepend(QVariantMap{{"id", id}, {"question", question}, {"creatorId", sender}, {"creatorName", name}, {"answers", answers}});
        if (m_polls.size() > 100) m_liveVoters.remove(m_polls.takeLast().toMap().value("id").toString());
        return true;
    }
    if (type != QStringLiteral("answer-poll")) return false;
    for (int i = 0; i < m_polls.size(); ++i) {
        auto poll = m_polls[i].toMap();
        if (poll.value("id").toString() != id) continue;
        auto answers = poll.value("answers").toList();
        if (rawAnswers.size() != answers.size()) return false;
        for (const auto &raw : rawAnswers) if (!raw.isBool()) return false;
        for (int j = 0; j < answers.size(); ++j) {
            auto answer = answers[j].toMap();
            auto voters = answer.value("voters").toStringList();
            voters.removeAll(sender);
            if (rawAnswers[j].toBool() && voters.size() < 1000) voters << sender;
            answer["voters"] = voters; answers[j] = answer;
        }
        poll["answers"] = answers; m_polls[i] = poll;
        m_liveVoters[id].insert(sender);
        return true;
    }
    return false;
}
