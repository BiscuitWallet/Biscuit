// SPDX-License-Identifier: BSD-3-Clause
// SPDX-FileCopyrightText: The Biscuit developers

#ifndef BISCUIT_NOTICETRACKER_H
#define BISCUIT_NOTICETRACKER_H

#include <QDateTime>
#include <QHash>
#include <QSet>
#include <QString>

namespace biscuit::coins {

// What was already announced, so that a notification comes once, and only
// for what happens while Biscuit is open: a history loaded at startup, or
// late from a slow server, is not news.
class NoticeTracker {
public:
    explicit NoticeTracker(QDateTime since = QDateTime::currentDateTimeUtc()) : m_since(std::move(since)) {}

    // A payment (`key`: wallet, asset and transaction): true the first time
    // it is seen, if it is pending or happened after `since`.
    bool newEvent(const QString &key, const QDateTime &time, bool pending);
    // A swap's status: true when it changes from one seen before (the first
    // one seen is only remembered).
    bool newState(const QString &key, const QString &state);

private:
    QDateTime m_since;
    QSet<QString> m_events;
    QHash<QString, QString> m_states;
};

}

#endif // BISCUIT_NOTICETRACKER_H
