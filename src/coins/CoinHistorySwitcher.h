// SPDX-License-Identifier: BSD-3-Clause
// SPDX-FileCopyrightText: The Biscuit developers

#ifndef BISCUIT_COINHISTORYSWITCHER_H
#define BISCUIT_COINHISTORYSWITCHER_H

#include <tuple>

#include <QHash>
#include <QPointer>
#include <QWidget>

class QStackedWidget;
class QTreeWidget;
class Wallet;

namespace biscuit::coins {

class CoinPicker;
class CoinWalletBar;

class CoinVault;
struct CoinParams;

// History tab of the unified wallet: every coin in one list by default, or a
// single coin (the Monero page is Feather's history widget).
class CoinHistorySwitcher : public QWidget
{
    Q_OBJECT

public:
    CoinHistorySwitcher(Wallet *wallet, QWidget *moneroPage, QWidget *parent = nullptr);

private:
    QTreeWidget *makeTree(bool withCoinColumn);
    void refresh();
    void fillCoinTree(QTreeWidget *tree, const CoinParams &params);
    void fillEthereumTrees();
    void fillSolanaTree();
    void fillTronTrees();

    QPointer<Wallet> m_wallet;
    QPointer<CoinVault> m_vault;
    CoinPicker *m_filter;
    QStackedWidget *m_pages;
    QTreeWidget *m_all;
    QHash<QString, QTreeWidget *> m_coinTrees;   // "BTC", "LTC", "DOGE"
    QHash<QString, QTreeWidget *> m_ethTrees;   // "ETH", "USDT", "USDC": every network
    QTreeWidget *m_sol;
    QTreeWidget *m_trx;
    // The rows of the wallets in a token's tab ("USDT": Ethereum's, Tron's):
    // shown for the coins whose network is added.
    QList<std::tuple<QString, const CoinParams *, CoinWalletBar *>> m_tabBars;
};

}

#endif // BISCUIT_COINHISTORYSWITCHER_H
