// SPDX-License-Identifier: BSD-3-Clause
// SPDX-FileCopyrightText: The Biscuit developers

#ifndef BISCUIT_TRONWALLET_H
#define BISCUIT_TRONWALLET_H

#include <functional>
#include <optional>

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QTimer>

#include "core/Tron.h"
#include "core/TronApi.h"

namespace biscuit::coins {

// A Tron wallet: TRX and USDT (TRC-20) on one address, from the BIP39 seed
// (m/44'/195'/0'/0/0, as TronLink). Balances, fees and sends go through
// public full nodes (one at a time, the next one if it fails), the history
// through TronGrid. Keeps a cache (balances, history) that the owner stores
// in the encrypted wallet file.
//
// Sending burns TRX for the network's resources when the address has none:
// a little for a TRX send; for a USDT send about 6.5 TRX, or 13 when the
// recipient holds no USDT yet (2026). Planning a send says how much, before
// anything is signed.
class TronWallet : public QObject {
    Q_OBJECT

public:
    enum class Status { Disconnected, Connecting, Synchronized };
    Q_ENUM(Status)

    TronWallet(tron::Account account, const QJsonObject &cache, QObject *parent = nullptr);

    QByteArray address() const { return m_address; }
    QString addressText() const { return tron::addressText(m_address); }
    Status status() const { return m_status; }
    QString nodeName() const;

    qint64 balance() const { return m_balance; }   // sun
    // "TRX" (sun) or "USDT" (its units).
    tron::u128 balance(const QString &asset) const;
    static int decimals(const QString &asset);
    // False when the account's keys were changed (another key, or a
    // multisig): this seed can no longer send from it.
    bool controlled() const { return m_controlled; }
    // Newest first, pending sends on top.
    QList<tron::HistoryEntry> history() const;
    // TRX burned by a typical send now ("TRX" to an address in use, "USDT"
    // to one that holds none: the most it costs); the plan gives the real
    // figure.
    std::optional<qint64> estimatedFee(const QString &asset) const;
    // A USDT send now: to an address that holds USDT, and to one that holds
    // none (the contract then opens a balance, twice the price).
    struct UsdtFees {
        qint64 toHolder = 0;
        qint64 toEmpty = 0;
    };
    std::optional<UsdtFees> usdtFees() const;
    // The fee to one recipient, for the Send screen: priceSend() asks the
    // node once per address, updated() tells when feeTo() knows.
    void priceSend(const QString &asset, const QString &address);
    std::optional<qint64> feeTo(const QString &asset, const QString &address) const;

    void setCustomNode(const QString &url);   // empty = the public nodes
    void start();
    void stop();
    bool isRunning() const { return m_running; }
    void refresh();

    // A send, checked and priced, waiting for the user's confirmation.
    struct Plan {
        QString asset;                // "TRX" or "USDT"
        QByteArray recipient;         // 21 bytes
        tron::u128 amount = 0;
        qint64 fee = 0;               // TRX burned, in sun (expected)
        qint64 feeLimit = 0;          // USDT: at most this much burned
        bool newRecipient = false;    // TRX: opens the address (1 TRX more)
        tron::Transaction tx;
    };
    // `amountText` is a decimal amount or "all". Asks the node for a recent
    // block, the recipient's account and (USDT) the energy, so the answer
    // comes later.
    void planSend(const QString &asset, const QString &address, const QString &amountText,
                  std::function<void(std::optional<Plan> plan, const QString &error)> done);
    // Signs, reads the signed bytes back to make sure they say exactly what
    // the plan says, and sends them to every node.
    void broadcast(const Plan &plan, std::function<void(const QString &txid, const QString &error)> done);

    QJsonObject cache() const;

signals:
    void statusChanged(Status status);
    void updated();          // balances, fees or history changed
    void cacheChanged();     // cache() should be saved

private:
    using Done = std::function<void(std::optional<QJsonObject> reply, const QString &error)>;
    void post(const QString &path, const QJsonObject &body, Done done, int attempt = 0);
    void getHistory(const QString &url, Done done);
    void checkNode(const QString &base, std::function<void(bool ok)> done);
    void retryHistory();
    QStringList nodes() const;
    bool networkAllowed() const;
    void setStatus(Status status);
    void refreshNode();
    void refreshHistory();
    void checkSent();
    void finishPlan(Plan plan, bool all, std::function<void(std::optional<Plan>, const QString &)> done);

    tron::Account m_account;
    QByteArray m_address;
    QString m_customNode;
    int m_node = 0;
    QSet<QString> m_checkedNodes;   // genesis block checked: on Tron's mainnet
    QHash<QString, QList<std::function<void(bool)>>> m_nodeChecks;   // being checked: who waits for it
    bool m_running = false;
    Status m_status = Status::Disconnected;
    QTimer m_timer;
    quint64 m_generation = 0;
    int m_refreshes = 0;
    int m_nodeRetries = 0;      // failed in a row before the first balance
    int m_historyRetries = 0;   // since the last history received

    qint64 m_balance = 0;
    tron::u128 m_usdt = 0;
    bool m_exists = false;
    bool m_controlled = true;
    std::optional<tron::Resources> m_resources;
    std::optional<tron::ChainParameters> m_params;
    QHash<QByteArray, qint64> m_energyTo;    // recipient -> energy of a USDT send
    QHash<QByteArray, bool> m_recipients;    // recipient -> whether it is open on Tron
    QSet<QByteArray> m_pricing;              // asked, not answered yet: asset + recipient
    QHash<QByteArray, tron::HistoryEntry> m_history;   // key: txid + asset
    struct Sent {
        tron::HistoryEntry entry;
        qint64 expiration = 0;   // ms: never in a block after this
    };
    QHash<QByteArray, Sent> m_sent;   // broadcast here, not seen in a block yet
    bool m_fetching = false;
};

}

#endif // BISCUIT_TRONWALLET_H
