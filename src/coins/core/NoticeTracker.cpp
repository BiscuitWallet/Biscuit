// SPDX-License-Identifier: BSD-3-Clause
// SPDX-FileCopyrightText: The Biscuit developers

#include "NoticeTracker.h"

namespace biscuit::coins {

namespace {
    // Block times are a little behind the clock: a payment mined just before
    // Biscuit opened, but seen after, still counts.
    constexpr int marginSecs = 5 * 60;
}

bool NoticeTracker::newEvent(const QString &key, const QDateTime &time, bool pending) {
    if (m_events.contains(key)) {
        return false;
    }
    m_events.insert(key);
    return pending || (time.isValid() && time.secsTo(m_since) <= marginSecs);
}

bool NoticeTracker::newState(const QString &key, const QString &state) {
    const auto it = m_states.find(key);
    if (it == m_states.end()) {
        m_states.insert(key, state);
        return false;
    }
    if (it.value() == state) {
        return false;
    }
    it.value() = state;
    return true;
}

}
