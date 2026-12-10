// SPDX-License-Identifier: BSD-3-Clause
// SPDX-FileCopyrightText: The Biscuit developers

// Tron addresses, TRX and USDT (TRC-20) transactions, checked against real
// mainnet transactions read from TronGrid on 2026-12-09 (raw data, txID,
// signature and the fields TronGrid decoded), and Tether's contract address.

#include <QtTest>

#include <QFile>
#include <QJsonDocument>

#include "Assets.h"
#include "Bip39.h"
#include "Tron.h"
#include "TronApi.h"

using namespace biscuit::coins;
using namespace biscuit::coins::tron;

namespace {
    const QString abandonAbout = "abandon abandon abandon abandon abandon abandon abandon abandon abandon abandon abandon about";
    QByteArray hex(const char *h) { return QByteArray::fromHex(h); }

    // A TRX transfer: 1.5 TRX, block 88718750 era.
    const QByteArray trxRaw = hex(
        "0a02bd862208b79f248a1324529a40a0e1dddba5345a67080112630a2d747970652e676f6f676c65617069732e636f6d2f70726f74"
        "6f636f6c2e5472616e73666572436f6e747261637412320a154107e8e046bcfe4098541b8a34ce2f9fd3fc708e631215414cb9c601"
        "b9439183cedc5c35eebf77aba19260f018e0c65b709d95dadba534");
    const QByteArray trxSig = hex(
        "1e38023ceb00619058d11cb349ed189d6e707b34a5da8bce88f2d9fd27f40ef74a763b14716e26a72129388410bb7828a8e640ed88"
        "e7f6d1550627be6c3bdfc901");
    const QByteArray trxTxid = hex("fda850ab0b225256c777c02dc9cc5f52511606cede81dd2b7388ff3cae4b6e34");

    // A USDT transfer, signature with v = 28.
    const QByteArray usdtRaw = hex(
        "0a02b5c32208f8b1a04867adf20c40f8d1af80a6345aae01081f12a9010a31747970652e676f6f676c65617069732e636f6d2f7072"
        "6f746f636f6c2e54726967676572536d617274436f6e747261637412740a15413edb85e1956686c5664852f63b62025817455bfb12"
        "1541a614f803b6fd780986a42c78ec9c7f77e6ded13c2244a9059cbb0000000000000000000000005ac49258ba95b9fe4e1b141001"
        "02918b7e4f3f990000000000000000000000000000000000000000000000000000000006db22d8709bb0eed8a534900180a3c347");
    const QByteArray usdtSig = hex(
        "9b9e1dc438b81d0af5533d207e0fc4ad5d9378602ce262e645daa815c0a13861606d442964b923482b6629290d3ec1a6f017a8691a"
        "b92566aba56a07faa56cd51c");
    const QByteArray usdtTxid = hex("9e9b57dcbd5a3e7873bc6f0b6ca5317e98f8822ac364a3c45925418738373cfe");

    // Another USDT transfer, signature with v = 0.
    const QByteArray usdt2Raw = hex(
        "0a02bd752208a43890558823126440d8a7f8dba5345aae01081f12a9010a31747970652e676f6f676c65617069732e636f6d2f7072"
        "6f746f636f6c2e54726967676572536d617274436f6e747261637412740a1541a8cb67b350acf0c3b683833eba9ede29e08f660e12"
        "1541a614f803b6fd780986a42c78ec9c7f77e6ded13c2244a9059cbb00000000000000000000000000beab987e834b8f45bdb382ef"
        "773c81d7a47d630000000000000000000000000000000000000000000000000000000004c4b400709690d7dba5349001808ece1c");
    const QByteArray usdt2Sig = hex(
        "a55e12d45d94cd8499f6117be848b18c2ffd34a627ae32c91ecd25239720a969158c38d9fe56309f1dbfed72a80dd967936b314220"
        "8550e058306a25980e753a00");
    const QByteArray usdt2Txid = hex("b12aa295201cb867d05418c030b407ddadf9ecd1bd0926ef41ab2f473b7b2a9d");

    QJsonObject json(const char *text) { return QJsonDocument::fromJson(text).object(); }
    QJsonObject dataFile(const QString &name) {
        QFile f(QString(BISCUIT_TEST_DATA_DIR) + "/tron/" + name);
        return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
    }
    // TFhZsgAZrgxKLEawGe7baCGaSuc6hndMsK, the account of the recorded history.
    const QByteArray recorded = hex("413edb85e1956686c5664852f63b62025817455bfb");

    Account abandonAccount() {
        return std::move(*Account::fromSeed(*bip39::mnemonicToSeed(abandonAbout)));
    }

    Transaction sampleTransfer(const QByteArray &owner) {
        Transaction tx;
        tx.type = ContractType::Transfer;
        tx.owner = owner;
        tx.to = hex("414cb9c601b9439183cedc5c35eebf77aba19260f0");
        tx.amount = 1500000;
        tx.setReferenceBlock(hex("000000000549bd9ea67ef19d56e75295a54ece7efd866e95f2fc78331f1f6a93"));
        tx.timestamp = 1796830825117;
        tx.expiration = tx.timestamp + 60000;
        return tx;
    }
}

class TestTron : public QObject
{
    Q_OBJECT

private slots:
    void addresses() {
        const QByteArray contract = hex("41a614f803b6fd780986a42c78ec9c7f77e6ded13c");
        QCOMPARE(addressText(contract), QString("TR7NHqjeKQxGTCi8q8ZY4pL8otSzgjLj6t"));
        QCOMPARE(*parseAddress("TR7NHqjeKQxGTCi8q8ZY4pL8otSzgjLj6t"), contract);
        QCOMPARE(*parseAddress("  TR7NHqjeKQxGTCi8q8ZY4pL8otSzgjLj6t\n"), contract);
        QCOMPARE(usdt().contract, contract);
        QVERIFY(tokenByContract(contract) && tokenByContract(contract)->symbol == "USDT");
        QVERIFY(!tokenByContract(hex("414cb9c601b9439183cedc5c35eebf77aba19260f0")));
        QString error;
        QVERIFY(!parseAddress("TR7NHqjeKQxGTCi8q8ZY4pL8otSzgjLj6u", &error));   // one letter off
        QVERIFY(error.contains("checksum"));
        QVERIFY(!parseAddress("0xa614f803b6fd780986a42c78ec9c7f77e6ded13c", &error));
        QVERIFY(error.contains("Ethereum"));
        QVERIFY(!parseAddress("TR7NHqjeKQxGTCi8q8ZY4pL8otSzgjLj6", &error));
        QVERIFY(!parseAddress("1BvBMSEYstWetqTFn5Au4m4GFg7xJaNVN2"));
        QVERIFY(!parseAddress(""));
        // Only mainnet addresses (0x41) are written.
        QVERIFY(addressText(hex("a0a614f803b6fd780986a42c78ec9c7f77e6ded13c")).isEmpty());
        QVERIFY(addressText(contract.left(20)).isEmpty());
    }

    void account() {
        // Same key as Ethereum at m/44'/195'/0'/0/i: the address is 0x41 and
        // the Ethereum address of that key.
        const Account account = abandonAccount();
        const auto eth = eth::Account::fromSeed(*bip39::mnemonicToSeed(abandonAbout), coinType);
        for (quint32 i = 0; i < 3; ++i) {
            QCOMPARE(account.address(i), QByteArray(1, '\x41') + eth->address(i));
            const QByteArray key = account.privateKey(i);
            QCOMPARE(addressFromPrivateKey(key), account.address(i));
        }
        QVERIFY(account.address(0) != account.address(1));
        // Not the Ethereum account of the seed (m/44'/60').
        const auto ethereum = eth::Account::fromSeed(*bip39::mnemonicToSeed(abandonAbout));
        QVERIFY(account.address(0).mid(1) != ethereum->address(0));
        const QString text = addressText(account.address(0));
        QVERIFY(text.startsWith('T') && text.size() == 34);
        qInfo() << "abandon … about, m/44'/195'/0'/0/0:" << text;
    }

    void realTrxTransfer() {
        const auto tx = decodeRaw(trxRaw);
        QVERIFY(tx);
        QCOMPARE(tx->type, ContractType::Transfer);
        QCOMPARE(tx->owner, hex("4107e8e046bcfe4098541b8a34ce2f9fd3fc708e63"));
        QCOMPARE(tx->to, hex("414cb9c601b9439183cedc5c35eebf77aba19260f0"));
        QCOMPARE(tx->amount, qint64(1500000));
        QCOMPARE(tx->refBlockBytes, hex("bd86"));
        QCOMPARE(tx->refBlockHash, hex("b79f248a1324529a"));
        QCOMPARE(tx->expiration, qint64(1796830884000));
        QCOMPARE(tx->timestamp, qint64(1796830825117));
        QCOMPARE(tx->feeLimit, qint64(0));
        QCOMPARE(tx->rawData(), trxRaw);   // written back byte for byte
        QCOMPARE(tx->txid(), trxTxid);
        QCOMPARE(*recoverSigner(trxTxid, trxSig), tx->owner);
        // The same, signed, as broadcasthex takes it.
        QCOMPARE(trxRaw.size(), 133);   // length 133 = varint 85 01
        const QByteArray signedTx = hex("0a8501") + trxRaw + hex("1241") + trxSig;
        const auto read = decode(signedTx);
        QVERIFY(read);
        QCOMPARE(read->from, tx->owner);
        QCOMPARE(read->txid, trxTxid);
    }

    void realUsdtTransfers() {
        for (const auto &[raw, txid] : {std::pair{usdtRaw, usdtTxid}, std::pair{usdt2Raw, usdt2Txid}}) {
            const auto tx = decodeRaw(raw);
            QVERIFY(tx);
            QCOMPARE(tx->type, ContractType::TriggerSmartContract);
            QCOMPARE(tx->to, usdt().contract);
            QCOMPARE(tx->amount, qint64(0));
            QCOMPARE(tx->rawData(), raw);
            QCOMPARE(tx->txid(), txid);
        }
        // v = 0: the sender itself.
        QCOMPARE(*recoverSigner(usdt2Txid, usdt2Sig), hex("41a8cb67b350acf0c3b683833eba9ede29e08f660e"));
        // v = 28: the sender is a 2-of-2 multisig account (TFhZsg…); this is
        // one of its two keys, TSopKbu5snQMnB3e1o33ohA9Mj88GEyQ2F.
        QCOMPARE(addressText(*recoverSigner(usdtTxid, usdtSig)), QString("TSopKbu5snQMnB3e1o33ohA9Mj88GEyQ2F"));
        const auto tx = decodeRaw(usdtRaw);
        QCOMPARE(addressText(tx->owner), QString("TFhZsgAZrgxKLEawGe7baCGaSuc6hndMsK"));
        QCOMPARE(tx->owner, hex("413edb85e1956686c5664852f63b62025817455bfb"));
        QCOMPARE(tx->feeLimit, qint64(150000000));
        QCOMPARE(tx->expiration, qint64(1796907723000));
        const auto transfer = decodeTrc20Transfer(tx->data);
        QVERIFY(transfer);
        QCOMPARE(transfer->first, hex("415ac49258ba95b9fe4e1b14100102918b7e4f3f99"));
        QVERIFY(transfer->second == u128(0x06db22d8));
        QCOMPARE(eth::formatAmount(transfer->second, usdt().decimals), QString("115.0246"));
        QCOMPARE(trc20TransferData(transfer->first, transfer->second), tx->data);
        QCOMPARE(decodeRaw(usdt2Raw)->feeLimit, qint64(60000000));
        // A wrong signature names someone else, never the sender.
        QByteArray bad = usdtSig;
        bad[10] = char(bad.at(10) ^ 1);
        const auto other = recoverSigner(usdtTxid, bad);
        QVERIFY(!other || addressText(*other) != "TSopKbu5snQMnB3e1o33ohA9Mj88GEyQ2F");
        QVERIFY(!recoverSigner(usdtTxid, usdtSig.left(64)));
        QByteArray badV = usdtSig;
        badV[64] = 5;
        QVERIFY(!recoverSigner(usdtTxid, badV));
    }

    void referenceBlock() {
        Transaction tx;
        tx.setReferenceBlock(hex("000000000549bd9ea67ef19d56e75295a54ece7efd866e95f2fc78331f1f6a93"));
        QCOMPARE(tx.refBlockBytes, hex("bd9e"));        // block 88718750 = 0x0549bd9e
        QCOMPARE(tx.refBlockHash, hex("a67ef19d56e75295"));
    }

    void signTransfer() {
        const Account account = abandonAccount();
        const QByteArray key = account.privateKey(0);
        const Transaction tx = sampleTransfer(account.address(0));
        const auto signedTx = sign(tx, key);
        QVERIFY(signedTx);
        QCOMPARE(*sign(tx, key), *signedTx);   // RFC 6979: the same every time
        const auto read = decode(*signedTx);
        QVERIFY(read);
        QVERIFY(read->tx == tx);
        QCOMPARE(read->from, account.address(0));
        QCOMPARE(read->txid, tx.txid());
        const int v = quint8(signedTx->at(signedTx->size() - 1));
        QVERIFY(v == 27 || v == 28);   // as TronWeb
    }

    void signTokenTransfer() {
        const Account account = abandonAccount();
        Transaction tx = sampleTransfer(account.address(0));
        tx.type = ContractType::TriggerSmartContract;
        tx.to = usdt().contract;
        tx.amount = 0;
        tx.data = trc20TransferData(hex("415ac49258ba95b9fe4e1b14100102918b7e4f3f99"), 25000000);
        tx.feeLimit = 50000000;
        const auto signedTx = sign(tx, account.privateKey(0));
        QVERIFY(signedTx);
        const auto read = decode(*signedTx);
        QVERIFY(read && read->tx == tx);
        QCOMPARE(read->from, account.address(0));
        const auto transfer = decodeTrc20Transfer(read->tx.data);
        QCOMPARE(transfer->first, hex("415ac49258ba95b9fe4e1b14100102918b7e4f3f99"));
        QVERIFY(transfer->second == 25000000);
    }

    void signRefuses() {
        const Account account = abandonAccount();
        const Transaction tx = sampleTransfer(account.address(0));
        QString error;
        QVERIFY(!sign(tx, account.privateKey(1), &error));   // not the sender's key
        QVERIFY(error.contains("sender"));
        Transaction noBlock = tx;
        noBlock.refBlockHash.clear();
        QVERIFY(!sign(noBlock, account.privateKey(0)));
        Transaction zero = tx;
        zero.amount = 0;
        QVERIFY(!sign(zero, account.privateKey(0)));
        Transaction badTo = tx;
        badTo.to = badTo.to.mid(1);
        QVERIFY(!sign(badTo, account.privateKey(0)));
        Transaction noFeeLimit = tx;
        noFeeLimit.type = ContractType::TriggerSmartContract;
        noFeeLimit.to = usdt().contract;
        noFeeLimit.amount = 0;
        noFeeLimit.data = trc20TransferData(tx.owner, 1);
        QVERIFY(!sign(noFeeLimit, account.privateKey(0)));   // fee_limit 0 would burn nothing and fail
    }

    void decodeRefuses() {
        QVERIFY(!decodeRaw({}));
        QVERIFY(!decodeRaw(trxRaw.left(trxRaw.size() - 1)));    // truncated
        QVERIFY(!decodeRaw(trxRaw + hex("5000")));               // an extra field
        QVERIFY(!decodeRaw(trxRaw + hex("2001")));               // ref_block_num: not ours
        QVERIFY(!decodeRaw(hex("4000") + trxRaw));               // expiration 0 written: not canonical
        QByteArray stake = trxRaw;                                // another contract type (54: staking)
        stake.replace(hex("5a6708011263"), hex("5a6708361263"));
        QString error;
        QVERIFY(!decodeRaw(stake, &error));
        QVERIFY(error.contains("transfer"));
        QVERIFY(!decode(trxRaw));                                 // not signed
        QVERIFY(!decode(hex("0a8501") + trxRaw));                // no signature
        QVERIFY(!decode(hex("0a8501") + trxRaw + hex("1240") + trxSig.left(64)));   // a short one
    }

    // ------------------------------------------------------------ API replies

    void block() {
        const auto b = parseBlock(json(R"({"blockID": "000000000549bd9ea67ef19d56e75295a54ece7efd866e95f2fc78331f1f6a93",
            "block_header": {"raw_data": {"number": 88718750, "timestamp": 1796830842000}}})"));
        QVERIFY(b);
        QCOMPARE(b->number, quint64(88718750));
        QCOMPARE(b->timestamp, qint64(1796830842000));
        Transaction tx;
        tx.setReferenceBlock(b->id);
        QCOMPARE(tx.refBlockBytes, hex("bd9e"));
        // Block 0 has no number field; its id must start with it.
        // As both nodes answer (2026-12-10): no number, no timestamp.
        const auto genesis = parseBlock(json(R"({"blockID": "00000000000000001ebf88508a03865c71d452e25f4d51194196a1d22b6653dc",
            "block_header": {"raw_data": {"txTrieRoot": "8ef446bf3f395af929c218014f6101ec86576c5f61b2ae3236bf3a2ab5e2fecd",
            "parentHash": "e58f33f9baf9305dc6f82b9f1934ea8f0ade2defb951258d50167028c780351f"}}})"));
        QVERIFY(genesis && genesis->number == 0);
        QCOMPARE(QString::fromLatin1(genesis->id.toHex()), mainnetGenesisBlockId);
        QVERIFY(!parseBlock(json(R"({"blockID": "000000000549bd9fa67ef19d56e75295a54ece7efd866e95f2fc78331f1f6a93",
            "block_header": {"raw_data": {"number": 88718750, "timestamp": 1796830842000}}})")));   // id of another block
        QVERIFY(!parseBlock(json(R"({"blockID": "000000000549bd9ea67ef19d56e75295a54ece7efd866e95f2fc78331f1f6a93",
            "block_header": {"raw_data": {"number": 88718750}}})")));
        QVERIFY(!parseBlock(json(R"({"Error": "x"})")));
    }

    void chainParameters() {
        const auto p = parseChainParameters(json(R"({"chainParameter": [{"key": "getMaintenanceTimeInterval", "value": 21600000},
            {"key": "getCreateAccountFee", "value": 100000}, {"key": "getTransactionFee", "value": 1000},
            {"key": "getCreateNewAccountFeeInSystemContract", "value": 1000000}, {"key": "getEnergyFee", "value": 100}]})"));
        QVERIFY(p);
        QCOMPARE(p->energyFee, qint64(100));
        QCOMPARE(p->bandwidthFee, qint64(1000));
        QCOMPARE(p->newAccountFee, qint64(1000000));
        QCOMPARE(p->newAccountBandwidthFee, qint64(100000));
        QVERIFY(!parseChainParameters(json(R"({"chainParameter": [{"key": "getEnergyFee", "value": 100}]})")));
        // A node pricing energy at 1 TRX a unit is not believed.
        QVERIFY(!parseChainParameters(json(R"({"chainParameter": [{"key": "getCreateAccountFee", "value": 100000},
            {"key": "getTransactionFee", "value": 1000}, {"key": "getCreateNewAccountFeeInSystemContract", "value": 1000000},
            {"key": "getEnergyFee", "value": 1000000}]})")));
    }

    void accounts() {
        const auto unused = parseAccount({});
        QVERIFY(unused && !unused->exists && unused->balance == 0 && unused->controlledBy(hex("41aa")));
        const auto plain = parseAccount(json(R"({"address": "TFhZsgAZrgxKLEawGe7baCGaSuc6hndMsK", "balance": 488294116,
            "owner_permission": {"permission_name": "owner", "threshold": 1,
            "keys": [{"address": "TFhZsgAZrgxKLEawGe7baCGaSuc6hndMsK", "weight": 1}]}})"));
        QVERIFY(plain && plain->exists);
        QCOMPARE(plain->balance, qint64(488294116));
        QVERIFY(plain->controlledBy(recorded));
        // The recorded account is really a 2-of-2: its address alone cannot sign.
        const auto multisig = parseAccount(json(R"({"address": "TFhZsgAZrgxKLEawGe7baCGaSuc6hndMsK", "balance": 488294116,
            "owner_permission": {"permission_name": "owner", "threshold": 2, "keys": [
            {"address": "TSd5NXWP3AkUJyv8cZFqvqUYZdCHaz3v4M", "weight": 1},
            {"address": "TSopKbu5snQMnB3e1o33ohA9Mj88GEyQ2F", "weight": 1}]}})"));
        QVERIFY(multisig && !multisig->controlledBy(recorded));
        QVERIFY(!multisig->controlledBy(*parseAddress("TSopKbu5snQMnB3e1o33ohA9Mj88GEyQ2F")));   // weight 1 < 2
        // The "abandon … about" account, handed to another key in 2018: its
        // seed no longer controls it (a shared-seed scam looks like this).
        const auto taken = parseAccount(json(R"({"account_name": "CryptoChain_TESTS", "address": "TUEZSdKsoDHQMeZwihtdoBiN46zxhGWYdH",
            "owner_permission": {"permission_name": "lol", "threshold": 1, "keys": [{"address": "TUmdykWXNWHbRk3V4wFGKGHKMdh6jHzijm", "weight": 1}]}})"));
        QVERIFY(taken && taken->exists && taken->balance == 0);
        QVERIFY(!taken->controlledBy(abandonAccount().address(0)));
        QVERIFY(!parseAccount(json(R"({"address": "TFhZsgAZrgxKLEawGe7baCGaSuc6hndMsK", "balance": -1})")));
    }

    void resources() {
        const auto r = parseResources(json(R"({"freeNetUsed": 317, "freeNetLimit": 600, "TotalNetLimit": 43200000000,
            "EnergyUsed": 460597, "EnergyLimit": 661534, "TotalEnergyLimit": 180000000000})"));
        QVERIFY(r);
        QCOMPARE(r->freeBandwidth, qint64(283));
        QCOMPARE(r->stakedBandwidth, qint64(0));
        QCOMPARE(r->energy, qint64(200937));
        const auto none = parseResources(json(R"({"freeNetLimit": 600})"));
        QVERIFY(none && none->freeBandwidth == 600 && none->energy == 0);
    }

    void constantCalls() {
        const auto balance = parseConstantResult(json(R"({"constant_result": ["0000000000000000000000000000000000000000000000000000000150f13970"],
            "result": {"result": true}, "energy_used": 4062, "energy_penalty": 3127})"));
        QVERIFY(balance);
        QVERIFY(*eth::parseUint256(balance->result) == u128(0x150f13970));
        QCOMPARE(eth::formatAmount(*eth::parseUint256(balance->result), 6), QString("5652.953456"));
        const auto transfer = parseConstantResult(json(R"({"constant_result": ["0000000000000000000000000000000000000000000000000000000000000000"],
            "result": {"result": true}, "energy_used": 130285, "energy_penalty": 100635})"));
        QCOMPARE(transfer->energyUsed, qint64(130285));
        QVERIFY(!parseConstantResult(json(R"({"result": {"code": "CONTRACT_VALIDATE_ERROR", "message": "6572726f72"}})")));
    }

    void fees() {
        const ChainParameters p{100, 1000, 1000000, 100000};
        // TRX: free bandwidth covers a ~270-byte send; without it, 1000 sun a byte.
        // The recorded TRX send burned 267000 sun: 267 bytes with its signature and result.
        QCOMPARE(bandwidthOf(*decodeRaw(trxRaw)), qint64(267));
        // The USDT send burned 412000 sun for 412 bytes: it came from the 2-of-2
        // account, with a second 67-byte signature. With one, as Biscuit signs: 345.
        QCOMPARE(bandwidthOf(*decodeRaw(usdtRaw)) + 67, qint64(412));
        QCOMPARE(trxTransferFee(267, true, {600, 0, 0}, p), qint64(0));
        QCOMPARE(trxTransferFee(267, true, {100, 0, 0}, p), qint64(267000));   // the recorded 0.267 TRX
        // A new address: 1 TRX, and 0.1 TRX unless staked bandwidth pays.
        QCOMPARE(trxTransferFee(267, false, {600, 0, 0}, p), qint64(1100000));
        QCOMPARE(trxTransferFee(267, false, {600, 1000, 0}, p), qint64(1000000));
        // USDT: 130285 energy at 100 sun = 13.0285 TRX, and the bandwidth.
        QCOMPARE(tokenTransferFee(345, 130285, {600, 0, 0}, p), qint64(13028500));
        QCOMPARE(tokenTransferFee(345, 130285, {0, 0, 0}, p), qint64(13028500 + 345000));
        QCOMPARE(tokenTransferFee(345, 130285, {600, 0, 200000}, p), qint64(0));   // staked energy covers it
        QCOMPARE(tokenTransferFee(345, 130285, {600, 0, 100000}, p), qint64(3028500));
        QCOMPARE(feeLimitFor(130285, p), qint64(19542750));
        QCOMPARE(feeLimitFor(1000, p), qint64(1000000));          // at least 1 TRX
        QCOMPARE(feeLimitFor(10000000, p), maximumFeeLimit);      // at most 100 TRX
    }

    void broadcasts() {
        const QByteArray txid = hex("fda850ab0b225256c777c02dc9cc5f52511606cede81dd2b7388ff3cae4b6e34");
        QVERIFY(parseBroadcast(json(R"({"result": true, "txid": "fda850ab0b225256c777c02dc9cc5f52511606cede81dd2b7388ff3cae4b6e34"})"), txid).accepted);
        QVERIFY(!parseBroadcast(json(R"({"result": true, "txid": "00a850ab0b225256c777c02dc9cc5f52511606cede81dd2b7388ff3cae4b6e34"})"), txid).accepted);
        QVERIFY(parseBroadcast(json(R"({"code": "DUP_TRANSACTION_ERROR", "message": "647570"})"), txid).accepted);
        const auto refused = parseBroadcast(json(R"({"code": "CONTRACT_VALIDATE_ERROR",
            "message": "436f6e74726163742076616c6964617465206572726f72203a2056616c6964617465205472616e73666572436f6e7472616374206572726f722c2062616c616e6365206973206e6f742073756666696369656e742e"})"), txid);
        QVERIFY(!refused.accepted);
        QVERIFY(refused.error.contains("balance is not sufficient"));
        QVERIFY(parseBroadcast(json(R"({"Error": "class com.google.protobuf.InvalidProtocolBufferException : truncated"})"), txid)
                .error.contains("InvalidProtocolBuffer"));
    }

    void transactionInfo() {
        const QByteArray usdtId = usdtTxid;
        const auto info = parseTransactionInfo(json(R"({"id": "9e9b57dcbd5a3e7873bc6f0b6ca5317e98f8822ac364a3c45925418738373cfe",
            "fee": 1412000, "blockNumber": 88718728, "blockTimeStamp": 1796830776000,
            "receipt": {"energy_usage": 130285, "energy_usage_total": 130285, "net_fee": 412000, "result": "SUCCESS"}})"), usdtId);
        QVERIFY(info && info->found && !info->failed);
        QCOMPARE(info->fee, qint64(1412000));
        QCOMPARE(info->block, quint64(88718728));
        QCOMPARE(info->time.toMSecsSinceEpoch(), qint64(1796830776000));
        const auto trx = parseTransactionInfo(json(R"({"id": "fda850ab0b225256c777c02dc9cc5f52511606cede81dd2b7388ff3cae4b6e34",
            "fee": 267000, "blockNumber": 88718750, "blockTimeStamp": 1796830842000, "contractResult": [""], "receipt": {"net_fee": 267000}})"), trxTxid);
        QVERIFY(trx && trx->found && !trx->failed);   // no receipt result: a plain transfer
        const auto outOfEnergy = parseTransactionInfo(json(R"({"id": "9e9b57dcbd5a3e7873bc6f0b6ca5317e98f8822ac364a3c45925418738373cfe",
            "fee": 15000000, "blockNumber": 88718728, "blockTimeStamp": 1796830776000, "result": "FAILED",
            "receipt": {"energy_fee": 15000000, "result": "OUT_OF_ENERGY"}})"), usdtId);
        QVERIFY(outOfEnergy && outOfEnergy->failed);
        const auto pending = parseTransactionInfo({}, usdtId);
        QVERIFY(pending && !pending->found);
        QVERIFY(!parseTransactionInfo(json(R"({"id": "aa", "blockNumber": 1, "blockTimeStamp": 1})"), usdtId));   // another transaction
    }

    void history() {
        // The account's page: delegations (left out) and one USDT send (its fee kept).
        const auto page = parseTransactions(dataFile("transactions.json"), recorded);
        QVERIFY(page);
        QVERIFY(page->transfers.isEmpty());
        QCOMPARE(page->fees.size(), 1);
        QCOMPARE(page->fees.value(hex("0e7f6cffc17ffbef4f64fef6e67432dc05e5a4b27be7e719ff47fa95280dcc1b")), qint64(1412000));
        QVERIFY(page->next.startsWith("https://api.trongrid.io/v1/accounts/TFhZsg"));
        // A TRX transfer, as TronGrid lists it (the 1.5 TRX one of the block).
        const QJsonObject trx = json(R"({"success": true, "data": [{"txID": "fda850ab0b225256c777c02dc9cc5f52511606cede81dd2b7388ff3cae4b6e34",
            "blockNumber": 88718750, "block_timestamp": 1796830842000, "ret": [{"contractRet": "SUCCESS", "fee": 267000}],
            "raw_data": {"contract": [{"type": "TransferContract", "parameter": {"value": {"amount": 1500000,
            "owner_address": "4107e8e046bcfe4098541b8a34ce2f9fd3fc708e63", "to_address": "414cb9c601b9439183cedc5c35eebf77aba19260f0"}}}]}}]})");
        const auto sent = parseTransactions(trx, hex("4107e8e046bcfe4098541b8a34ce2f9fd3fc708e63"));
        QCOMPARE(sent->transfers.size(), 1);
        const HistoryEntry &out = sent->transfers.first();
        QVERIFY(!out.incoming && out.amount == 1500000 && out.fee == 267000 && !out.failed);
        QCOMPARE(out.asset, QString("TRX"));
        QCOMPARE(out.counterparty, hex("414cb9c601b9439183cedc5c35eebf77aba19260f0"));
        QCOMPARE(out.block, quint64(88718750));
        const auto received = parseTransactions(trx, hex("414cb9c601b9439183cedc5c35eebf77aba19260f0"));
        QVERIFY(received->transfers.first().incoming && received->transfers.first().fee == 0);
        QVERIFY(parseTransactions(trx, recorded)->transfers.isEmpty());   // not ours
        QVERIFY(!parseTransactions(json(R"({"success": false, "error": "rate limit"})"), recorded));

        const auto tokens = parseTokenTransfers(dataFile("trc20.json"), recorded);
        QVERIFY(tokens);
        QCOMPARE(tokens->size(), 3);
        QVERIFY(!tokens->at(0).incoming && tokens->at(0).amount == 116225400);
        QCOMPARE(addressText(tokens->at(0).counterparty), QString("TQcnBdS9Rco3AryyfjsAaGY11NDFm7aYWR"));
        QVERIFY(tokens->at(1).incoming && tokens->at(1).amount == 535000000);
        QCOMPARE(tokens->at(1).asset, QString("USDT"));
        QCOMPARE(tokens->at(1).time.toMSecsSinceEpoch(), qint64(1796831169000));
        // Another token sent to us (spam): left out.
        const auto spam = parseTokenTransfers(json(R"({"success": true, "data": [{"transaction_id": "0e7f6cffc17ffbef4f64fef6e67432dc05e5a4b27be7e719ff47fa95280dcc1b",
            "token_info": {"symbol": "USDT", "address": "TXLAQ63Xg1NAzckPwKHvzw7CSEmLMEqcdj", "decimals": 6},
            "block_timestamp": 1796831250000, "from": "TQcnBdS9Rco3AryyfjsAaGY11NDFm7aYWR", "to": "TFhZsgAZrgxKLEawGe7baCGaSuc6hndMsK",
            "type": "Transfer", "value": "1000000"}]})"), recorded);
        QVERIFY(spam && spam->isEmpty());
    }

    // The tabs: USDT on Ethereum, Arbitrum and Tron, held by the coin of each.
    void tabAssets() {
        using namespace biscuit::coins;
        QStringList usdt;
        for (const AssetInfo *a : assetsOfTab("USDT")) usdt << a->id;
        QCOMPARE(usdt, (QStringList{"USDT", "USDT.ARB", "USDT.TRX"}));
        QStringList usdc;
        for (const AssetInfo *a : assetsOfTab("USDC")) usdc << a->id;
        QCOMPARE(usdc, (QStringList{"USDC", "USDC.ARB"}));   // no USDC on Tron
        const AssetInfo *trc20 = assetInfo(tronUsdtId);
        QVERIFY(trc20);
        QCOMPARE(trc20->coin, &tronCoin());
        QCOMPARE(trc20->symbol, QString("USDT"));
        QCOMPARE(trc20->network, QString("Tron"));
        QCOMPARE(trc20->decimals, 6);
        QCOMPARE(assetInfo("USDT.ARB")->coin, &ethereum());
        QCOMPARE(assetInfo("ETH")->coin, &ethereum());
        QVERIFY(!assetInfo("TRX"));   // the coin itself, not an asset of the tabs
        QVERIFY(!assetInfo("SOL"));
        QCOMPARE(assetDisplayName("USDT"), QString("USDT"));
        QCOMPARE(assetDisplayName("USDT.ARB"), QString("USDT (Arbitrum)"));
        QCOMPARE(assetDisplayName(tronUsdtId), QString("USDT (Tron)"));
        QVERIFY(tronCoin().tron && !tronCoin().ethereum && !tronCoin().solana);
        QCOMPARE(tronCoin().ticker, QString("TRX"));
        QCOMPARE(tronCoin().bip44CoinType, quint32(coinType));
    }
};

QTEST_MAIN(TestTron)
#include "test_tron.moc"
