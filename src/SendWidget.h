// SPDX-License-Identifier: BSD-3-Clause
// SPDX-FileCopyrightText: The Monero Project

#ifndef FEATHER_SENDWIDGET_H
#define FEATHER_SENDWIDGET_H

#include <QWidget>

#include "coins/core/AddressCheck.h"

class QComboBox;
class QLabel;
namespace biscuit::coins { class CoinPicker; class CoinSendController; class NetworkPicker; struct CoinParams; }

class Wallet;

namespace Ui {
    class SendWidget;
}

class SendWidget : public QWidget
{
Q_OBJECT

public:
    explicit SendWidget(Wallet *wallet, QWidget *parent = nullptr);
    void fill(const QString &address, const QString &description, double amount = 0, bool overrideDescription = true);
    void fill(double amount);
    void clearFields();
    void showCoin(int coinIndex);   // 0 Monero, 1 Bitcoin, 2 Litecoin
    void payToMany();
    ~SendWidget() override;

public slots:
    void skinChanged();
    void scanClicked();
    void sendClicked();
    void clearClicked();
    void aliasClicked();
    void btnMaxClicked();
    void amountEdited(const QString &text);
    void addressEdited();
    void currencyComboChanged(int index);
    void fillAddress(const QString &address);
    void updateConversionLabel();
    void onOpenAliasResolved(const QString &openAlias, const QString &address, bool dnssecValid);
    void onPreferredFiatCurrencyChanged();
    void setWebsocketEnabled(bool enabled);

    void setManualFeeSelectionEnabled(bool enabled);
    void setSubtractFeeFromAmountEnabled(bool enabled);

    void disableSendButton();
    void enableSendButton();

    void disallowSending();

private slots:
    void onDataFromQR(const QString &data);

private:
    void setupComboBox();
    // Biscuit: Bitcoin/Litecoin destinations are detected from the address.
    void updateCoinMode();
    void updateCoinFeeLabel();
    void updateAddressCheck();
    void fillFromPaymentLink(const QString &data);

    biscuit::coins::CoinSendController *m_coinSend = nullptr;
    const biscuit::coins::CoinParams *m_coin = nullptr;   // nullptr = Monero
    biscuit::coins::CoinPicker *m_coinPicker = nullptr;
    QList<QWidget *> m_walletBars;                        // Bitcoin, Litecoin, Ethereum
    QWidget *m_xmrBalanceRow = nullptr;
    QLabel *m_xmrBalance = nullptr;
    void updateXmrBalance();
    QLabel *m_coinHint = nullptr;
    QString m_detectedAddress;   // the address that last picked the tab
    QLabel *m_addressCheck = nullptr;   // known address, or a look-alike of one
    biscuit::coins::KnownAddress m_lookAlike;   // set while the address imitates a known one
    QWidget *m_coinSelectionRow = nullptr;
    QLabel *m_coinSelection = nullptr;
    QLabel *m_coinUnit = nullptr;
    QString m_asset;                                      // Ethereum: "ETH", "USDT", "USDC.ARB"… (tab + network)
    QString m_assetTab;                                   // Ethereum: the tab, "ETH", "USDT", "USDC"
    biscuit::coins::NetworkPicker *m_networkPicker = nullptr;
    QLabel *m_coinFeeTitle = nullptr;
    QComboBox *m_coinFee = nullptr;
    QLabel *m_coinFeeRate = nullptr;
    double amountDouble();
    bool keyImageSync(bool sendAll, quint64 amount);

    quint64 amount();
    double conversionAmount();

    QScopedPointer<Ui::SendWidget> ui;
    Wallet *m_wallet;
    bool m_disallowSending = false;
};

#endif // FEATHER_SENDWIDGET_H
