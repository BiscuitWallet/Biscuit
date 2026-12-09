// SPDX-License-Identifier: BSD-3-Clause
// SPDX-FileCopyrightText: The Biscuit developers

#ifndef BISCUIT_NETWORKPICKER_H
#define BISCUIT_NETWORKPICKER_H

#include <QHash>
#include <QPointer>
#include <QWidget>

class QButtonGroup;
class QHBoxLayout;

namespace biscuit::coins {

class CoinVault;

// Inside the tab of an Ethereum asset ("ETH", "USDT", "USDC"): its networks
// as buttons, [Ethereum] [Arbitrum], the one in use checked, and "Add
// network" for those not shown yet. Right-click a network to remove it.
// Hidden while locked or when the asset is not in the wallet.
class NetworkPicker : public QWidget
{
    Q_OBJECT

public:
    NetworkPicker(CoinVault *vault, QWidget *parent = nullptr);

    void setSymbol(const QString &symbol);
    QString symbol() const { return m_symbol; }
    // The asset on the chosen network ("USDT.ARB"), empty if none is shown.
    QString currentAsset() const;
    // Chooses a network, if the asset is shown on it.
    void setCurrentAsset(const QString &assetId);
    // Chooses the network where the selected wallet holds the most of the
    // asset (Send: where the money is); the current one if none holds any.
    void selectByBalance();

signals:
    void currentAssetChanged(const QString &assetId);

private:
    void rebuild();

    QPointer<CoinVault> m_vault;
    QHBoxLayout *m_layout;
    QButtonGroup *m_group;
    QString m_symbol;
    QHash<QString, QString> m_chosen;   // symbol -> asset id last chosen
    QString m_emitted;                  // currentAsset() as last announced
};

}

#endif // BISCUIT_NETWORKPICKER_H
