// SPDX-License-Identifier: BSD-3-Clause
// SPDX-FileCopyrightText: The Biscuit developers

#include "AddressCheck.h"

namespace biscuit::coins {

namespace {
    // Ethereum: hex, the case is only a checksum. Bech32 (bc1…, ltc1…): one
    // case. Base58 (T…, 1…, Solana): the case matters.
    QString normalized(const QString &address) {
        const QString a = address.trimmed();
        if (a.startsWith("0x", Qt::CaseInsensitive)) {
            return a.toLower();
        }
        const QString lower = a.toLower();
        if (lower.startsWith("bc1") || lower.startsWith("ltc1") || lower.startsWith("tb1")) {
            return lower;
        }
        return a;
    }

    // The characters every address of its kind starts with, which say
    // nothing: "0x", "bc1q", "ltc1q", or the version character of base58.
    int typeLength(const QString &a) {
        if (a.startsWith("0x")) {
            return 2;
        }
        const int one = int(a.indexOf('1'));
        if ((a.startsWith("bc1") || a.startsWith("ltc1") || a.startsWith("tb1")) && one > 0) {
            return one + 2;   // the separator and the witness version ("q", "p")
        }
        return 1;
    }

    // Enough to be deliberate: random addresses share that much once in
    // billions of pairs, made-up ones always do.
    constexpr int minimumStart = 3;
    constexpr int minimumEnd = 3;
    constexpr int minimumBoth = 7;
}

std::optional<KnownAddress> lookAlike(const QString &address, const QList<KnownAddress> &known) {
    const QString a = normalized(address);
    if (a.size() < 20) {
        return std::nullopt;
    }
    const int type = typeLength(a);
    std::optional<KnownAddress> best;
    int bestScore = 0;
    for (const KnownAddress &k : known) {
        const QString b = normalized(k.address);
        if (b == a || b.size() != a.size() || typeLength(b) != type || a.left(type) != b.left(type)) {
            continue;
        }
        int start = 0;
        while (type + start < a.size() && a.at(type + start) == b.at(type + start)) ++start;
        int end = 0;
        while (end < a.size() - type - start && a.at(a.size() - 1 - end) == b.at(b.size() - 1 - end)) ++end;
        if (start >= minimumStart && end >= minimumEnd && start + end >= minimumBoth && start + end > bestScore) {
            best = k;
            bestScore = start + end;
        }
    }
    return best;
}

std::optional<KnownAddress> findKnown(const QString &address, const QList<KnownAddress> &known) {
    const QString a = normalized(address);
    for (const KnownAddress &k : known) {
        if (!a.isEmpty() && normalized(k.address) == a) return k;
    }
    return std::nullopt;
}

QString groupedAddress(const QString &address, const QString &other) {
    const QString a = address.trimmed();
    const QString b = other.trimmed();
    // Ethereum: compared whatever the case, shown as typed.
    const bool hex = a.startsWith("0x", Qt::CaseInsensitive);
    QStringList groups;
    for (int i = 0; i < a.size(); i += 4) {
        const QString group = a.mid(i, 4);
        const QString theirs = b.mid(i, 4);
        const bool same = hex ? group.compare(theirs, Qt::CaseInsensitive) == 0 : group == theirs;
        const QString text = group.toHtmlEscaped();
        groups << (b.isEmpty() || same ? text : QString("<b>%1</b>").arg(text));
    }
    return groups.join(' ');
}

}
