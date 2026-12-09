// SPDX-License-Identifier: BSD-3-Clause
// SPDX-FileCopyrightText: The Biscuit developers

#ifndef BISCUIT_ADDRESSCHECK_H
#define BISCUIT_ADDRESSCHECK_H

#include <optional>

#include <QList>
#include <QString>

namespace biscuit::coins {

// Address poisoning: a scammer makes an address with the same first and last
// characters as one the user paid, sends a tiny amount from it, and waits for
// it to be copied from the history instead of the real one. People check the
// ends of an address, rarely the middle: this compares them for the user.

// An address the user trusts: a contact, or one paid before.
struct KnownAddress {
    QString address;
    QString label;   // "your contact \"Alice\"", "an address you paid on 2026-11-03"
};

// The known address that `address` imitates: the same first and last
// characters (after "0x", "bc1q", "T"…) but not the same address. Ethereum
// addresses are compared whatever their case.
std::optional<KnownAddress> lookAlike(const QString &address, const QList<KnownAddress> &known);
// `address` itself among the known ones.
std::optional<KnownAddress> findKnown(const QString &address, const QList<KnownAddress> &known);

// "0x12ab 34cd 56ef …": groups of 4, easier to compare by eye. With `other`,
// the groups that differ from it are wrapped in <b></b> (HTML, escaped).
QString groupedAddress(const QString &address, const QString &other = {});

}

#endif // BISCUIT_ADDRESSCHECK_H
