// SPDX-License-Identifier: BSD-3-Clause
// SPDX-FileCopyrightText: The Biscuit developers

// Tron addresses, TRX and USDT (TRC-20) transactions, checked against real
// mainnet transactions read from TronGrid on 2026-12-09 (raw data, txID,
// signature and the fields TronGrid decoded), and Tether's contract address.

#include <QtTest>

#include "Bip39.h"
#include "Tron.h"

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
};

QTEST_MAIN(TestTron)
#include "test_tron.moc"
