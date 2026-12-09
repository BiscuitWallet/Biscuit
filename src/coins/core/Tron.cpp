// SPDX-License-Identifier: BSD-3-Clause
// SPDX-FileCopyrightText: The Biscuit developers

#include "Tron.h"

#include <wally_core.h>
#include <wally_crypto.h>

#include "WallyInit.h"

namespace biscuit::coins::tron {

namespace {
    const unsigned char *bytes(const QByteArray &b) { return reinterpret_cast<const unsigned char *>(b.constData()); }

    void fail(QString *error, const QString &message) {
        if (error) *error = message;
    }

    QByteArray sha256(const QByteArray &data) {
        QByteArray out(SHA256_LEN, '\0');
        wally_sha256(bytes(data), size_t(data.size()), reinterpret_cast<unsigned char *>(out.data()), size_t(out.size()));
        return out;
    }

    const QString transferUrl = "type.googleapis.com/protocol.TransferContract";
    const QString triggerUrl = "type.googleapis.com/protocol.TriggerSmartContract";

    // ------------------------------------------------------------ protobuf

    // Only what the two transactions use: varints (wire type 0) and
    // length-delimited fields (wire type 2). Writers skip default values, as
    // protobuf does, so that the bytes are the canonical ones.
    namespace pb {
        QByteArray varint(quint64 v) {
            QByteArray out;
            while (v >= 0x80) {
                out.append(char(quint8(v & 0x7F) | 0x80));
                v >>= 7;
            }
            out.append(char(quint8(v)));
            return out;
        }

        QByteArray uintField(int field, quint64 value) {
            return value == 0 ? QByteArray() : varint(quint64(field) << 3) + varint(value);
        }

        QByteArray bytesField(int field, const QByteArray &value) {
            return value.isEmpty() ? QByteArray() : varint((quint64(field) << 3) | 2) + varint(quint64(value.size())) + value;
        }

        struct Field {
            int number = 0;
            bool isBytes = false;
            quint64 value = 0;
            QByteArray bytes;
        };

        std::optional<quint64> readVarint(const QByteArray &data, int &pos) {
            quint64 v = 0;
            for (int shift = 0; shift < 64 && pos < data.size(); shift += 7) {
                const quint8 b = quint8(data.at(pos++));
                if (shift == 63 && b > 1) return std::nullopt;
                v |= quint64(b & 0x7F) << shift;
                if (!(b & 0x80)) return v;
            }
            return std::nullopt;
        }

        // Every field of a message, in order; nullopt on any other wire type
        // or a truncated field.
        std::optional<QList<Field>> parse(const QByteArray &data) {
            QList<Field> fields;
            int pos = 0;
            while (pos < data.size()) {
                const auto key = readVarint(data, pos);
                if (!key || (*key >> 3) == 0 || (*key >> 3) > 1000) return std::nullopt;
                Field f;
                f.number = int(*key >> 3);
                const int wire = int(*key & 7);
                if (wire == 0) {
                    const auto v = readVarint(data, pos);
                    if (!v) return std::nullopt;
                    f.value = *v;
                } else if (wire == 2) {
                    const auto len = readVarint(data, pos);
                    if (!len || *len > quint64(data.size() - pos)) return std::nullopt;
                    f.isBytes = true;
                    f.bytes = data.mid(pos, int(*len));
                    pos += int(*len);
                } else {
                    return std::nullopt;
                }
                fields << f;
            }
            return fields;
        }
    }

    QByteArray contractValue(const Transaction &tx) {
        if (tx.type == ContractType::Transfer) {
            // protocol.TransferContract
            return pb::bytesField(1, tx.owner) + pb::bytesField(2, tx.to) + pb::uintField(3, quint64(tx.amount));
        }
        // protocol.TriggerSmartContract
        return pb::bytesField(1, tx.owner) + pb::bytesField(2, tx.to) + pb::uintField(3, quint64(tx.amount))
               + pb::bytesField(4, tx.data);
    }

    bool validAddress(const QByteArray &a) {
        return a.size() == 21 && a.at(0) == addressPrefix;
    }
}

// ---------------------------------------------------------------- addresses

QString addressText(const QByteArray &address) {
    ensureWallyInit();
    char *out = nullptr;
    if (!validAddress(address) || wally_base58_from_bytes(bytes(address), size_t(address.size()), BASE58_FLAG_CHECKSUM, &out) != WALLY_OK) {
        return {};
    }
    const QString text = QString::fromLatin1(out);
    wally_free_string(out);
    return text;
}

std::optional<QByteArray> parseAddress(const QString &text, QString *error) {
    ensureWallyInit();
    const QString t = text.trimmed();
    if (t.startsWith("0x", Qt::CaseInsensitive)) {
        fail(error, "This is an Ethereum-style address (0x…). A Tron address starts with T.");
        return std::nullopt;
    }
    if (t.size() != 34 || !t.startsWith('T')) {
        fail(error, "Not a Tron address (T…, 34 characters).");
        return std::nullopt;
    }
    QByteArray out(21 + BASE58_CHECKSUM_LEN, '\0');
    size_t written = 0;
    const QByteArray latin = t.toLatin1();
    if (wally_base58_to_bytes(latin.constData(), BASE58_FLAG_CHECKSUM, reinterpret_cast<unsigned char *>(out.data()),
                              size_t(out.size()), &written) != WALLY_OK || written != 21) {
        fail(error, "This address has a typo (its checksum does not match).");
        return std::nullopt;
    }
    out.truncate(21);
    if (!validAddress(out)) {
        fail(error, "Not a Tron mainnet address.");
        return std::nullopt;
    }
    return out;
}

QByteArray addressFromPublicKey(const QByteArray &publicKey) {
    const QByteArray eth = eth::addressFromPublicKey(publicKey);
    return eth.isEmpty() ? QByteArray() : QByteArray(1, addressPrefix) + eth;
}

QByteArray addressFromPrivateKey(const QByteArray &privateKey) {
    const QByteArray eth = eth::addressFromPrivateKey(privateKey);
    return eth.isEmpty() ? QByteArray() : QByteArray(1, addressPrefix) + eth;
}

std::optional<Account> Account::fromSeed(const QByteArray &seed) {
    auto account = eth::Account::fromSeed(seed, coinType);
    if (!account) {
        return std::nullopt;
    }
    return Account(std::move(*account));
}

QByteArray Account::address(quint32 index) const {
    const QByteArray eth = m_account.address(index);
    return eth.isEmpty() ? QByteArray() : QByteArray(1, addressPrefix) + eth;
}

QByteArray Account::privateKey(quint32 index) const {
    return m_account.privateKey(index);
}

// ---------------------------------------------------------------- tokens

const Token &usdt() {
    // TR7NHqjeKQxGTCi8q8ZY4pL8otSzgjLj6t: Tether's contract, 6 decimals.
    static const Token t{"USDT", "Tether USD", QByteArray::fromHex("41a614f803b6fd780986a42c78ec9c7f77e6ded13c"), 6};
    return t;
}

const QList<Token> &tokens() {
    static const QList<Token> list{usdt()};
    return list;
}

const Token *tokenByContract(const QByteArray &contract) {
    for (const Token &t : tokens()) {
        if (t.contract == contract) return &t;
    }
    return nullptr;
}

QByteArray trc20TransferData(const QByteArray &to, u128 amount) {
    return validAddress(to) ? eth::erc20TransferData(to.mid(1), amount) : QByteArray();
}

std::optional<QPair<QByteArray, u128>> decodeTrc20Transfer(const QByteArray &data) {
    const auto transfer = eth::decodeErc20Transfer(data);
    if (!transfer) {
        return std::nullopt;
    }
    return QPair<QByteArray, u128>(QByteArray(1, addressPrefix) + transfer->first, transfer->second);
}

// ------------------------------------------------------------- transactions

void Transaction::setReferenceBlock(const QByteArray &blockId) {
    refBlockBytes = blockId.mid(6, 2);
    refBlockHash = blockId.mid(8, 8);
}

QByteArray Transaction::rawData() const {
    const QString &url = type == ContractType::Transfer ? transferUrl : triggerUrl;
    const QByteArray any = pb::bytesField(1, url.toLatin1()) + pb::bytesField(2, contractValue(*this));
    const QByteArray contract = pb::uintField(1, quint64(type)) + pb::bytesField(2, any);
    return pb::bytesField(1, refBlockBytes) + pb::bytesField(4, refBlockHash) + pb::uintField(8, quint64(expiration))
           + pb::bytesField(11, contract) + pb::uintField(14, quint64(timestamp)) + pb::uintField(18, quint64(feeLimit));
}

QByteArray Transaction::txid() const {
    return sha256(rawData());
}

bool Transaction::operator==(const Transaction &o) const {
    return type == o.type && owner == o.owner && to == o.to && amount == o.amount && data == o.data
           && refBlockBytes == o.refBlockBytes && refBlockHash == o.refBlockHash && expiration == o.expiration
           && timestamp == o.timestamp && feeLimit == o.feeLimit;
}

std::optional<Transaction> decodeRaw(const QByteArray &rawData, QString *error) {
    const auto malformed = [error] {
        fail(error, "Malformed transaction");
        return std::nullopt;
    };
    const auto fields = pb::parse(rawData);
    if (!fields) return malformed();
    Transaction tx;
    QByteArray contract;
    int contracts = 0;
    for (const pb::Field &f : *fields) {
        const bool b = f.isBytes;
        if (f.number == 1 && b) tx.refBlockBytes = f.bytes;
        else if (f.number == 4 && b) tx.refBlockHash = f.bytes;
        else if (f.number == 8 && !b) tx.expiration = qint64(f.value);
        else if (f.number == 11 && b) { contract = f.bytes; ++contracts; }
        else if (f.number == 14 && !b) tx.timestamp = qint64(f.value);
        else if (f.number == 18 && !b) tx.feeLimit = qint64(f.value);
        else return malformed();   // data, scripts, permissions…: not ours
    }
    if (contracts != 1) return malformed();

    const auto c = pb::parse(contract);
    if (!c || c->size() != 2 || c->at(0).number != 1 || c->at(0).isBytes || c->at(1).number != 2 || !c->at(1).isBytes) {
        return malformed();
    }
    const quint64 type = c->at(0).value;
    if (type != quint64(ContractType::Transfer) && type != quint64(ContractType::TriggerSmartContract)) {
        fail(error, "Not a TRX or token transfer");
        return std::nullopt;
    }
    tx.type = ContractType(type);
    const auto any = pb::parse(c->at(1).bytes);
    if (!any || any->size() != 2 || any->at(0).number != 1 || !any->at(0).isBytes || any->at(1).number != 2 || !any->at(1).isBytes
        || QString::fromLatin1(any->at(0).bytes) != (tx.type == ContractType::Transfer ? transferUrl : triggerUrl)) {
        return malformed();
    }
    const auto value = pb::parse(any->at(1).bytes);
    if (!value) return malformed();
    for (const pb::Field &f : *value) {
        if (f.number == 1 && f.isBytes) tx.owner = f.bytes;
        else if (f.number == 2 && f.isBytes) tx.to = f.bytes;
        else if (f.number == 3 && !f.isBytes) tx.amount = qint64(f.value);
        else if (f.number == 4 && f.isBytes && tx.type == ContractType::TriggerSmartContract) tx.data = f.bytes;
        else return malformed();
    }
    if (!validAddress(tx.owner) || !validAddress(tx.to) || tx.amount < 0 || tx.expiration < 0 || tx.timestamp < 0
        || tx.feeLimit < 0 || tx.rawData() != rawData) {   // the canonical bytes, nothing else
        return malformed();
    }
    return tx;
}

std::optional<QByteArray> recoverSigner(const QByteArray &txid, const QByteArray &signature) {
    ensureWallyInit();
    if (txid.size() != 32 || signature.size() != 65) {
        return std::nullopt;
    }
    int v = quint8(signature.at(64));
    if (v >= 27) v -= 27;
    if (v > 1) {
        return std::nullopt;
    }
    // libwally's recoverable form: [27 + 4 (compressed) + recovery id, r, s].
    const QByteArray sig = QByteArray(1, char(27 + 4 + v)) + signature.left(64);
    QByteArray pub(EC_PUBLIC_KEY_LEN, '\0');
    if (wally_ec_sig_to_public_key(bytes(txid), size_t(txid.size()), bytes(sig), size_t(sig.size()),
                                   reinterpret_cast<unsigned char *>(pub.data()), size_t(pub.size())) != WALLY_OK) {
        return std::nullopt;
    }
    return addressFromPublicKey(pub);
}

std::optional<QByteArray> sign(const Transaction &tx, const QByteArray &privateKey, QString *error) {
    ensureWallyInit();
    if (!validAddress(tx.owner) || !validAddress(tx.to)) {
        fail(error, "Invalid address");
        return std::nullopt;
    }
    if (tx.refBlockBytes.size() != 2 || tx.refBlockHash.size() != 8 || tx.expiration <= 0 || tx.timestamp <= 0) {
        fail(error, "No reference block");
        return std::nullopt;
    }
    if (tx.type == ContractType::TriggerSmartContract && (tx.feeLimit <= 0 || tx.data.isEmpty())) {
        fail(error, "Invalid token transfer");
        return std::nullopt;
    }
    if (tx.amount < 0 || (tx.type == ContractType::Transfer && tx.amount == 0)) {
        fail(error, "Invalid amount");
        return std::nullopt;
    }
    if (privateKey.size() != EC_PRIVATE_KEY_LEN || addressFromPrivateKey(privateKey) != tx.owner) {
        fail(error, "This key is not the sender's");
        return std::nullopt;
    }
    const QByteArray raw = tx.rawData();
    const QByteArray hash = sha256(raw);
    // libsecp256k1 (RFC 6979, low s); [header, r, s] -> r, s, 27 + recovery id.
    QByteArray sig(EC_SIGNATURE_RECOVERABLE_LEN, '\0');
    if (wally_ec_sig_from_bytes(bytes(privateKey), size_t(privateKey.size()), bytes(hash), size_t(hash.size()),
                                EC_FLAG_ECDSA | EC_FLAG_RECOVERABLE,
                                reinterpret_cast<unsigned char *>(sig.data()), size_t(sig.size())) != WALLY_OK) {
        fail(error, "Unable to sign");
        return std::nullopt;
    }
    const int recovery = (quint8(sig.at(0)) - 27) & 3;
    const QByteArray signature = sig.mid(1, 64) + QByteArray(1, char(27 + recovery));
    wally_bzero(sig.data(), size_t(sig.size()));
    return pb::bytesField(1, raw) + pb::bytesField(2, signature);
}

std::optional<SignedTransaction> decode(const QByteArray &signedTx, QString *error) {
    const auto fields = pb::parse(signedTx);
    if (!fields || fields->size() != 2 || fields->at(0).number != 1 || !fields->at(0).isBytes
        || fields->at(1).number != 2 || !fields->at(1).isBytes) {
        fail(error, "Malformed transaction");
        return std::nullopt;
    }
    const auto tx = decodeRaw(fields->at(0).bytes, error);
    if (!tx) {
        return std::nullopt;
    }
    SignedTransaction out;
    out.tx = *tx;
    out.txid = tx->txid();
    const auto from = recoverSigner(out.txid, fields->at(1).bytes);
    if (!from) {
        fail(error, "Invalid signature");
        return std::nullopt;
    }
    out.from = *from;
    return out;
}

}
