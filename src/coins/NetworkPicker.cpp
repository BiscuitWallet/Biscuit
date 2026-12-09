// SPDX-License-Identifier: BSD-3-Clause
// SPDX-FileCopyrightText: The Biscuit developers

#include "NetworkPicker.h"

#include <QButtonGroup>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPushButton>

#include "CoinSetupDialog.h"
#include "CoinVault.h"

namespace biscuit::coins {

NetworkPicker::NetworkPicker(CoinVault *vault, QWidget *parent)
    : QWidget(parent)
    , m_vault(vault)
    , m_layout(new QHBoxLayout(this))
    , m_group(new QButtonGroup(this))
{
    m_layout->setContentsMargins(0, 0, 0, 0);
    m_layout->setSpacing(6);
    for (auto signal : {&CoinVault::unlocked, &CoinVault::locked, &CoinVault::walletsChanged}) {
        connect(m_vault, signal, this, &NetworkPicker::rebuild);
    }
    rebuild();
}

void NetworkPicker::setSymbol(const QString &symbol) {
    if (symbol == m_symbol) {
        return;
    }
    m_symbol = symbol;
    rebuild();
}

QString NetworkPicker::currentAsset() const {
    if (!m_vault || !m_vault->isUnlocked()) {
        return {};
    }
    const QStringList shown = m_vault->enabledAssets(m_symbol);
    const QString chosen = m_chosen.value(m_symbol);
    return shown.contains(chosen) ? chosen : shown.value(0);
}

void NetworkPicker::setCurrentAsset(const QString &assetId) {
    if (!m_vault || !m_vault->enabledAssets(m_symbol).contains(assetId) || assetId == currentAsset()) {
        return;
    }
    m_chosen.insert(m_symbol, assetId);
    rebuild();   // emits the change
}

void NetworkPicker::selectByBalance() {
    if (!m_vault || !m_vault->isUnlocked()) {
        return;
    }
    QString best;
    eth::u128 most = 0;
    for (const QString &id : m_vault->enabledAssets(m_symbol)) {
        const eth::Asset *asset = eth::findAsset(id);
        const EthWallet *wallet = m_vault->evmWallet(id);
        const eth::u128 amount = asset && wallet ? wallet->balance(asset->symbol) : 0;
        if (amount > most) {
            most = amount;
            best = id;
        }
    }
    if (!best.isEmpty()) {
        setCurrentAsset(best);
    }
}

void NetworkPicker::rebuild() {
    for (QAbstractButton *b : m_group->buttons()) {
        m_group->removeButton(b);
    }
    // deleteLater: the clicked button may be the one emitting this change.
    while (QLayoutItem *item = m_layout->takeAt(0)) {
        if (QWidget *w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }
    const QStringList shown = m_vault && m_vault->isUnlocked() ? m_vault->enabledAssets(m_symbol) : QStringList();
    const QString current = currentAsset();
    // Also when it changed by itself: a network removed, another symbol, locked.
    if (current != m_emitted) {
        m_emitted = current;
        emit currentAssetChanged(current);
    }
    setVisible(!shown.isEmpty());
    if (shown.isEmpty()) {
        return;
    }

    m_layout->addWidget(new QLabel("Network:", this));
    for (const QString &id : shown) {
        const eth::Asset *asset = eth::findAsset(id);
        auto *button = new QPushButton(asset->network->name, this);
        button->setCheckable(true);
        button->setChecked(id == current);
        button->setAutoDefault(false);
        button->setToolTip(QString("%1 on the %2 network").arg(asset->symbol, asset->network->name));
        m_group->addButton(button);
        m_layout->addWidget(button);
        connect(button, &QPushButton::clicked, this, [this, id] { setCurrentAsset(id); });
        // ETH on Ethereum is the Ethereum wallet itself: removed with it.
        if (id == coins::ethereum().ticker) {
            continue;
        }
        button->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(button, &QWidget::customContextMenuRequested, this, [this, button, id](const QPoint &pos) {
            QMenu menu(this);
            menu.addAction(QString("Remove %1 from Biscuit…").arg(eth::assetName(id)),
                           [this, id] { confirmRemoveAssets(m_vault, {id}, this); });
            menu.exec(button->mapToGlobal(pos));
        });
    }

    // The networks not shown yet, one click away (said in full before adding).
    QList<const eth::Asset *> missing;
    for (const eth::Asset *asset : eth::assetsOfSymbol(m_symbol)) {
        if (!shown.contains(asset->id)) missing << asset;
    }
    if (!missing.isEmpty()) {
        auto *add = new QPushButton("Add network", this);
        add->setAutoDefault(false);
        auto *menu = new QMenu(add);
        for (const eth::Asset *asset : missing) {
            const QString id = asset->id;
            menu->addAction(QString("%1 on %2…").arg(asset->symbol, asset->network->name), this, [this, id] {
                if (addAssetToWallet(m_vault, id, window())) setCurrentAsset(id);
            });
        }
        add->setMenu(menu);
        m_layout->addSpacing(12);
        m_layout->addWidget(add);
    }
    m_layout->addStretch();
}

}
