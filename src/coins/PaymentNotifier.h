// SPDX-License-Identifier: BSD-3-Clause
// SPDX-FileCopyrightText: The Biscuit developers

#ifndef BISCUIT_PAYMENTNOTIFIER_H
#define BISCUIT_PAYMENTNOTIFIER_H

#include <QObject>
#include <QPointer>

#include "core/NoticeTracker.h"

namespace biscuit::coins {

class CoinVault;

// "Payment received" for the other coins, like Feather's for Monero: watches
// the histories of every wallet of the vault and tells once about each
// payment that arrives while Biscuit is open. Dust from a look-alike address
// (address poisoning) is left out: it is a scam, not a payment.
class PaymentNotifier : public QObject {
    Q_OBJECT

public:
    explicit PaymentNotifier(CoinVault *vault, QObject *parent = nullptr);

signals:
    // "0.01 BTC (pending)", "25 USDT (Tron)"; without the amount when
    // balances are hidden.
    void paymentReceived(const QString &text);

private:
    void scan();
    void announce(const QString &amount, const QString &unit, const QString &walletName, bool severalWallets, bool pending);

    QPointer<CoinVault> m_vault;
    NoticeTracker m_tracker;
};

}

#endif // BISCUIT_PAYMENTNOTIFIER_H
