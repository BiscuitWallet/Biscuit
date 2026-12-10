// SPDX-License-Identifier: BSD-3-Clause
// SPDX-FileCopyrightText: The Biscuit developers

#include "CoinReceiveSwitcher.h"

#include <algorithm>

#include <QCheckBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QVBoxLayout>

#include "CoinAddressesDialog.h"
#include "CoinPicker.h"
#include "CoinWalletBar.h"
#include "CoinSetupDialog.h"
#include "CoinVault.h"
#include "CoinWallet.h"
#include "NetworkPicker.h"
#include "qrcode/QrCode.h"
#include "utils/Icons.h"
#include "utils/Utils.h"

namespace biscuit::coins {

CoinReceiveSwitcher::CoinReceiveSwitcher(Wallet *wallet, QWidget *moneroPage, QWidget *parent)
    : QWidget(parent)
    , m_vault(CoinVault::forWallet(wallet))
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);

    m_coin = new CoinPicker(this);
    addWalletCoins(m_coin, true);
    layout->addWidget(m_coin);

    m_pages = new QStackedWidget(this);
    m_pages->addWidget(moneroPage);
    for (const CoinParams *params : electrumCoins()) {
        m_pages->addWidget(coinPage(*params));
    }
    for (const QString &symbol : eth::assetSymbols()) {
        m_pages->addWidget(assetPage(symbol));   // same order as the tabs
    }
    m_pages->addWidget(accountPage(solana(), solana().ticker, true));
    m_pages->addWidget(accountPage(tronCoin(), tronCoin().ticker, true));
    layout->addWidget(m_pages);

    connect(m_coin, &CoinPicker::currentIndexChanged, m_pages, &QStackedWidget::setCurrentIndex);
    showWalletCoins(m_coin, m_vault, true);
    for (auto signal : {&CoinVault::unlocked, &CoinVault::locked, &CoinVault::walletsChanged, &CoinVault::walletUpdated}) {
        connect(m_vault, signal, this, &CoinReceiveSwitcher::refresh);
    }
    refresh();
}

QWidget *CoinReceiveSwitcher::coinPage(const CoinParams &params) {
    CoinWidgets w;
    w.params = &params;
    w.state = new QStackedWidget(this);

    // Not in this wallet (or locked): one button, the same flow as from Send.
    auto *setup = new QWidget(w.state);
    auto *setupLayout = new QVBoxLayout(setup);
    w.setupText = new QLabel(setup);
    w.setupText->setWordWrap(true);
    setupLayout->addWidget(w.setupText);
    auto *buttons = new QHBoxLayout;
    w.setupButton = new QPushButton(setup);
    buttons->addWidget(w.setupButton);
    buttons->addStretch();
    setupLayout->addLayout(buttons);
    setupLayout->addStretch();
    connect(w.setupButton, &QPushButton::clicked, this, [this, p = &params] { addCoinToWallet(m_vault, *p, this); });
    w.state->addWidget(setup);

    // Address page, same layout as the other receive screens.
    auto *page = new QWidget(w.state);
    auto *pageLayout = new QHBoxLayout(page);
    pageLayout->setSpacing(12);
    auto *form = new QFormLayout;
    form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
    auto *addressRow = new QHBoxLayout;
    w.address = new QLineEdit(page);
    w.address->setReadOnly(true);
    auto *copy = new QPushButton("Copy", page);
    addressRow->addWidget(w.address);
    addressRow->addWidget(copy);
    form->addRow("Address", addressRow);
    auto *actions = new QHBoxLayout;
    auto *fresh = new QPushButton("New address", page);
    fresh->setToolTip("Show another address of this wallet, never used yet. "
                      "Earlier addresses keep working.");
    auto *all = new QPushButton("All addresses…", page);
    actions->addWidget(fresh);
    actions->addWidget(all);
    actions->addStretch();
    form->addRow(QString(), actions);
    w.keep = new QCheckBox("Keep this address after payments", page);
    form->addRow(QString(), w.keep);
    w.hint = new QLabel(page);
    w.hint->setWordWrap(true);
    w.hint->setStyleSheet("color: gray;");
    w.hint->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    form->addRow(QString(), w.hint);
    pageLayout->addLayout(form, 1);
    w.qr = new QLabel(page);
    w.qr->setFixedSize(180, 180);
    w.qr->setAlignment(Qt::AlignCenter);
    pageLayout->addWidget(w.qr, 0, Qt::AlignTop);
    connect(copy, &QPushButton::clicked, this, [address = w.address] { Utils::copyToClipboard(address->text()); });
    const CoinParams *p = &params;
    connect(fresh, &QPushButton::clicked, this, [this, p] {
        CoinWallet *c = coin(*p);
        if (c && !c->newReceiveAddress()) {
            Utils::showError(this, "No new address",
                             "The last 20 addresses shown have not received anything yet. Use one of them, "
                             "or wait for a payment: if this wallet were restored from its seed, payments "
                             "to addresses further on would not be found.");
        }
    });
    connect(all, &QPushButton::clicked, this, [this, p] {
        if (CoinWallet *c = coin(*p)) {
            CoinAddressesDialog(c, m_vault->selectedName(*p), this).exec();
        }
    });
    connect(w.keep, &QCheckBox::toggled, this, [this, p](bool keep) {
        if (CoinWallet *c = coin(*p)) c->setKeepReceiveAddress(keep);
    });

    // Wallet buttons ([Main] [Litecoin 2] [+ Add]) above the address.
    auto *withBar = new QWidget(w.state);
    auto *withBarLayout = new QVBoxLayout(withBar);
    withBarLayout->setContentsMargins(0, 0, 0, 0);
    withBarLayout->setSpacing(16);
    withBarLayout->addWidget(new CoinWalletBar(m_vault, params, withBar));
    withBarLayout->addWidget(page);
    withBarLayout->addStretch(1);   // everything at the top
    w.state->addWidget(withBar);

    m_coinWidgets.append(w);
    return w.state;
}

QWidget *CoinReceiveSwitcher::assetPage(const QString &symbol) {
    // The wallet buttons and the balance on all networks, then the network,
    // then the address and what to know about that network.
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(16);
    // One wallet row per coin that holds it (Ethereum; Tron for USDT), the
    // one of the network shown: its wallet buttons pick the address below.
    QList<QPair<const CoinParams *, CoinWalletBar *>> bars;
    for (const AssetInfo *asset : assetsOfTab(symbol)) {
        if (std::any_of(bars.begin(), bars.end(), [asset](const auto &b) { return b.first == asset->coin; })) {
            continue;
        }
        auto *bar = new CoinWalletBar(m_vault, *asset->coin, page);
        bar->setAssetGroup(symbol);
        layout->addWidget(bar);
        bars.append({asset->coin, bar});
    }
    auto *network = new NetworkPicker(m_vault, page);
    network->setSymbol(symbol);
    layout->addWidget(network);
    auto *networks = new QStackedWidget(page);
    QStringList ids;
    for (const AssetInfo *asset : assetsOfTab(symbol)) {
        networks->addWidget(accountPage(*asset->coin, asset->id, false));
        ids << asset->id;
    }
    // Locked: the first page, which asks for the password.
    auto show = [networks, ids, bars](const QString &id) {
        networks->setCurrentIndex(qMax(0, int(ids.indexOf(id))));
        const AssetInfo *asset = assetInfo(id);
        const CoinParams *coin = asset ? asset->coin : bars.first().first;
        for (const auto &[params, bar] : bars) bar->setActive(params == coin);
    };
    connect(network, &NetworkPicker::currentAssetChanged, networks, show);
    show(network->currentAsset());
    layout->addWidget(networks);
    layout->addStretch(1);   // everything at the top
    return page;
}

QWidget *CoinReceiveSwitcher::accountPage(const CoinParams &params, const QString &asset, bool withBar) {
    EthWidgets w;
    w.params = &params;
    w.asset = asset;
    w.state = new QStackedWidget(this);

    // Locked: the password (it is not added, or it would not be shown).
    auto *setup = new QWidget(w.state);
    auto *setupLayout = new QVBoxLayout(setup);
    w.setupText = new QLabel(setup);
    w.setupText->setWordWrap(true);
    setupLayout->addWidget(w.setupText);
    auto *buttons = new QHBoxLayout;
    w.setupButton = new QPushButton(setup);
    buttons->addWidget(w.setupButton);
    buttons->addStretch();
    setupLayout->addLayout(buttons);
    setupLayout->addStretch();
    connect(w.setupButton, &QPushButton::clicked, this, [this, &params] { addCoinToWallet(m_vault, params, this); });
    w.state->addWidget(setup);

    // One address for ETH and its tokens, like the other receive pages.
    auto *page = new QWidget(w.state);
    auto *pageLayout = new QHBoxLayout(page);
    pageLayout->setSpacing(12);
    auto *form = new QFormLayout;
    form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
    auto *addressRow = new QHBoxLayout;
    w.address = new QLineEdit(page);
    w.address->setReadOnly(true);
    auto *copy = new QPushButton("Copy", page);
    addressRow->addWidget(w.address);
    addressRow->addWidget(copy);
    form->addRow("Address", addressRow);
    const eth::Asset *info = eth::findAsset(asset);
    const bool arbitrum = info && info->network == &eth::arbitrumOne();
    const QString symbol = info ? info->symbol : asset;
    QString hintText;
    if (params.tron && asset == tronUsdtId) {
        hintText = "Receive USDT on the Tron network only (TRC-20): when withdrawing from an exchange, choose TRC-20. "
                   "Receiving costs nothing; sending it later burns about 7 TRX (13 if the recipient has no USDT yet), paid from this same address.";
    } else if (params.tron) {
        hintText = "Receive TRX on the Tron network. The same address also receives USDT on Tron (TRC-20). "
                   "TRX pays the network fees of USDT on Tron.";
    } else if (params.solana) {
        hintText = QString("Receive SOL on the Solana network. The first payment to a new address must be at least %1 SOL "
                           "(Solana's minimum for an address that is not empty).").arg(sol::formatAmount(sol::rentExemptMinimum));
    } else if (asset == "ETH") {
        hintText = "Receive ETH on the Ethereum network. The same address also receives USDT and USDC (ERC-20).";
    } else if (!arbitrum) {
        hintText = QString("Receive %1 on the Ethereum network only (ERC-20): when withdrawing from an exchange, choose "
                           "ERC-20. Sending it later costs a small network fee in ETH, paid from this same address.").arg(symbol);
    } else if (symbol == "ETH") {
        hintText = "Receive ETH on the Arbitrum One network: when withdrawing from an exchange, choose that network. "
                   "It pays the network fees of USDT and USDC on Arbitrum. ETH sent on Ethereum shows in your "
                   "Ethereum balance instead.";
    } else {
        hintText = QString("Receive %1 on the Arbitrum One network only: when withdrawing from an exchange, choose that "
                           "network. Sending it later costs a fraction of a cent in ETH on Arbitrum, paid from this "
                           "same address.").arg(symbol);
    }
    auto *hint = new QLabel(hintText, page);
    hint->setWordWrap(true);
    hint->setStyleSheet("color: gray;");
    hint->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    form->addRow(QString(), hint);
    pageLayout->addLayout(form, 1);
    w.qr = new QLabel(page);
    w.qr->setFixedSize(180, 180);
    w.qr->setAlignment(Qt::AlignCenter);
    pageLayout->addWidget(w.qr, 0, Qt::AlignTop);
    QLineEdit *address = w.address;
    connect(copy, &QPushButton::clicked, this, [address] { Utils::copyToClipboard(address->text()); });

    if (!withBar) {
        // In an asset's tab, under its wallet buttons and networks.
        page->setParent(w.state);
        w.state->addWidget(page);
        m_eth.append(w);
        return w.state;
    }
    // Wallet buttons ([Main] [Solana 2] [Add wallet]) and the balance.
    auto *barPage = new QWidget(w.state);
    auto *barLayout = new QVBoxLayout(barPage);
    barLayout->setContentsMargins(0, 0, 0, 0);
    barLayout->setSpacing(16);
    auto *bar = new CoinWalletBar(m_vault, params, barPage);
    bar->setAsset(asset);
    barLayout->addWidget(bar);
    barLayout->addWidget(page);
    barLayout->addStretch(1);   // everything at the top
    w.state->addWidget(barPage);

    m_eth.append(w);
    return w.state;
}

void CoinReceiveSwitcher::refreshAccounts() {
    const bool unlocked = m_vault->isUnlocked();
    const EthWallet *eth = unlocked ? m_vault->ethereum() : nullptr;
    const SolWallet *sol = unlocked ? m_vault->solana() : nullptr;
    const TronWallet *trx = unlocked ? m_vault->tronWallet() : nullptr;
    for (EthWidgets &w : m_eth) {
        const QString address = w.params->solana ? (sol ? sol->addressText() : QString())
                                : w.params->tron ? (trx ? trx->addressText() : QString())
                                                 : (eth ? eth->addressText() : QString());
        w.state->setCurrentIndex(address.isEmpty() ? 0 : 1);
        if (address.isEmpty()) {
            const bool locked = m_vault->coinState(*w.params) == CoinVault::CoinState::Locked;
            w.setupText->setText(locked ? QString("Enter the password of this wallet to open %1.").arg(w.params->name)
                                        : QString("%1 is not in this wallet.").arg(w.params->name));
            w.setupButton->setText(locked ? QString("Unlock…") : QString("Add %1…").arg(w.params->name));
            continue;
        }
        if (w.address->text() == address) {
            continue;
        }
        w.address->setText(address);
        w.address->setCursorPosition(0);
        const QrCode qr(address, QrCode::Version::AUTO, QrCode::ErrorCorrectionLevel::MEDIUM);
        if (qr.isValid()) {
            w.qr->setPixmap(qr.toPixmap(1).scaled(w.qr->size(), Qt::KeepAspectRatio));
        }
    }
}

CoinWallet *CoinReceiveSwitcher::coin(const CoinParams &params) const {
    return m_vault->isUnlocked() ? m_vault->wallet(params) : nullptr;
}

void CoinReceiveSwitcher::refresh() {
    refreshAccounts();
    for (CoinWidgets &w : m_coinWidgets) {
        CoinWallet *coin = this->coin(*w.params);
        w.state->setCurrentIndex(coin ? 1 : 0);
        if (!coin) {
            const bool locked = m_vault->coinState(*w.params) == CoinVault::CoinState::Locked;
            const QString name = w.params->name;
            w.setupText->setText(locked ? QString("Enter the password of this wallet to open %1.").arg(name)
                                        : QString("%1 is not in this wallet. Monero works without it: add %1 only "
                                                  "if you want to receive and send it here.").arg(name));
            w.setupButton->setText(locked ? QString("Unlock…") : QString("Add %1…").arg(name));
            continue;
        }
        const bool keep = coin->keepsReceiveAddress();
        {
            const QSignalBlocker blocker(w.keep);
            w.keep->setChecked(keep);
        }
        w.hint->setText(keep
            ? "This address stays the same. Anyone who knows it can look it up on the blockchain "
              "and see every payment it receives."
            : "Once this address receives a payment, a new one is shown, so that people who pay you "
              "cannot see your other payments. Earlier addresses keep working: see All addresses.");
        const QString address = coin->receiveAddress();
        if (w.address->text() == address) {
            continue;
        }
        w.address->setText(address);
        w.address->setCursorPosition(0);
        // Uppercase bech32 makes a smaller QR code; wallets accept both cases.
        const QrCode qr(address.toUpper(), QrCode::Version::AUTO, QrCode::ErrorCorrectionLevel::MEDIUM);
        if (qr.isValid()) {
            w.qr->setPixmap(qr.toPixmap(1).scaled(w.qr->size(), Qt::KeepAspectRatio));
        }
    }
}

}
