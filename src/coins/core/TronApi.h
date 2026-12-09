// SPDX-License-Identifier: BSD-3-Clause
// SPDX-FileCopyrightText: The Biscuit developers

#ifndef BISCUIT_TRONAPI_H
#define BISCUIT_TRONAPI_H

#include <optional>

#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

#include "Tron.h"

// What Biscuit asks of Tron nodes (java-tron's HTTP API, /wallet/…) and of
// TronGrid's history (/v1/accounts/…), and how it reads the answers. No
// network here: every field of the replies is checked. Requests use
// "visible": true, so addresses come back as T….
namespace biscuit::coins::tron {

// Full nodes that answer without an account: PublicNode and TronGrid
// (checked on 2026-12-09; drpc and Ankr need a key or a paid plan).
const QStringList &defaultNodes();
// The only history (list of an address's transactions) available without
// a key: TronGrid's. Limited per IP: asked sparingly.
inline const QString historyApi = QStringLiteral("https://api.trongrid.io");
// Where a transaction can be seen ("…/#/transaction/<txid>").
inline const QString explorer = QStringLiteral("https://tronscan.org");
// Block 0 of Tron's mainnet: a node on another chain is never used.
inline const QString mainnetGenesisBlockId = QStringLiteral("00000000000000001ebf88508a03865c71d452e25f4d51194196a1d22b6653dc");

// ------------------------------------------------------------------ chain

// getnowblock, getblockbynum.
struct Block {
    quint64 number = 0;
    QByteArray id;          // 32 bytes, starting with the number
    qint64 timestamp = 0;   // ms
};
std::optional<Block> parseBlock(const QJsonObject &reply);

// getchainparameters: what burning TRX for resources costs.
struct ChainParameters {
    qint64 energyFee = 0;             // sun per energy unit
    qint64 bandwidthFee = 0;          // sun per byte (getTransactionFee)
    qint64 newAccountFee = 0;         // sun, sending TRX to an address never used
    qint64 newAccountBandwidthFee = 0;   // sun, its bandwidth when none is staked
};
std::optional<ChainParameters> parseChainParameters(const QJsonObject &reply);

// ---------------------------------------------------------------- accounts

struct Permission {
    qint64 threshold = 1;
    QList<QPair<QByteArray, qint64>> keys;   // address (21 bytes), weight
};
// getaccount. `{}` is an address that never received anything: it exists
// once it receives TRX (or a token, sent by someone who pays for that).
struct AccountInfo {
    bool exists = false;
    qint64 balance = 0;                    // sun
    std::optional<Permission> owner;       // absent: the address's own key
    // Whether `address`'s own key can still sign for it alone (Biscuit signs
    // with the owner permission). False when the account was handed to other
    // keys: a scam with shared seeds, or a multisig set up elsewhere.
    bool controlledBy(const QByteArray &address) const;
};
std::optional<AccountInfo> parseAccount(const QJsonObject &reply);

// getaccountresource: what can be spent before burning TRX. Fields the
// node leaves out are 0.
struct Resources {
    qint64 freeBandwidth = 0;     // the daily 600 bytes, minus what was used
    qint64 stakedBandwidth = 0;
    qint64 energy = 0;
};
std::optional<Resources> parseResources(const QJsonObject &reply);

// triggerconstantcontract: a call run without a transaction (balanceOf, or
// a transfer to learn its energy).
struct ConstantResult {
    QByteArray result;      // the first return value
    qint64 energyUsed = 0;  // what the same call would need for real
};
std::optional<ConstantResult> parseConstantResult(const QJsonObject &reply);

// --------------------------------------------------------------- sending

// Bandwidth of a transaction: its size and 64 bytes for the result.
constexpr qint64 resultBytes = 64;
// The bandwidth `tx` will use once signed (one 65-byte signature).
qint64 bandwidthOf(const Transaction &tx);
// TRX burned for a TRX send of `bytes`, to an address that exists or not.
// Free bandwidth cannot pay for opening an address; staked bandwidth can.
qint64 trxTransferFee(qint64 bytes, bool recipientExists, const Resources &resources, const ChainParameters &params);
// TRX burned for a token send: the energy not covered by staked energy, and
// the bandwidth if none is left.
qint64 tokenTransferFee(qint64 bytes, qint64 energy, const Resources &resources, const ChainParameters &params);
// fee_limit for a token send needing `energy`: half as much again as its
// price, at least 1 TRX. Never more than maximumFeeLimit.
constexpr qint64 maximumFeeLimit = 100000000;   // 100 TRX
qint64 feeLimitFor(qint64 energy, const ChainParameters &params);

// broadcasthex: accepted (or already known), or why not.
struct Broadcast {
    bool accepted = false;
    QString error;
};
Broadcast parseBroadcast(const QJsonObject &reply, const QByteArray &txid);

// gettransactioninfobyid: `{}` until the transaction is in a block.
struct TransactionInfo {
    bool found = false;
    bool failed = false;
    quint64 block = 0;
    QDateTime time;
    qint64 fee = 0;   // sun burned
};
std::optional<TransactionInfo> parseTransactionInfo(const QJsonObject &reply, const QByteArray &txid);

// ---------------------------------------------------------------- history

struct HistoryEntry {
    QByteArray txid;            // 32 bytes
    QString asset;              // "TRX" or "USDT"
    bool incoming = false;
    u128 amount = 0;            // sun, or token units
    qint64 fee = 0;             // sun, paid by us (outgoing only; 0 if not known)
    QByteArray counterparty;    // 21 bytes
    QDateTime time;             // invalid while pending
    quint64 block = 0;          // 0 while pending
    bool failed = false;
};
// /v1/accounts/<address>/transactions: the TRX transfers to or from
// `address`, and the fee of every transaction it sent (token sends
// included, matched by txid). Other kinds (staking, delegations…) are left
// out. `next`: the link to older ones, if any.
struct TransactionsPage {
    QList<HistoryEntry> transfers;
    QHash<QByteArray, qint64> fees;   // txid -> sun burned, for those sent by `address`
    QString next;
};
std::optional<TransactionsPage> parseTransactions(const QJsonObject &reply, const QByteArray &address);
// /v1/accounts/<address>/transactions/trc20?contract_address=<USDT>: USDT
// transfers to or from `address`. Any other token is left out (spam).
std::optional<QList<HistoryEntry>> parseTokenTransfers(const QJsonObject &reply, const QByteArray &address);

}

#endif // BISCUIT_TRONAPI_H
