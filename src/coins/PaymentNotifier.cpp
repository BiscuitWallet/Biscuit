// SPDX-License-Identifier: BSD-3-Clause
// SPDX-FileCopyrightText: The Biscuit developers

#include "PaymentNotifier.h"

#include "Amount.h"
#include "CoinSendController.h"
#include "CoinVault.h"
#include "core/Assets.h"
#include "utils/config.h"

namespace biscuit::coins {

PaymentNotifier::PaymentNotifier(CoinVault *vault, QObject *parent)
    : QObject(parent)
    , m_vault(vault)
{
    for (auto signal : {&CoinVault::unlocked, &CoinVault::walletUpdated}) {
        connect(vault, signal, this, &PaymentNotifier::scan);
    }
    scan();
}

void PaymentNotifier::announce(const QString &amount, const QString &unit, const QString &walletName,
                               bool severalWallets, bool pending) {
    QString text = conf()->get(Config::hideBalance).toBool() ? unit : QString("%1 %2").arg(amount, unit);
    if (pending) text += " (pending)";
    if (severalWallets) text += QString(" · \"%1\"").arg(walletName);
    emit paymentReceived(text);
}

void PaymentNotifier::scan() {
    if (!m_vault || !m_vault->isUnlocked()) {
        return;
    }
    // Bitcoin, Litecoin, Dogecoin: what a transaction added to the wallet.
    for (const CoinParams *params : electrumCoins()) {
        const auto entries = m_vault->wallets(*params);
        for (const auto &entry : entries) {
            if (!entry.wallet) continue;
            for (const auto &e : entry.wallet->history()) {
                const bool pending = e.height <= 0;
                const QDateTime time = pending ? QDateTime() : entry.wallet->transactionTime(e.txid);
                if (e.delta > 0 && m_tracker.newEvent(QString("%1:%2").arg(entry.id, e.txid), time, pending)) {
                    announce(swap::amount::fromAtomic(quint64(e.delta), params->decimals), params->ticker,
                             entry.name, entries.size() > 1, pending);
                }
            }
        }
    }
    // Ethereum (both networks), Solana, Tron: each transfer received, unless
    // from a look-alike of an address the user knows.
    const auto ethKnown = knownAddresses(m_vault, ethereum());
    const auto ethEntries = m_vault->wallets(ethereum());
    for (const auto &entry : ethEntries) {
        for (const eth::Network *network : eth::networks()) {
            for (const eth::HistoryEntry &e : entry.on(*network)->history()) {
                if (!e.incoming || e.failed || e.amount == 0
                    || (e.counterparty.size() == 20 && lookAlike(eth::checksumAddress(e.counterparty), ethKnown))) {
                    continue;
                }
                const QString id = eth::assetId(*network, e.asset);
                const QString key = QString("%1:%2:%3:%4").arg(entry.id, id, QString::fromLatin1(e.hash.toHex()), e.asset);
                if (m_tracker.newEvent(key, e.time, e.block == 0)) {
                    announce(eth::formatAmount(e.amount, entry.on(*network)->decimals(e.asset)), assetDisplayName(id),
                             entry.name, ethEntries.size() > 1, e.block == 0);
                }
            }
        }
    }
    const auto solKnown = knownAddresses(m_vault, solana());
    const auto solEntries = m_vault->wallets(solana());
    for (const auto &entry : solEntries) {
        for (const sol::HistoryEntry &e : entry.sol->history()) {
            if (!e.incoming || e.failed || e.amount == 0
                || (!e.counterparty.isEmpty() && lookAlike(sol::addressText(e.counterparty), solKnown))) {
                continue;
            }
            if (m_tracker.newEvent(QString("%1:%2").arg(entry.id, e.signature), e.time, e.slot == 0)) {
                announce(sol::formatAmount(e.amount), "SOL", entry.name, solEntries.size() > 1, e.slot == 0);
            }
        }
    }
    const auto trxKnown = knownAddresses(m_vault, tronCoin());
    const auto trxEntries = m_vault->wallets(tronCoin());
    for (const auto &entry : trxEntries) {
        for (const tron::HistoryEntry &e : entry.trx->history()) {
            if (!e.incoming || e.failed || e.amount == 0
                || (!e.counterparty.isEmpty() && lookAlike(tron::addressText(e.counterparty), trxKnown))) {
                continue;
            }
            const QString key = QString("%1:%2:%3").arg(entry.id, QString::fromLatin1(e.txid.toHex()), e.asset);
            if (m_tracker.newEvent(key, e.time, e.block == 0)) {
                const bool token = e.asset != tronCoin().ticker;
                announce(eth::formatAmount(e.amount, TronWallet::decimals(e.asset)),
                         token ? assetDisplayName(tronUsdtId) : e.asset, entry.name, trxEntries.size() > 1, e.block == 0);
            }
        }
    }
}

}
