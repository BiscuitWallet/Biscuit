// SPDX-License-Identifier: BSD-3-Clause
// SPDX-FileCopyrightText: The Biscuit developers

#ifndef BISCUIT_ASSETS_H
#define BISCUIT_ASSETS_H

#include <QList>
#include <QString>

#include "CoinParams.h"

namespace biscuit::coins {

// The assets of the account coins as the tabs show them: one tab per
// symbol ("ETH", "USDT", "USDC"), each on its networks. Ethereum's come from
// eth::allAssets() ("USDT", "USDT.ARB"…), held by the Ethereum wallets;
// USDT on Tron ("USDT.TRX") is held by the Tron wallets.
struct AssetInfo {
    QString id;                       // "USDT.ARB"
    QString symbol;                   // "USDT": its unit and price
    QString network;                  // "Ethereum", "Arbitrum", "Tron"
    const CoinParams *coin = nullptr; // whose wallets hold it: ethereum() or tron()
    int decimals = 0;
};

inline const QString tronUsdtId = QStringLiteral("USDT.TRX");

// Every asset of the tabs, in tab then network order.
const QList<AssetInfo> &tabAssets();
const AssetInfo *assetInfo(const QString &id);
// The asset on each of its networks: "USDT" -> USDT, USDT.ARB, USDT.TRX.
QList<const AssetInfo *> assetsOfTab(const QString &symbol);
// "USDT" on Ethereum, "USDT (Arbitrum)", "USDT (Tron)".
QString assetDisplayName(const QString &id);

}

#endif // BISCUIT_ASSETS_H
