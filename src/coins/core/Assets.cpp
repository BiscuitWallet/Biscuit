// SPDX-License-Identifier: BSD-3-Clause
// SPDX-FileCopyrightText: The Biscuit developers

#include "Assets.h"

#include "Eth.h"
#include "Tron.h"

namespace biscuit::coins {

const QList<AssetInfo> &tabAssets() {
    static const QList<AssetInfo> list = [] {
        QList<AssetInfo> assets;
        for (const QString &symbol : eth::assetSymbols()) {
            for (const eth::Asset *a : eth::assetsOfSymbol(symbol)) {
                assets.append({a->id, a->symbol, a->network->name, &ethereum(), a->decimals});
            }
            if (symbol == tron::usdt().symbol) {
                assets.append({tronUsdtId, symbol, tronCoin().name, &tronCoin(), tron::usdt().decimals});
            }
        }
        return assets;
    }();
    return list;
}

const AssetInfo *assetInfo(const QString &id) {
    for (const AssetInfo &a : tabAssets()) {
        if (a.id == id) return &a;
    }
    return nullptr;
}

QList<const AssetInfo *> assetsOfTab(const QString &symbol) {
    QList<const AssetInfo *> list;
    for (const AssetInfo &a : tabAssets()) {
        if (a.symbol == symbol) list << &a;
    }
    return list;
}

QString assetDisplayName(const QString &id) {
    const AssetInfo *a = assetInfo(id);
    if (!a) {
        return id;
    }
    return a->network == ethereum().name ? a->symbol : QString("%1 (%2)").arg(a->symbol, a->network);
}

}
