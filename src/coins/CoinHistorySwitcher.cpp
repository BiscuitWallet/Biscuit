// SPDX-License-Identifier: BSD-3-Clause
// SPDX-FileCopyrightText: The Biscuit developers

#include "CoinHistorySwitcher.h"
#include "utils/Privacy.h"

#include <utility>
#include <vector>

#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QStackedWidget>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "Amount.h"
#include "CoinPicker.h"
#include "CoinSendController.h"
#include "CoinWalletBar.h"
#include "CoinVault.h"
#include "CoinWallet.h"
#include "libwalletqt/TransactionHistory.h"
#include "libwalletqt/Wallet.h"
#include "libwalletqt/WalletManager.h"
#include "utils/Icons.h"
#include "utils/Utils.h"
#include "utils/config.h"
#include "widgets/PixelIcons.h"

namespace biscuit::coins {

namespace {
    enum Column { ColDate = 0, ColCoin, ColWallet, ColAmount, ColStatus, ColTx };
    constexpr int TickerRole = Qt::UserRole;
    constexpr int SortRole = Qt::UserRole + 1;
    constexpr int WalletIdRole = Qt::UserRole + 2;   // Bitcoin/Litecoin rows: which wallet
    constexpr int BumpableRole = Qt::UserRole + 3;   // our unconfirmed payment: can be sped up

    QString explorerUrl(const QString &ticker, const QString &txid) {
        for (const CoinParams *params : electrumCoins()) {
            if (ticker == params->ticker) return explorerTxUrl(*params, txid);
        }
        if (const eth::Asset *asset = eth::findAsset(ticker)) return QString("%1/tx/%2").arg(asset->network->blockscout, txid);
        if (ticker == QLatin1String("SOL")) return QString("%1/tx/%2").arg(sol::explorer, txid);
        if (ticker == tronCoin().ticker || ticker == tronUsdtId) return QString("%1/#/transaction/%2").arg(tron::explorer, txid);
        return QString("https://xmrchain.net/tx/%1").arg(txid);
    }

    QIcon assetIcon(const QString &ticker) {
        if (ticker == QLatin1String("SOL")) return PixelIcons::icon("solana");
        return ethereumAssetIcon(ticker);
    }

    // An incoming row from an address made to look like a known one: the
    // scammer's, waiting to be copied from here (address poisoning).
    void markLookAlike(QTreeWidgetItem *item, const QString &sender, const QList<KnownAddress> &known) {
        const auto k = lookAlike(sender, known);
        if (!k) {
            return;
        }
        for (int c = 0; c < item->columnCount(); ++c) item->setForeground(c, QColor(0xc0, 0x39, 0x2b));
        item->setText(ColStatus, "Look-alike sender");
        item->setToolTip(ColStatus, QString("Sent from %1, which imitates %2 (same start and end, another middle). "
                                            "A scam: never copy this address to pay.").arg(sender, k->label));
    }

    QString statusText(bool pending, bool failed, quint64 confirmations, quint64 required) {
        if (failed) return "Failed";
        if (pending || confirmations == 0) return "Unconfirmed";
        if (confirmations < required) return QString("%1/%2 confirmations").arg(confirmations).arg(required);
        return "Confirmed";
    }

    // Keeps rows in date order, newest first, whatever the display format.
    class DateItem : public QTreeWidgetItem {
    public:
        using QTreeWidgetItem::QTreeWidgetItem;
        bool operator<(const QTreeWidgetItem &other) const override {
            return data(ColDate, SortRole).toLongLong() < other.data(ColDate, SortRole).toLongLong();
        }
    };
}

CoinHistorySwitcher::CoinHistorySwitcher(Wallet *wallet, QWidget *moneroPage, QWidget *parent)
    : QWidget(parent)
    , m_wallet(wallet)
    , m_vault(CoinVault::forWallet(wallet))
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);

    m_filter = new CoinPicker(this);
    m_filter->addCoin(QIcon(), "All coins", "*");
    addWalletCoins(m_filter, true);
    layout->addWidget(m_filter);

    m_all = makeTree(true);
    m_pages = new QStackedWidget(this);
    m_pages->addWidget(m_all);
    m_pages->addWidget(moneroPage);
    for (const CoinParams *params : electrumCoins()) {
        auto *tree = makeTree(false);
        m_coinTrees.insert(params->ticker, tree);
        auto *page = new QWidget(m_pages);
        auto *pageLayout = new QVBoxLayout(page);
        pageLayout->setContentsMargins(0, 0, 0, 0);
        pageLayout->addWidget(new CoinWalletBar(m_vault, *params, page));
        pageLayout->addWidget(tree);
        m_pages->addWidget(page);
    }
    // Ethereum, then its tokens: one page each, same order as the tabs, with
    // every network in it ("USDT (Arbitrum)" in the coin column).
    for (const QString &symbol : eth::assetSymbols()) {
        auto *tree = makeTree(false);
        m_ethTrees.insert(symbol, tree);
        auto *page = new QWidget(m_pages);
        auto *pageLayout = new QVBoxLayout(page);
        pageLayout->setContentsMargins(0, 0, 0, 0);
        QList<const CoinParams *> coins;
        for (const AssetInfo *asset : assetsOfTab(symbol)) {
            if (coins.contains(asset->coin)) continue;
            coins << asset->coin;
            auto *bar = new CoinWalletBar(m_vault, *asset->coin, page);
            bar->setAssetGroup(symbol);
            pageLayout->addWidget(bar);
            m_tabBars.append({symbol, asset->coin, bar});
        }
        pageLayout->addWidget(tree);
        m_pages->addWidget(page);
    }
    // Solana, after Ethereum's tabs.
    m_sol = makeTree(false);
    {
        auto *page = new QWidget(m_pages);
        auto *pageLayout = new QVBoxLayout(page);
        pageLayout->setContentsMargins(0, 0, 0, 0);
        pageLayout->addWidget(new CoinWalletBar(m_vault, solana(), page));
        pageLayout->addWidget(m_sol);
        m_pages->addWidget(page);
    }
    // Tron: TRX here, USDT on Tron in the USDT tab.
    m_trx = makeTree(false);
    {
        auto *page = new QWidget(m_pages);
        auto *pageLayout = new QVBoxLayout(page);
        pageLayout->setContentsMargins(0, 0, 0, 0);
        pageLayout->addWidget(new CoinWalletBar(m_vault, tronCoin(), page));
        pageLayout->addWidget(m_trx);
        m_pages->addWidget(page);
    }
    layout->addWidget(m_pages);

    connect(m_filter, &CoinPicker::currentIndexChanged, m_pages, &QStackedWidget::setCurrentIndex);
    showWalletCoins(m_filter, m_vault, false);
    connect(m_wallet->history(), &TransactionHistory::refreshFinished, this, &CoinHistorySwitcher::refresh);
    for (auto signal : {&CoinVault::unlocked, &CoinVault::locked, &CoinVault::walletsChanged, &CoinVault::walletUpdated}) {
        connect(m_vault, signal, this, &CoinHistorySwitcher::refresh);
    }
    // Fee values in the tooltips: in the preferred currency.
    connect(conf(), &Config::changed, this, [this](Config::ConfigKey key) {
        if (key == Config::preferredFiatCurrency) refresh();
    });
    privacy::onChange(this, [this] { refresh(); });
    refresh();
}

QTreeWidget *CoinHistorySwitcher::makeTree(bool withCoinColumn) {
    auto *tree = new QTreeWidget(this);
    tree->setRootIsDecorated(false);
    tree->setUniformRowHeights(true);
    tree->setHeaderLabels({"Date", "Coin", "Wallet", "Amount", "Status", "Transaction"});
    tree->setColumnHidden(ColCoin, !withCoinColumn);
    tree->setColumnHidden(ColWallet, true);   // shown in "All coins" when a coin has several wallets
    tree->header()->setSectionResizeMode(ColTx, QHeaderView::Stretch);
    tree->header()->setStretchLastSection(false);
    tree->setSortingEnabled(true);
    tree->sortByColumn(ColDate, Qt::DescendingOrder);
    tree->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(tree, &QTreeWidget::customContextMenuRequested, this, [this, tree](const QPoint &pos) {
        auto *item = tree->itemAt(pos);
        if (!item) return;
        const QString txid = item->text(ColTx);
        const QString ticker = item->data(ColDate, TickerRole).toString();
        QMenu menu(this);
        if (item->data(ColDate, BumpableRole).toBool() && coinOfTicker(ticker) == &ethereum()) {
            // Ethereum: same nonce, higher fee.
            const QString walletId = item->data(ColDate, WalletIdRole).toString();
            const QByteArray hash = QByteArray::fromHex(txid.mid(2).toLatin1());
            const eth::Network *network = eth::findAsset(ticker)->network;
            menu.addAction("Speed up (raise the fee)…", [this, walletId, hash, network] {
                for (const auto &entry : m_vault->wallets(ethereum())) {
                    if (entry.id == walletId) {
                        CoinSendController(m_wallet).speedUpEthereum(this, entry.on(*network), hash);
                    }
                }
            });
            menu.addSeparator();
        } else if (item->data(ColDate, BumpableRole).toBool()) {
            const QString walletId = item->data(ColDate, WalletIdRole).toString();
            const CoinParams *params = coinOfTicker(ticker);
            menu.addAction("Speed up (raise the fee)…", [this, params, walletId, txid] {
                for (const auto &entry : m_vault->wallets(*params)) {
                    if (entry.id == walletId) {
                        CoinSendController(m_wallet).bumpFee(this, *params, entry.wallet, txid);
                    }
                }
            });
            menu.addSeparator();
        }
        menu.addAction("Copy transaction ID", [txid] { Utils::copyToClipboard(txid); });
        menu.addAction("View on block explorer", [this, ticker, txid] {
            Utils::externalLinkWarning(this, explorerUrl(ticker, txid));
        });
        menu.exec(tree->viewport()->mapToGlobal(pos));
    });
    return tree;
}

void CoinHistorySwitcher::fillCoinTree(QTreeWidget *tree, const CoinParams &params) {
    if (!m_vault->isUnlocked()) {
        return;
    }
    // "All coins" lists every wallet of the coin; the coin page, the selected one.
    const auto entries = m_vault->wallets(params);
    const QString selectedId = m_vault->selectedId(params);
    for (const auto &entry : entries) {
        CoinWallet *coin = entry.wallet;
        const int tip = coin->blockHeight();
        for (const auto &e : coin->history()) {
            const QDateTime time = coin->transactionTime(e.txid);
            const quint64 confirmations = e.height > 0 && tip > 0 ? quint64(tip - e.height + 1) : 0;
            const QString amount = QString("%1%2 %3").arg(e.delta < 0 ? "-" : "+",
                    biscuit::swap::amount::fromAtomic(quint64(std::llabs(e.delta)), params.decimals), params.ticker);
            for (QTreeWidget *t : {tree, m_all}) {
                if (t == tree && entry.id != selectedId) {
                    continue;
                }
                auto *item = new DateItem(t);
                item->setText(ColDate, time.isValid() ? time.toLocalTime().toString("yyyy-MM-dd HH:mm") : QString());
                item->setData(ColDate, SortRole, time.isValid() ? time.toSecsSinceEpoch() : std::numeric_limits<qint64>::max());
                item->setData(ColDate, TickerRole, params.ticker);
                item->setIcon(ColCoin, icons()->icon(params.name.toLower() + ".png"));
                item->setText(ColCoin, params.ticker);
                item->setText(ColWallet, entry.name);
                item->setText(ColAmount, privacy::text(amount));
                item->setTextAlignment(ColAmount, Qt::AlignRight | Qt::AlignVCenter);
                item->setText(ColStatus, statusText(e.height <= 0, false, confirmations, 6));
                item->setText(ColTx, e.txid);
                item->setData(ColDate, WalletIdRole, entry.id);
                item->setData(ColDate, BumpableRole, !params.legacy && e.height <= 0 && e.fee.has_value() && e.delta < 0);
            }
        }
    }
}

void CoinHistorySwitcher::fillEthereumTrees() {
    if (!m_vault->isUnlocked()) {
        return;
    }
    // Like the other coins: "All coins" lists every wallet, a page the selected one.
    const QString selectedId = m_vault->selectedId(ethereum());
    // Each wallet on each network (Ethereum, Arbitrum): the same address.
    std::vector<std::pair<CoinVault::Entry, const eth::Network *>> wallets;
    for (const auto &entry : m_vault->wallets(ethereum())) {
        for (const eth::Network *network : eth::networks()) wallets.emplace_back(entry, network);
    }
    const auto known = knownAddresses(m_vault, ethereum());
    for (const auto &[entry, network] : wallets) {
        const EthWallet *wallet = entry.on(*network);
        for (const eth::HistoryEntry &e : wallet->history()) {
            const QString id = eth::assetId(*network, e.asset);   // "USDT.ARB"…
            QTreeWidget *page = m_ethTrees.value(e.asset);           // the USDT tab: every network
            const bool shown = m_vault->assetState(id) == CoinVault::CoinState::Ready
                               || e.amount > 0;   // a token not added, but received: still money
            if (!page || !shown) {
                continue;
            }
            const int decimals = wallet->decimals(e.asset);
            const QString amount = QString("%1%2 %3").arg(e.incoming ? "+" : "-", eth::formatAmount(e.amount, decimals), e.asset);
            const QString status = e.failed ? QString("Failed") : e.block == 0 ? QString("Pending") : QString("Confirmed");
            const QString hash = "0x" + QString::fromLatin1(e.hash.toHex());
            for (QTreeWidget *t : {page, m_all}) {
                if (t == page && entry.id != selectedId) {
                    continue;
                }
                auto *item = new DateItem(t);
                item->setText(ColDate, e.time.isValid() ? e.time.toLocalTime().toString("yyyy-MM-dd HH:mm") : QString());
                item->setData(ColDate, SortRole, e.time.isValid() ? e.time.toSecsSinceEpoch() : std::numeric_limits<qint64>::max());
                item->setData(ColDate, TickerRole, id);
                item->setIcon(ColCoin, ethereumAssetIcon(id));
                item->setText(ColCoin, eth::assetName(id));
                item->setText(ColWallet, entry.name);
                item->setText(ColAmount, privacy::text(amount));
                item->setTextAlignment(ColAmount, Qt::AlignRight | Qt::AlignVCenter);
                if (!e.incoming && e.fee > 0) {
                    const QString fee = eth::formatAmount(e.fee, eth::etherDecimals);
                    item->setToolTip(ColAmount, privacy::text(QString("Network fee: %1 ETH%2").arg(fee, fiatValue("ETH", fee))));
                }
                item->setText(ColStatus, status);
                item->setText(ColTx, hash);
                item->setData(ColDate, WalletIdRole, entry.id);
                item->setData(ColDate, BumpableRole, e.block == 0 && wallet->canSpeedUp(e.hash));
                if (e.incoming && e.counterparty.size() == 20) markLookAlike(item, eth::checksumAddress(e.counterparty), known);
            }
        }
    }
}

void CoinHistorySwitcher::fillSolanaTree() {
    if (!m_vault->isUnlocked()) {
        return;
    }
    const QString selectedId = m_vault->selectedId(solana());
    const auto known = knownAddresses(m_vault, solana());
    for (const auto &entry : m_vault->wallets(solana())) {
        for (const sol::HistoryEntry &e : entry.sol->history()) {
            const QString amount = QString("%1%2 SOL").arg(e.incoming ? "+" : "-", sol::formatAmount(e.amount));
            const QString status = e.failed ? QString("Failed") : e.slot == 0 ? QString("Pending") : QString("Confirmed");
            for (QTreeWidget *t : {m_sol, m_all}) {
                if (t == m_sol && entry.id != selectedId) {
                    continue;
                }
                auto *item = new DateItem(t);
                item->setText(ColDate, e.time.isValid() ? e.time.toLocalTime().toString("yyyy-MM-dd HH:mm") : QString());
                item->setData(ColDate, SortRole, e.time.isValid() ? e.time.toSecsSinceEpoch() : std::numeric_limits<qint64>::max());
                item->setData(ColDate, TickerRole, "SOL");
                item->setIcon(ColCoin, assetIcon("SOL"));
                item->setText(ColCoin, "SOL");
                item->setText(ColWallet, entry.name);
                item->setText(ColAmount, privacy::text(amount));
                item->setTextAlignment(ColAmount, Qt::AlignRight | Qt::AlignVCenter);
                if (!e.incoming && e.fee > 0) {
                    const QString fee = sol::formatAmount(e.fee);
                    item->setToolTip(ColAmount, privacy::text(QString("Network fee: %1 SOL%2").arg(fee, fiatValue("SOL", fee))));
                }
                if (!e.counterparty.isEmpty()) {
                    item->setToolTip(ColTx, QString("%1 %2").arg(e.incoming ? "From" : "To", sol::addressText(e.counterparty)));
                }
                item->setText(ColStatus, status);
                item->setText(ColTx, e.signature);
                item->setData(ColDate, WalletIdRole, entry.id);
                if (e.incoming && !e.counterparty.isEmpty()) markLookAlike(item, sol::addressText(e.counterparty), known);
            }
        }
    }
}

void CoinHistorySwitcher::fillTronTrees() {
    if (!m_vault->isUnlocked()) {
        return;
    }
    const QString selectedId = m_vault->selectedId(tronCoin());
    const auto known = knownAddresses(m_vault, tronCoin());
    for (const auto &entry : m_vault->wallets(tronCoin())) {
        for (const tron::HistoryEntry &e : entry.trx->history()) {
            const bool token = e.asset != tronCoin().ticker;
            const QString id = token ? tronUsdtId : tronCoin().ticker;
            // USDT not added, but received: still money, still shown.
            const bool shown = !token || m_vault->assetState(id) == CoinVault::CoinState::Ready || e.amount > 0;
            QTreeWidget *page = token ? m_ethTrees.value(e.asset) : m_trx;
            if (!page || !shown) {
                continue;
            }
            const QString amount = QString("%1%2 %3").arg(e.incoming ? "+" : "-",
                                                          eth::formatAmount(e.amount, TronWallet::decimals(e.asset)), e.asset);
            const QString status = e.failed ? QString("Failed") : e.block == 0 ? QString("Pending") : QString("Confirmed");
            for (QTreeWidget *t : {page, m_all}) {
                if (t == page && entry.id != selectedId) {
                    continue;
                }
                auto *item = new DateItem(t);
                item->setText(ColDate, e.time.isValid() ? e.time.toLocalTime().toString("yyyy-MM-dd HH:mm") : QString());
                item->setData(ColDate, SortRole, e.time.isValid() ? e.time.toSecsSinceEpoch() : std::numeric_limits<qint64>::max());
                item->setData(ColDate, TickerRole, id);
                item->setIcon(ColCoin, ethereumAssetIcon(id));
                item->setText(ColCoin, token ? assetDisplayName(id) : QString("TRX"));
                item->setText(ColWallet, entry.name);
                item->setText(ColAmount, privacy::text(amount));
                item->setTextAlignment(ColAmount, Qt::AlignRight | Qt::AlignVCenter);
                if (!e.incoming && e.fee > 0) {
                    const QString fee = eth::formatAmount(e.fee, tron::trxDecimals);
                    item->setToolTip(ColAmount, privacy::text(QString("Network fee: %1 TRX burned").arg(fee)));
                }
                if (!e.counterparty.isEmpty()) {
                    item->setToolTip(ColTx, QString("%1 %2").arg(e.incoming ? "From" : "To", tron::addressText(e.counterparty)));
                }
                item->setText(ColStatus, status);
                item->setText(ColTx, QString::fromLatin1(e.txid.toHex()));
                item->setData(ColDate, WalletIdRole, entry.id);
                if (e.incoming && !e.counterparty.isEmpty()) markLookAlike(item, tron::addressText(e.counterparty), known);
            }
        }
    }
}

void CoinHistorySwitcher::refresh() {
    QList<QTreeWidget *> trees{m_all, m_sol, m_trx};
    trees << m_coinTrees.values();
    trees << m_ethTrees.values();
    for (QTreeWidget *t : trees) {
        t->setSortingEnabled(false);
        t->clear();
    }

    // Monero, from Feather's transaction history.
    if (m_wallet) {
        for (const TransactionRow &row : m_wallet->history()->getRows()) {
            auto *item = new DateItem(m_all);
            item->setText(ColDate, row.timestamp.toString("yyyy-MM-dd HH:mm"));
            item->setData(ColDate, SortRole, row.pending ? std::numeric_limits<qint64>::max() : row.timestamp.toSecsSinceEpoch());
            item->setData(ColDate, TickerRole, "XMR");
            item->setIcon(ColCoin, PixelIcons::icon("monero"));
            item->setText(ColCoin, "XMR");
            item->setText(ColAmount, privacy::text(QString("%1%2 XMR").arg(row.balanceDelta < 0 ? "-" : "+",
                    WalletManager::displayAmount(quint64(std::llabs(row.balanceDelta)), false))));
            item->setTextAlignment(ColAmount, Qt::AlignRight | Qt::AlignVCenter);
            item->setText(ColStatus, statusText(row.pending, row.failed, row.confirmations, row.confirmationsRequired()));
            item->setText(ColTx, row.hash);
        }
    }
    bool severalWallets = false;
    for (const CoinParams *params : electrumCoins()) {
        fillCoinTree(m_coinTrees.value(params->ticker), *params);
        severalWallets = severalWallets || m_vault->wallets(*params).size() > 1;
    }
    fillEthereumTrees();
    // Which network, in an asset's tab, once it is on several.
    for (auto it = m_ethTrees.begin(); it != m_ethTrees.end(); ++it) {
        it.value()->setColumnHidden(ColCoin, !m_vault->isUnlocked() || m_vault->enabledAssets(it.key()).size() < 2);
    }
    fillSolanaTree();
    fillTronTrees();
    // A token's tab: the wallet row of each coin whose network is added.
    for (const auto &tabBar : m_tabBars) {
        const CoinParams *coin = std::get<1>(tabBar);
        CoinWalletBar *bar = std::get<2>(tabBar);
        const QStringList ids = m_vault->isUnlocked() ? m_vault->enabledAssets(std::get<0>(tabBar)) : QStringList();
        const bool used = std::any_of(ids.begin(), ids.end(), [coin](const QString &id) {
            const AssetInfo *a = assetInfo(id);
            return a && a->coin == coin;
        });
        bar->setActive(used || (ids.isEmpty() && coin == &ethereum()));
    }
    m_all->setColumnHidden(ColWallet, !(m_vault->isUnlocked()
                                        && (severalWallets || m_vault->wallets(ethereum()).size() > 1
                                            || m_vault->wallets(solana()).size() > 1 || m_vault->wallets(tronCoin()).size() > 1)));

    for (QTreeWidget *t : trees) {
        t->setSortingEnabled(true);
        t->sortByColumn(ColDate, Qt::DescendingOrder);
        for (int c = ColDate; c < ColTx; ++c) t->resizeColumnToContents(c);
    }
}

}
