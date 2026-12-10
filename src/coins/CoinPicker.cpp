// SPDX-License-Identifier: BSD-3-Clause
// SPDX-FileCopyrightText: The Biscuit developers

#include "CoinPicker.h"

#include <QHBoxLayout>
#include <QMenu>
#include <QPointer>
#include <QStyleOptionTabBarBase>
#include <QStylePainter>
#include <QTabBar>
#include <QToolButton>

#include "CoinSetupDialog.h"
#include "CoinVault.h"
#include "CoinWalletBar.h"
#include "utils/Icons.h"
#include "widgets/PixelIcons.h"

namespace biscuit::coins {

namespace {
    // With scroll arrows, Qt gives a tab bar a fixed minimum width (two arrows
    // and 75 px), even when its tabs need less: one short tab (Monero alone,
    // in Windows' smaller font) then sat in a wider bar, far from the +.
    class CoinTabBar : public QTabBar {
    public:
        using QTabBar::QTabBar;
        QSize minimumSizeHint() const override {
            QSize size = QTabBar::minimumSizeHint();
            size.setWidth(qMin(size.width(), sizeHint().width()));
            return size;
        }
    };
}

CoinPicker::CoinPicker(QWidget *parent)
    : QWidget(parent)
    , m_tabs(new CoinTabBar(this))
    , m_add(new QToolButton(this))
{
    m_tabs->setDrawBase(false);
    m_tabs->setExpanding(false);
    // Every coin in sight when there is room; in a narrow window, scroll
    // arrows, so that a long list of coins never keeps the window wide.
    m_tabs->setUsesScrollButtons(true);
    m_tabs->setElideMode(Qt::ElideNone);
    m_tabs->setIconSize(QSize(16, 16));
    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addStretch();
    layout->addWidget(m_tabs);
    m_add->setText("+");
    m_add->setAutoRaise(true);
    m_add->setToolTip("Add a coin to this wallet");
    m_add->hide();
    layout->addWidget(m_add);
    layout->addStretch();
    connect(m_tabs, &QTabBar::currentChanged, this, &CoinPicker::currentIndexChanged);
    connect(m_add, &QToolButton::clicked, this, &CoinPicker::addRequested);
    m_tabs->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_tabs, &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        const int index = m_tabs->tabAt(pos);
        if (index >= 0) emit menuRequested(index, m_tabs->mapToGlobal(pos));
    });
}

void CoinPicker::setCoinVisible(int index, bool visible) {
    if (m_tabs->isTabVisible(index) == visible) {
        return;
    }
    m_tabs->setTabVisible(index, visible);
    // A coin added later: the bar grows to show it (it kept its old width).
    m_tabs->updateGeometry();
    m_tabs->adjustSize();
    update();   // the base line follows the tabs
}

bool CoinPicker::isCoinVisible(int index) const {
    return m_tabs->isTabVisible(index);
}

int CoinPicker::visibleCount() const {
    int count = 0;
    for (int i = 0; i < m_tabs->count(); ++i) {
        if (m_tabs->isTabVisible(i)) ++count;
    }
    return count;
}

void CoinPicker::setAddVisible(bool visible) {
    m_add->setVisible(visible);
}

void CoinPicker::addCoin(const QIcon &icon, const QString &name, const QString &ticker) {
    m_tabs->setTabData(m_tabs->addTab(icon, name), ticker);
}

QString CoinPicker::ticker(int index) const {
    return m_tabs->tabData(index).toString();
}

int CoinPicker::indexOf(const QString &ticker) const {
    for (int i = 0; i < m_tabs->count(); ++i) {
        if (this->ticker(i) == ticker) return i;
    }
    return -1;
}

int CoinPicker::count() const {
    return m_tabs->count();
}

int CoinPicker::currentIndex() const {
    return m_tabs->currentIndex();
}

void CoinPicker::setCurrentIndex(int index) {
    m_tabs->setCurrentIndex(index);
}

void CoinPicker::paintEvent(QPaintEvent *event) {
    Q_UNUSED(event)
    // The tab bar only spans the coins: draw its base line across the whole
    // width, where the selected tab overlaps it (the tabs paint on top).
    // Colours from the tab bar itself: it always follows the current light or
    // dark palette, while this container could keep the previous one.
    QStyleOptionTabBarBase base;
    base.initFrom(m_tabs);
    base.shape = m_tabs->shape();
    const int overlap = style()->pixelMetric(QStyle::PM_TabBarBaseOverlap, nullptr, m_tabs);
    base.rect = QRect(0, m_tabs->geometry().bottom() - overlap + 1, width(), overlap);
    base.tabBarRect = m_tabs->geometry();
    // Scrolled out of sight, the selected tab leaves no gap in the line.
    base.selectedTabRect = m_tabs->tabRect(m_tabs->currentIndex()).translated(m_tabs->pos()).intersected(m_tabs->geometry());
    QStylePainter(this).drawPrimitive(QStyle::PE_FrameTabBarBase, base);
}

void addWalletCoins(CoinPicker *picker, bool accounts, bool tokens) {
    picker->addCoin(PixelIcons::icon("monero"), "Monero", "XMR");
    picker->addCoin(icons()->icon("bitcoin.png"), "Bitcoin", bitcoin().ticker);
    picker->addCoin(icons()->icon("litecoin.png"), "Litecoin", litecoin().ticker);
    picker->addCoin(icons()->icon("dogecoin.png"), "Dogecoin", dogecoin().ticker);
    if (accounts) {
        // The tokens get their own tabs: they are what people send. One tab
        // per asset, its networks inside (NetworkPicker): "Ethereum" holds
        // ETH on every network, "USDT" USDT on every network.
        picker->addCoin(PixelIcons::icon("ethereum"), "Ethereum", coins::ethereum().ticker);
        for (const QString &symbol : eth::assetSymbols()) {
            if (tokens && symbol != coins::ethereum().ticker) {
                picker->addCoin(ethereumAssetIcon(symbol), symbol, symbol);
            }
        }
        picker->addCoin(PixelIcons::icon("solana"), "Solana", coins::solana().ticker);
        picker->addCoin(PixelIcons::icon("tron"), "Tron", coins::tronCoin().ticker);
    }
}

QIcon ethereumAssetIcon(const QString &assetId) {
    if (assetId == tronCoin().ticker) {
        return PixelIcons::icon("tron");
    }
    const AssetInfo *asset = assetInfo(assetId);
    const QString symbol = asset ? asset->symbol : assetId;
    return PixelIcons::icon(symbol == "USDT" ? "tether" : symbol == "USDC" ? "usdc" : "ethereum");
}

QStringList addableTabs() {
    QStringList list;
    for (const CoinParams *params : walletCoins()) list << params->ticker;
    for (const QString &symbol : eth::assetSymbols()) {
        if (!list.contains(symbol)) list << symbol;
    }
    return list;
}

QStringList addableTickers() {
    QStringList list;
    for (const CoinParams *params : walletCoins()) list << params->ticker;
    for (const AssetInfo &asset : tabAssets()) {
        if (asset.id != coins::ethereum().ticker) list << asset.id;
    }
    return list;
}

void showWalletCoins(CoinPicker *picker, CoinVault *vault, bool addButton) {
    const QPointer<CoinVault> guard(vault);
    auto update = [picker, guard, addButton] {
        if (!guard) {
            return;
        }
        const int monero = picker->indexOf("XMR");
        const int all = picker->indexOf("*");
        bool missing = false;
        int coins = 0;
        for (int i = 0; i < picker->count(); ++i) {
            const QString ticker = picker->ticker(i);
            if (!coinOfTicker(ticker)) {
                coins += i == monero;
                continue;
            }
            // While locked, which coins the wallet holds is not known: shown.
            const bool held = guard->tabState(ticker) != CoinVault::CoinState::NotAdded;
            missing = missing || !held;
            coins += held;
            if (!held && picker->currentIndex() == i) {
                picker->setCurrentIndex(monero);
            }
            picker->setCoinVisible(i, held);
        }
        if (all >= 0) {
            // "All coins" only means something with two coins or more.
            if (coins < 2 && picker->currentIndex() == all) {
                picker->setCurrentIndex(monero);
            }
            picker->setCoinVisible(all, coins >= 2);
        }
        // Any coin or token not added, even one without a page in this tab.
        // A token on one network only: its other networks are added in its tab.
        for (const QString &ticker : addableTabs()) {
            missing = missing || guard->tabState(ticker) == CoinVault::CoinState::NotAdded;
        }
        picker->setAddVisible(addButton && missing);
        picker->setVisible(addButton || coins > 1);
    };
    for (auto signal : {&CoinVault::unlocked, &CoinVault::locked, &CoinVault::walletsChanged}) {
        QObject::connect(vault, signal, picker, update);
    }
    update();

    // Right click on a coin: all its wallets at once. On a token: it leaves
    // every network, the wallets stay. Not Monero, not "All coins".
    QObject::connect(picker, &CoinPicker::menuRequested, picker, [picker, guard](int index, const QPoint &pos) {
        const QString ticker = picker->ticker(index);
        if (!guard || !guard->isUnlocked() || guard->tabState(ticker) == CoinVault::CoinState::NotAdded) {
            return;
        }
        QMenu menu(picker);
        const CoinParams *coin = coinOfTicker(ticker);
        if (coin && coin->ticker == ticker) {
            const int count = int(guard->wallets(*coin).size());
            menu.addAction(count > 1 ? QString("Remove all %1 %2 wallets…").arg(count).arg(coin->name)
                                     : QString("Remove %1 from Biscuit…").arg(coin->name),
                           picker, [picker, guard, coin] {
                if (guard) confirmRemoveCoin(guard, *coin, picker->window());
            });
        } else if (eth::assetSymbols().contains(ticker)) {
            menu.addAction(QString("Remove %1 from Biscuit…").arg(ticker), picker, [picker, guard, ticker] {
                if (guard) confirmRemoveAssets(guard, guard->enabledAssets(ticker), picker->window());
            });
        } else {
            return;
        }
        menu.exec(pos);
    });

    if (!addButton) {
        return;
    }
    QObject::connect(picker, &CoinPicker::addRequested, picker, [picker, guard] {
        if (!guard) {
            return;
        }
        // Every coin not added yet, even one this tab has no page for: it is
        // added to the wallet all the same, and shown here if it has a page.
        QMenu menu(picker);
        for (const QString &ticker : addableTabs()) {
            if (guard->tabState(ticker) != CoinVault::CoinState::NotAdded) {
                continue;
            }
            // A token by its name alone: its networks are chosen next.
            const bool token = eth::assetSymbols().contains(ticker) && ticker != coins::ethereum().ticker;
            menu.addAction(QString("Add %1…").arg(token ? ticker : assetLabel(ticker)), picker, [picker, guard, ticker] {
                if (guard && addAssetGroupToWallet(guard, ticker, picker->window())) {
                    const int index = picker->indexOf(ticker);
                    if (index >= 0) picker->setCurrentIndex(index);
                }
            });
        }
        menu.exec(QCursor::pos());
    });
}

}
