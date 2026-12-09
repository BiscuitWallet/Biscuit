// SPDX-License-Identifier: BSD-3-Clause
// SPDX-FileCopyrightText: The Biscuit developers

#include <QtTest>

#include "NoticeTracker.h"

using biscuit::coins::NoticeTracker;

class TestNoticeTracker : public QObject
{
    Q_OBJECT

private slots:
    void payments() {
        const QDateTime opened = QDateTime::fromSecsSinceEpoch(1800000000, QTimeZone::UTC);
        NoticeTracker tracker(opened);
        // The history at startup, and old payments arriving late: not news.
        QVERIFY(!tracker.newEvent("btc:a", opened.addDays(-3), false));
        QVERIFY(!tracker.newEvent("btc:b", opened.addSecs(-3600), false));
        // Received while open: once, pending first, not again when confirmed.
        QVERIFY(tracker.newEvent("btc:c", {}, true));
        QVERIFY(!tracker.newEvent("btc:c", opened.addSecs(600), false));
        QVERIFY(tracker.newEvent("eth:d", opened.addSecs(60), false));
        QVERIFY(!tracker.newEvent("eth:d", opened.addSecs(60), false));
        // Mined a moment before opening: still news.
        QVERIFY(tracker.newEvent("trx:e", opened.addSecs(-120), false));
        // A pending payment from before opening: news too, it is not there yet.
        QVERIFY(tracker.newEvent("btc:f", {}, true));
        // Confirmed, but no time known: not announced.
        QVERIFY(!tracker.newEvent("btc:g", {}, false));
    }

    void states() {
        NoticeTracker tracker;
        QVERIFY(!tracker.newState("trocador:1", "waiting"));   // first seen
        QVERIFY(!tracker.newState("trocador:1", "waiting"));
        QVERIFY(tracker.newState("trocador:1", "confirming"));
        QVERIFY(tracker.newState("trocador:1", "finished"));
        QVERIFY(!tracker.newState("trocador:1", "finished"));
        // Already finished when Biscuit opened: nothing.
        QVERIFY(!tracker.newState("trocador:2", "finished"));
    }
};

QTEST_APPLESS_MAIN(TestNoticeTracker)
#include "test_notice_tracker.moc"
