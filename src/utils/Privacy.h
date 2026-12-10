// SPDX-License-Identifier: BSD-3-Clause
// SPDX-FileCopyrightText: The Biscuit developers

#ifndef BISCUIT_PRIVACY_H
#define BISCUIT_PRIVACY_H

#include <functional>

#include <QString>

class QObject;

// "Hide amounts" (the eye in the status bar, Settings › Display): every
// amount the wallet holds, sent or received is shown as dots, its unit kept
// ("•••• XMR"). Addresses and what the user types stay visible.
namespace privacy {
    bool amountsHidden();
    void setAmountsHidden(bool hidden);
    // `number` itself, or dots while amounts are hidden.
    QString amount(const QString &number);
    inline const QString mask = QStringLiteral("••••");
    // A formatted amount ("+1.5 XMR", "≈ $12.30", "0.2 ETH (3 on Ethereum)")
    // with each number in it replaced by dots, while amounts are hidden.
    QString text(const QString &formatted);
    // Calls `refresh` whenever amounts are hidden or shown, while `context` lives.
    void onChange(QObject *context, std::function<void()> refresh);
}

#endif // BISCUIT_PRIVACY_H
