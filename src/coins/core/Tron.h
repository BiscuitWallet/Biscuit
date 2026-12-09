// SPDX-License-Identifier: BSD-3-Clause
// SPDX-FileCopyrightText: The Biscuit developers

#ifndef BISCUIT_TRON_H
#define BISCUIT_TRON_H

#include <optional>

#include <QByteArray>
#include <QList>
#include <QPair>
#include <QString>

#include "Eth.h"

// Tron: addresses, TRX transfers and TRC-20 (USDT) transfers. No network, no
// UI: fully unit tested. The keys, the address hash and the signatures are
// Ethereum's (secp256k1 with libwally, Keccak-256), so nothing new signs
// here: only the encoding differs, base58check addresses and protobuf
// transactions, written by hand for the two kinds Biscuit sends.
namespace biscuit::coins::tron {

using eth::u128;

constexpr quint32 coinType = 195;      // m/44'/195'/0'/0/index, as TronLink and Trust Wallet
constexpr int trxDecimals = 6;         // 1 TRX = 1,000,000 sun
constexpr char addressPrefix = 0x41;   // mainnet: every address starts with T

// ---------------------------------------------------------------- addresses

// Addresses are 21 bytes: 0x41 and the 20 bytes of the Ethereum address of
// the same key. Shown as base58check, "T…" (34 characters).
QString addressText(const QByteArray &address);
// 21 bytes from "T…", checksum checked. Refuses a 0x… address, which only
// looks like the same account (see the Receive warnings).
std::optional<QByteArray> parseAddress(const QString &text, QString *error = nullptr);
QByteArray addressFromPublicKey(const QByteArray &publicKey);
QByteArray addressFromPrivateKey(const QByteArray &privateKey);

// Keys from the BIP39 seed at m/44'/195'/0'/0/index.
class Account {
public:
    static std::optional<Account> fromSeed(const QByteArray &seed);

    QByteArray address(quint32 index = 0) const;      // 21 bytes
    // Private key (32 bytes) for signing. Callers must wipe it after use.
    QByteArray privateKey(quint32 index = 0) const;

private:
    explicit Account(eth::Account account) : m_account(std::move(account)) {}
    eth::Account m_account;
};

// ---------------------------------------------------------------- tokens

struct Token {
    QString symbol;
    QString name;
    QByteArray contract;   // 21 bytes
    int decimals;
};
// Tether's USDT on Tron (TRC-20). A fixed list, as on Ethereum: no other
// token can be added, which rules out fake copies.
const Token &usdt();
const QList<Token> &tokens();
const Token *tokenByContract(const QByteArray &contract);

// transfer(address,uint256) call data, the same ABI as ERC-20 (the address
// without its 0x41).
QByteArray trc20TransferData(const QByteArray &to, u128 amount);
// Recipient (21 bytes) and amount of transfer() call data.
std::optional<QPair<QByteArray, u128>> decodeTrc20Transfer(const QByteArray &data);

// ------------------------------------------------------------- transactions

// The two contracts Biscuit sends (protocol.Transaction.Contract.ContractType).
enum class ContractType {
    Transfer = 1,                // TRX
    TriggerSmartContract = 31,   // a TRC-20 transfer
};

struct Transaction {
    ContractType type = ContractType::Transfer;
    QByteArray owner;           // sender, 21 bytes
    QByteArray to;              // Transfer: the recipient; TriggerSmartContract: the token contract
    qint64 amount = 0;          // Transfer: in sun; TriggerSmartContract: TRX sent along (always 0 here)
    QByteArray data;            // TriggerSmartContract: the call
    QByteArray refBlockBytes;   // 2 bytes of a recent block's number…
    QByteArray refBlockHash;    // …and 8 of its id: valid on that chain only
    qint64 expiration = 0;      // ms since 1970: refused by the network after
    qint64 timestamp = 0;       // ms since 1970
    qint64 feeLimit = 0;        // TriggerSmartContract: at most this many sun burned for energy

    // Refers to a recent block (its 32-byte id starts with its number).
    void setReferenceBlock(const QByteArray &blockId);

    // protocol.Transaction.raw, in canonical protobuf form (fields in
    // order, no default values): what the network hashes too.
    QByteArray rawData() const;
    QByteArray txid() const;   // sha256 of rawData

    bool operator==(const Transaction &other) const;
};

// The raw data of a transaction, read back strictly: only the fields and the
// two contracts above, in canonical form.
std::optional<Transaction> decodeRaw(const QByteArray &rawData, QString *error = nullptr);

// Signed transaction (protocol.Transaction: raw data and one signature), as
// /wallet/broadcasthex takes it. The signature is r, s, then v = 27 + the
// recovery id, as TronWeb writes it.
std::optional<QByteArray> sign(const Transaction &tx, const QByteArray &privateKey, QString *error = nullptr);

struct SignedTransaction {
    Transaction tx;
    QByteArray from;   // 21 bytes, recovered from the signature
    QByteArray txid;
};
// Reads back a signed transaction: what will really be sent, and by whom.
std::optional<SignedTransaction> decode(const QByteArray &signedTx, QString *error = nullptr);
// The signer of a txid (32 bytes) from a 65-byte signature, v being 0/1 or
// 27/28 (both are found on the network).
std::optional<QByteArray> recoverSigner(const QByteArray &txid, const QByteArray &signature);

}

#endif // BISCUIT_TRON_H
