// SPDX-License-Identifier: BSD-3-Clause
// SPDX-FileCopyrightText: The Biscuit developers

#include "TronApi.h"

#include <algorithm>
#include <cctype>

#include <QJsonArray>
#include <QTimeZone>

namespace biscuit::coins::tron {

namespace {
    // A JSON number that is a whole, non-negative value (the API never
    // sends larger ones than 2^53 for these fields).
    std::optional<qint64> integer(const QJsonValue &v) {
        if (!v.isDouble()) return std::nullopt;
        const double d = v.toDouble();
        if (d < 0 || d > 9007199254740992.0 || d != double(qint64(d))) return std::nullopt;
        return qint64(d);
    }

    qint64 integerOr0(const QJsonObject &o, const QString &key) {
        return o.contains(key) ? integer(o.value(key)).value_or(-1) : 0;
    }

    std::optional<QByteArray> hexBytes(const QJsonValue &v, int size = -1) {
        if (!v.isString()) return std::nullopt;
        const QString s = v.toString();
        if (s.size() % 2 || std::any_of(s.begin(), s.end(), [](QChar c) { return !std::isxdigit(c.toLatin1()); })) {
            return std::nullopt;
        }
        const QByteArray b = QByteArray::fromHex(s.toLatin1());
        if (size >= 0 && b.size() != size) return std::nullopt;
        return b;
    }

    std::optional<QByteArray> address(const QJsonValue &v) {
        return v.isString() ? parseAddress(v.toString()) : std::nullopt;
    }

    QDateTime fromMs(qint64 ms) {
        return ms > 0 ? QDateTime::fromMSecsSinceEpoch(ms, QTimeZone::UTC) : QDateTime();
    }

    std::optional<Permission> parsePermission(const QJsonObject &o) {
        Permission p;
        const auto threshold = integer(o.value("threshold"));
        if (!threshold || *threshold < 1 || !o.value("keys").isArray()) return std::nullopt;
        p.threshold = *threshold;
        for (const QJsonValue &k : o.value("keys").toArray()) {
            const auto a = address(k.toObject().value("address"));
            const auto w = integer(k.toObject().value("weight"));
            if (!a || !w) return std::nullopt;
            p.keys.append({*a, *w});
        }
        return p;
    }
}

const QStringList &defaultNodes() {
    static const QStringList list{"https://tron-rpc.publicnode.com", "https://api.trongrid.io"};
    return list;
}

std::optional<Block> parseBlock(const QJsonObject &reply) {
    const auto id = hexBytes(reply.value("blockID"), 32);
    const QJsonObject raw = reply.value("block_header").toObject().value("raw_data").toObject();
    // Nodes leave out what is 0: block 0 comes without number or timestamp.
    const qint64 number = integerOr0(raw, "number");
    const auto timestamp = number == 0 && !raw.contains("timestamp") ? std::optional<qint64>(0) : integer(raw.value("timestamp"));
    if (!id || !timestamp || number < 0) {
        return std::nullopt;
    }
    // Its id starts with its number (8 bytes, big-endian).
    quint64 fromId = 0;
    for (int i = 0; i < 8; ++i) fromId = (fromId << 8) | quint8(id->at(i));
    if (fromId != quint64(number)) {
        return std::nullopt;
    }
    return Block{quint64(number), *id, *timestamp};
}

std::optional<ChainParameters> parseChainParameters(const QJsonObject &reply) {
    ChainParameters p{-1, -1, -1, -1};
    for (const QJsonValue &v : reply.value("chainParameter").toArray()) {
        const QJsonObject o = v.toObject();
        const QString key = o.value("key").toString();
        const qint64 value = integer(o.value("value")).value_or(-1);
        if (key == "getEnergyFee") p.energyFee = value;
        else if (key == "getTransactionFee") p.bandwidthFee = value;
        else if (key == "getCreateNewAccountFeeInSystemContract") p.newAccountFee = value;
        else if (key == "getCreateAccountFee") p.newAccountBandwidthFee = value;
    }
    // Sane bounds: a node lying about prices cannot make Biscuit burn a fortune.
    if (p.energyFee <= 0 || p.energyFee > 10000 || p.bandwidthFee <= 0 || p.bandwidthFee > 100000
        || p.newAccountFee < 0 || p.newAccountFee > 10000000 || p.newAccountBandwidthFee < 0 || p.newAccountBandwidthFee > 10000000) {
        return std::nullopt;
    }
    return p;
}

bool AccountInfo::controlledBy(const QByteArray &address) const {
    if (!owner) {
        return true;
    }
    for (const auto &[key, weight] : owner->keys) {
        if (key == address && weight >= owner->threshold) return true;
    }
    return false;
}

std::optional<AccountInfo> parseAccount(const QJsonObject &reply) {
    AccountInfo info;
    if (reply.isEmpty()) {
        return info;   // never used
    }
    if (!address(reply.value("address"))) {
        return std::nullopt;
    }
    info.exists = true;
    info.balance = integerOr0(reply, "balance");   // left out when 0
    if (info.balance < 0) {
        return std::nullopt;
    }
    if (reply.contains("owner_permission")) {
        info.owner = parsePermission(reply.value("owner_permission").toObject());
        if (!info.owner) return std::nullopt;
    }
    return info;
}

std::optional<Resources> parseResources(const QJsonObject &reply) {
    const qint64 freeLimit = integerOr0(reply, "freeNetLimit"), freeUsed = integerOr0(reply, "freeNetUsed");
    const qint64 netLimit = integerOr0(reply, "NetLimit"), netUsed = integerOr0(reply, "NetUsed");
    const qint64 energyLimit = integerOr0(reply, "EnergyLimit"), energyUsed = integerOr0(reply, "EnergyUsed");
    if (std::min({freeLimit, freeUsed, netLimit, netUsed, energyLimit, energyUsed}) < 0) {
        return std::nullopt;
    }
    return Resources{std::max<qint64>(0, freeLimit - freeUsed), std::max<qint64>(0, netLimit - netUsed),
                     std::max<qint64>(0, energyLimit - energyUsed)};
}

std::optional<ConstantResult> parseConstantResult(const QJsonObject &reply) {
    if (!reply.value("result").toObject().value("result").toBool()) {
        return std::nullopt;   // reverted, or an error message
    }
    const QJsonArray results = reply.value("constant_result").toArray();
    const auto first = results.isEmpty() ? std::nullopt : hexBytes(results.at(0));
    const qint64 energy = integerOr0(reply, "energy_used");
    if (!first || energy < 0) {
        return std::nullopt;
    }
    return ConstantResult{*first, energy};
}

qint64 bandwidthOf(const Transaction &tx) {
    auto varintSize = [](qint64 n) { int size = 1; while (n >= 0x80) { n >>= 7; ++size; } return size; };
    const qint64 raw = tx.rawData().size();
    // protocol.Transaction: raw_data (field 1) and the signature (field 2).
    return 1 + varintSize(raw) + raw + 1 + 1 + 65 + resultBytes;
}

qint64 trxTransferFee(qint64 bytes, bool recipientExists, const Resources &r, const ChainParameters &p) {
    if (!recipientExists) {
        return p.newAccountFee + (r.stakedBandwidth >= bytes ? 0 : p.newAccountBandwidthFee);
    }
    return r.stakedBandwidth >= bytes || r.freeBandwidth >= bytes ? 0 : bytes * p.bandwidthFee;
}

qint64 tokenTransferFee(qint64 bytes, qint64 energy, const Resources &r, const ChainParameters &p) {
    const qint64 energyBurn = std::max<qint64>(0, energy - r.energy) * p.energyFee;
    const qint64 bandwidthBurn = r.stakedBandwidth >= bytes || r.freeBandwidth >= bytes ? 0 : bytes * p.bandwidthFee;
    return energyBurn + bandwidthBurn;
}

qint64 feeLimitFor(qint64 energy, const ChainParameters &p) {
    const qint64 limit = std::max<qint64>(1000000, energy * p.energyFee * 3 / 2);
    return std::min(limit, maximumFeeLimit);
}

Broadcast parseBroadcast(const QJsonObject &reply, const QByteArray &txid) {
    const QString code = reply.value("code").toString();
    if (reply.value("result").toBool() && (!reply.contains("txid") || hexBytes(reply.value("txid")) == txid)) {
        return {true, {}};
    }
    if (code == "DUP_TRANSACTION_ERROR") {
        return {true, {}};   // another node passed it on first
    }
    // The reason comes hex-encoded; some errors ("Error": …) come plain.
    const auto message = hexBytes(reply.value("message"));
    QString text = message ? QString::fromUtf8(*message) : reply.value("message").toString();
    if (text.isEmpty()) text = reply.value("Error").toString();
    if (text.isEmpty()) text = code;
    return {false, text.isEmpty() ? QString("The Tron node refused the transaction.") : text};
}

std::optional<TransactionInfo> parseTransactionInfo(const QJsonObject &reply, const QByteArray &txid) {
    TransactionInfo info;
    if (reply.isEmpty()) {
        return info;
    }
    const auto block = integer(reply.value("blockNumber"));
    const auto time = integer(reply.value("blockTimeStamp"));
    if (hexBytes(reply.value("id"), 32) != txid || !block || !time) {
        return std::nullopt;
    }
    info.found = true;
    info.block = quint64(*block);
    info.time = fromMs(*time);
    info.fee = integerOr0(reply, "fee");
    // A TRX transfer has no receipt result; a contract call says SUCCESS or why not.
    const QString result = reply.value("receipt").toObject().value("result").toString();
    info.failed = reply.value("result").toString() == "FAILED" || (!result.isEmpty() && result != "SUCCESS");
    return info.fee < 0 ? std::nullopt : std::optional(info);
}

std::optional<TransactionsPage> parseTransactions(const QJsonObject &reply, const QByteArray &self) {
    if (!reply.value("success").toBool() || !reply.value("data").isArray()) {
        return std::nullopt;
    }
    TransactionsPage page;
    page.next = reply.value("meta").toObject().value("links").toObject().value("next").toString();
    for (const QJsonValue &v : reply.value("data").toArray()) {
        const QJsonObject t = v.toObject();
        const auto txid = hexBytes(t.value("txID"), 32);
        const QJsonArray contracts = t.value("raw_data").toObject().value("contract").toArray();
        if (!txid || contracts.size() != 1) {
            continue;   // internal transactions and the like: not ours to show
        }
        const QJsonObject contract = contracts.at(0).toObject();
        const QJsonObject value = contract.value("parameter").toObject().value("value").toObject();
        // Addresses in hex here (41…), whatever "visible".
        const auto owner = hexBytes(value.value("owner_address"), 21);
        const QJsonObject ret = t.value("ret").toArray().at(0).toObject();
        const qint64 fee = integerOr0(ret, "fee");
        if (owner == self && fee > 0) {
            page.fees.insert(*txid, fee);
        }
        if (contract.value("type").toString() != "TransferContract") {
            continue;
        }
        const auto to = hexBytes(value.value("to_address"), 21);
        const auto amount = integer(value.value("amount"));
        const auto block = integer(t.value("blockNumber"));
        if (!owner || !to || !amount || !block || (owner != self && to != self) || *owner == *to) {
            continue;
        }
        HistoryEntry e;
        e.txid = *txid;
        e.asset = "TRX";
        e.incoming = to == self;
        e.amount = u128(*amount);
        e.fee = e.incoming ? 0 : std::max<qint64>(0, fee);
        e.counterparty = e.incoming ? *owner : *to;
        e.time = fromMs(integerOr0(t, "block_timestamp"));
        e.block = quint64(*block);
        e.failed = ret.value("contractRet").toString() != "SUCCESS";
        page.transfers << e;
    }
    return page;
}

std::optional<QList<HistoryEntry>> parseTokenTransfers(const QJsonObject &reply, const QByteArray &self) {
    if (!reply.value("success").toBool() || !reply.value("data").isArray()) {
        return std::nullopt;
    }
    QList<HistoryEntry> list;
    for (const QJsonValue &v : reply.value("data").toArray()) {
        const QJsonObject t = v.toObject();
        const auto contract = address(t.value("token_info").toObject().value("address"));
        const Token *token = contract ? tokenByContract(*contract) : nullptr;
        const auto txid = hexBytes(t.value("transaction_id"), 32);
        const auto from = address(t.value("from")), to = address(t.value("to"));
        const auto amount = eth::parseAmount(t.value("value").toString(), 0);
        if (!token || !txid || !from || !to || !amount || t.value("type").toString() != "Transfer"
            || (*from != self && *to != self) || *from == *to) {
            continue;
        }
        HistoryEntry e;
        e.txid = *txid;
        e.asset = token->symbol;
        e.incoming = *to == self;
        e.amount = *amount;
        e.counterparty = e.incoming ? *from : *to;
        e.time = fromMs(integerOr0(t, "block_timestamp"));
        e.block = 1;   // listed only once in a block; its number is not given
        list << e;
    }
    return list;
}

}
