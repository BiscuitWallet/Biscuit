// SPDX-License-Identifier: BSD-3-Clause
// SPDX-FileCopyrightText: The Biscuit developers

#ifndef BISCUIT_COINRECEIVESWITCHER_H
#define BISCUIT_COINRECEIVESWITCHER_H

#include <QPointer>
#include <QWidget>

class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QStackedWidget;
class Wallet;

namespace biscuit::coins {

class CoinPicker;
class CoinWallet;
class CoinVault;
struct CoinParams;

// Receive tab of the unified wallet: coin buttons on top of Feather's
// Monero receive page and one page per Bitcoin-like coin.
class CoinReceiveSwitcher : public QWidget
{
    Q_OBJECT

public:
    CoinReceiveSwitcher(Wallet *wallet, QWidget *moneroPage, QWidget *parent = nullptr);

private:
    QWidget *coinPage(const CoinParams &params);
    // The tab of an Ethereum asset ("ETH", "USDT", "USDC"): its networks,
    // each with an accountPage.
    QWidget *assetPage(const QString &symbol);
    // One of Ethereum's assets ("ETH", "USDT.ARB"…) or Solana ("SOL"): one
    // address, whatever the asset. `withBar`: the wallet buttons above it
    // (Solana; an Ethereum asset has them in its tab, above the networks).
    QWidget *accountPage(const CoinParams &params, const QString &asset, bool withBar);
    void refresh();
    void refreshAccounts();
    CoinWallet *coin(const CoinParams &params) const;

    QPointer<CoinVault> m_vault;
    CoinPicker *m_coin;
    QStackedWidget *m_pages;

    struct CoinWidgets {
        const CoinParams *params = nullptr;
        QStackedWidget *state = nullptr;   // 0 = not added or locked, 1 = address
        QLabel *setupText = nullptr;
        QPushButton *setupButton = nullptr;
        QLineEdit *address = nullptr;
        QLabel *qr = nullptr;
        QCheckBox *keep = nullptr;
        QLabel *hint = nullptr;
    };
    QList<CoinWidgets> m_coinWidgets;

    struct EthWidgets {
        const CoinParams *params = nullptr;   // Ethereum, Solana or Tron
        QString asset;                     // "ETH", "USDT", "USDC.ARB", "SOL"…: one page each
        QStackedWidget *state = nullptr;   // 0 = not added or locked, 1 = address
        QLabel *setupText = nullptr;
        QPushButton *setupButton = nullptr;
        QLineEdit *address = nullptr;
        QLabel *qr = nullptr;
    };
    QList<EthWidgets> m_eth;
};

}

#endif // BISCUIT_COINRECEIVESWITCHER_H
