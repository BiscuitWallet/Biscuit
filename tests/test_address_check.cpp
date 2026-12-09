// SPDX-License-Identifier: BSD-3-Clause
// SPDX-FileCopyrightText: The Biscuit developers

#include <QtTest>

#include "AddressCheck.h"

using namespace biscuit::coins;

class TestAddressCheck : public QObject
{
    Q_OBJECT

private slots:
    // The usual attack: same first 4 and last 4 hex digits, another middle.
    void ethereumLookAlike() {
        const QList<KnownAddress> known{
            {"0x1f9090aaE28b8a3dCeaDf281B0F12828e676c326", "an address you paid on 2026-11-03"},
            {"0xdAC17F958D2ee523a2206206994597C13D831ec7", "your contact \"Tether\""},
        };
        const auto hit = lookAlike("0x1F90a1b2c3d4e5f60718293a4b5c6d7e8f90C326", known);
        QVERIFY(hit);
        QCOMPARE(hit->label, QString("an address you paid on 2026-11-03"));
        // The real one, whatever its case: no warning, and it is known.
        QVERIFY(!lookAlike("0x1f9090aae28b8a3dceadf281b0f12828e676c326", known));
        QVERIFY(findKnown(" 0x1F9090AAE28B8A3DCEADF281B0F12828E676C326 ", known));
        // Unrelated, or only the start in common: nothing to say.
        QVERIFY(!lookAlike("0x52908400098527886E0F7030069857D2E4169EE7", known));
        QVERIFY(!lookAlike("0x1f9090aa00000000000000000000000000000000", known));
        // Start and end alike: too little of it means nothing, 4 + 4 is an attack.
        QVERIFY(!lookAlike("0x1f9a000000000000000000000000000000000326", known));   // 3 + 3
        QVERIFY(lookAlike("0x1f9000000000000000000000000000000000c326", known));    // 4 + 4: the usual attack
        QVERIFY(!findKnown("0x52908400098527886E0F7030069857D2E4169EE7", known));
    }

    // Tron (base58: the case matters) and Bitcoin (bech32: "bc1q" says nothing).
    void otherKinds() {
        const QList<KnownAddress> known{
            {"TR7NHqjeKQxGTCi8q8ZY4pL8otSzgjLj6t", "your contact \"USDT\""},
            {"bc1qar0srrr7xfkvy5l643lydnw9re59gtzzwf5mdq", "your contact \"Bob\""},
        };
        QVERIFY(lookAlike("TR7NHqzzzzzzzzzzzzzzzzzzzzzzzjLj6t", known));
        QVERIFY(!lookAlike("Tr7nhqzzzzzzzzzzzzzzzzzzzzzzzjlj6T", known));   // base58: not the same characters
        QVERIFY(lookAlike("bc1qar0sxxxxxxxxxxxxxxxxxxxxxxxxxxxxwf5mdq", known));
        QVERIFY(lookAlike("BC1QAR0SXXXXXXXXXXXXXXXXXXXXXXXXXXXXWF5MDQ", known));   // bech32: one case
        // All bc1q addresses start alike: that alone is no look-alike.
        QVERIFY(!lookAlike("bc1qxy2kgdygjrsqtzq2n0yrf2493p83kkfjhx0wlh", known));
        // Another kind of address, even with the same ends.
        QVERIFY(!lookAlike("0x7NHqjeKQxGTCi8q8ZY4pL8otSzgjLj6t", known));
    }

    // The closest look-alike wins.
    void closest() {
        const QList<KnownAddress> known{
            {"0xabcd000000000000000000000000000000001234", "first"},
            {"0xabcdef0000000000000000000000000000ff1234", "second"},
        };
        QCOMPARE(lookAlike("0xabcdef1111111111111111111111111111ff1234", known)->label, QString("second"));
    }

    void grouped() {
        QCOMPARE(groupedAddress("0x1f9090aa"), QString("0x1f 9090 aa"));
        QCOMPARE(groupedAddress("0x1F90a1b2c326", "0x1f9090aac326"), QString("0x1F <b>90a1</b> <b>b2c3</b> 26"));
        QCOMPARE(groupedAddress("0x1F90a1b2c326", "0x1f90a1b2c326"), QString("0x1F 90a1 b2c3 26"));
        QCOMPARE(groupedAddress("<b>"), QString("&lt;b&gt;"));
    }
};

QTEST_APPLESS_MAIN(TestAddressCheck)
#include "test_address_check.moc"
