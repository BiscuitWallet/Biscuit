// SPDX-License-Identifier: BSD-3-Clause
// SPDX-FileCopyrightText: The Biscuit developers

#include "SwapWidget.h"
#include "ui_SwapWidget.h"

#include <algorithm>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QShortcut>
#include <QStandardItemModel>

#include "Amount.h"
#include "AtomicSwapWidget.h"
#include "DemoSwap.h"
#include "QuoteRanking.h"
#include "SwapTradeDialog.h"
#include "coins/CoinSendController.h"
#include "coins/CoinSetupDialog.h"
#include "coins/CoinVault.h"
#include "coins/CoinWallet.h"
#include "coins/CoinWalletBar.h"
#include "coins/core/CoinParams.h"
#include "components.h"
#include "swap/TrocadorSwapProvider.h"
#include "utils/Privacy.h"
#include "utils/AppData.h"
#include "utils/Appearance.h"
#include "utils/config.h"
#include "WindowManager.h"
#include "constants.h"
#include "libwalletqt/Subaddress.h"
#include "libwalletqt/Wallet.h"
#include "libwalletqt/WalletManager.h"
#include "utils/ColorScheme.h"
#include "utils/Icons.h"
#include "WindowManager.h"
#include "utils/Utils.h"

using namespace biscuit::swap;
using biscuit::swap::TrocadorSwapProvider;

namespace {
    enum OfferColumn { OfferExchange = 0, OfferGet, OfferValue, OfferCost, OfferEta, OfferVia };

    QString preferredFiat() {
        return conf()->get(Config::preferredFiatCurrency).toString();
    }

    // Value in the preferred currency, 0 if unknown (Biscuit's public price data).
    double fiatValue(const Asset &asset, const QString &amount) {
        auto &prices = appData()->prices;
        const QString ticker = asset.ticker.toUpper();
        if (!amount::isValid(amount) || !prices.canConvert(ticker, preferredFiat())) {
            return 0;
        }
        return prices.convert(ticker, preferredFiat(), amount.toDouble());
    }

    // Only exchanges rated A by Trocador: no KYC, no identity checks.
    constexpr KycRating noKyc = KycRating::A;

    // Tron (TRX, USDT on Tron): no exchange rated A offers it, so B is
    // accepted there, and marked in the offers.
    bool onTron(const Asset &asset) {
        return (asset.ticker == "trx" && asset.network == "Mainnet") || asset.network == "TRC20";
    }
    KycRating minimumRating(const Asset &from, const Asset &to) {
        return onTron(from) || onTron(to) ? KycRating::B : noKyc;
    }
    enum TradeColumn { TradeDate = 0, TradePair, TradeSent, TradeReceived, TradeStatusCol, TradeExchange };

    constexpr int QuoteIndexRole = Qt::UserRole;
    constexpr int ProviderRole = Qt::UserRole;
    constexpr int TradeIdRole = Qt::UserRole + 1;

    // "Receive at" / "Refund to" choices when the coin is XMR.
    constexpr int ModeNewWalletAddress = 0;
    constexpr int ModeOtherAddress = 1;

    constexpr int moneroDecimals = 12;
}

SwapWidget::SwapWidget(Wallet *wallet, QWidget *parent)
    : QWidget(parent)
    , ui(new Ui::SwapWidget)
    , m_wallet(wallet)
    , m_manager(new SwapManager(wallet, this))
    , m_coins(new biscuit::coins::CoinSendController(wallet, this))
{
    // A Bitcoin/Litecoin deposit was sent: remember it in the trade.
    connect(m_coins, &biscuit::coins::CoinSendController::sent, this, [this](const QString &txid) {
        if (!m_pendingDepositTrade.isEmpty()) {
            m_manager->setDepositTx(m_pendingDepositProvider, m_pendingDepositTrade, txid);
            m_pendingDepositProvider.clear();
            m_pendingDepositTrade.clear();
        }
    });
    ui->setupUi(this);
    showOffersRows(false);   // until the first offers arrive
    // Same form and place as the coin selectors (Monero, Bitcoin, Litecoin).
    ui->tabWidget->tabBar()->setObjectName("centeredTabBar");
    Appearance::styleTabs(ui->tabWidget, true);
    // Atomic swaps (BTC -> XMR, public makers) sit next to the exchange swaps.
    m_atomicTab = new AtomicSwapWidget(m_wallet, this);
    ui->tabWidget->insertTab(1, m_atomicTab, "Atomic swap (BTC → XMR)");

    const bool demo = m_manager->demoMode();
    ui->frame_demo->setVisible(demo);
    // The demo and Tor notices are about exchange swaps, not atomic swaps.
    connect(ui->tabWidget, &QTabWidget::currentChanged, this, &SwapWidget::updateTorMode);
    if (demo) {
        ui->frame_demo->setInfo(icons()->icon("info2.svg"),
                                "Demo mode: this build has no swap partner key. Offers are simulated, "
                                "no exchange is contacted and nothing can be sent.");
    }

    // Shown in Tor mode, where Trocador is off (text set by updateTorMode).
    m_torNotice = new InfoFrame(this);
    m_torNotice->setFrameShape(QFrame::StyledPanel);
    ui->verticalLayout->insertWidget(1, m_torNotice);

    // Swap partners work on mainnet only: a stagenet or testnet address would
    // lose the funds. The offline demo stays available for development.
    m_mainnet = constants::networkType == NetworkType::MAINNET || demo;
    if (!m_mainnet) {
        ui->label_status->setText("Swaps are only available on mainnet.");
    }

    ui->combo_rate->setItemData(0, "You choose the amount you send. The amount you get may vary slightly with the market.", Qt::ToolTipRole);
    ui->combo_rate->setItemData(1, "You choose the exact amount you get. Each exchange says how much to send, usually at a slightly lower rate.", Qt::ToolTipRole);

    ui->label_historyHint->setStyleSheet("color: gray;");

    ui->tree_offers->header()->setSectionResizeMode(OfferExchange, QHeaderView::Stretch);
    ui->tree_offers->header()->setStretchLastSection(false);
    ui->tree_trades->header()->setSectionResizeMode(TradeStatusCol, QHeaderView::Stretch);
    ui->tree_trades->header()->setStretchLastSection(false);

    connect(ui->combo_from, &QComboBox::currentIndexChanged, this, &SwapWidget::onFromChanged);
    connect(ui->combo_to, &QComboBox::currentIndexChanged, this, &SwapWidget::onToChanged);
    connect(ui->btn_reverse, &QPushButton::clicked, this, &SwapWidget::onReverse);
    m_btnMax = new QPushButton("Max", this);
    m_btnMax->setAutoDefault(false);
    m_btnMax->setToolTip("Everything available in the selected wallet, network fee deducted.");
    ui->layout_send->insertWidget(1, m_btnMax);
    connect(m_btnMax, &QPushButton::clicked, this, &SwapWidget::onMax);

    // Scan the address to receive at, or to be refunded to, as in Send: a
    // payment link (bitcoin:, monero:, ethereum:…) gives its address.
    auto addScan = [this](QHBoxLayout *layout, QLineEdit *line) {
        auto *button = new QPushButton(this);
        button->setToolTip("Scan a QR code with your webcam");
        button->setAutoDefault(false);
        layout->addWidget(button);
        connect(button, &QPushButton::clicked, this, [this, line] {
            const QString data = Utils::scanQrCode(this);
            if (!data.isEmpty()) {
                line->setText(Utils::addressFromPaymentText(data));
                line->setCursorPosition(0);
            }
        });
        return button;
    };
    m_scanReceive = addScan(ui->layout_receive, ui->line_receive);
    m_scanRefund = addScan(ui->layout_refund, ui->line_refund);
    updateScanIcons();

    // "From wallet" under "You send", "To wallet" under "Receive at": the
    // Bitcoin/Litecoin wallet used, with its balance (as in Receive and Send).
    auto *vault = biscuit::coins::CoinVault::forWallet(m_wallet);
    auto makeRow = [this, vault](QList<biscuit::coins::CoinWalletBar *> &bars) {
        auto *row = new QWidget(this);
        auto *layout = new QHBoxLayout(row);
        layout->setContentsMargins(0, 0, 0, 0);
        for (const auto *params : biscuit::coins::walletCoins()) {
            auto *bar = new biscuit::coins::CoinWalletBar(vault, *params, row);
            bar->setTitle({});
            bar->setAddVisible(false);   // added from Receive
            layout->addWidget(bar);
            bars << bar;
        }
        return row;
    };
    m_fromWalletRow = makeRow(m_fromBars);
    m_toWalletRow = makeRow(m_toBars);
    int formRow = 0;
    QFormLayout::ItemRole role;
    ui->formLayout->getWidgetPosition(ui->label_send, &formRow, &role);
    ui->formLayout->insertRow(formRow + 1, "From wallet", m_fromWalletRow);
    ui->formLayout->getWidgetPosition(ui->label_receiveAt, &formRow, &role);
    ui->formLayout->insertRow(formRow + 1, "To wallet", m_toWalletRow);
    // Who the exchanges behind the offers are, in Help > Documentation.
    m_ratingsLink = new QLabel("<a href=\"exchange-ratings\">Who are these exchanges?</a> "
                               "What their terms allow, and what users have reported.", this);
    connect(m_ratingsLink, &QLabel::linkActivated, this, [this](const QString &doc) {
        windowManager()->showDocs(this, doc);
    });
    ui->formLayout->getWidgetPosition(ui->tree_offers, &formRow, &role);
    ui->formLayout->insertRow(formRow + 1, QString(), m_ratingsLink);
    ui->formLayout->setRowVisible(m_ratingsLink, false);   // with the offers
    for (auto signal : {&biscuit::coins::CoinVault::unlocked, &biscuit::coins::CoinVault::locked}) {
        connect(vault, signal, this, &SwapWidget::updateWalletRows);
    }
    // A coin added or not: which "My … wallet" choices are offered.
    for (auto signal : {&biscuit::coins::CoinVault::unlocked, &biscuit::coins::CoinVault::locked,
                        &biscuit::coins::CoinVault::walletsChanged}) {
        connect(vault, signal, this, &SwapWidget::updateWalletChoices);
    }
    updateWalletRows();
    connect(ui->line_amount, &QLineEdit::textEdited, this, &SwapWidget::clearOffers);
    connect(ui->combo_rate, &QComboBox::currentIndexChanged, this, [this] {
        placeAmountField();
        clearOffers();
    });
    connect(ui->combo_receiveMode, &QComboBox::currentIndexChanged, this, &SwapWidget::updateForm);
    connect(ui->combo_refundMode, &QComboBox::currentIndexChanged, this, &SwapWidget::updateForm);
    connect(ui->btn_clear, &QPushButton::clicked, this, &SwapWidget::onClear);
    connect(ui->btn_offers, &QPushButton::clicked, this, &SwapWidget::onGetOffers);
    connect(ui->line_amount, &QLineEdit::returnPressed, this, &SwapWidget::onGetOffers);
    connect(ui->btn_create, &QPushButton::clicked, this, &SwapWidget::onCreateSwap);
    ui->tree_offers->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(ui->tree_offers, &QTreeWidget::customContextMenuRequested, this, &SwapWidget::showOffersMenu);
    // Cmd+C / Ctrl+C: amount you get of the selected offer.
    auto *copy = new QShortcut(QKeySequence::Copy, ui->tree_offers, nullptr, nullptr, Qt::WidgetShortcut);
    connect(copy, &QShortcut::activated, this, [this] {
        const QTreeWidgetItem *item = ui->tree_offers->currentItem();
        const int index = item ? item->data(OfferExchange, QuoteIndexRole).toInt() : -1;
        if (index >= 0 && index < m_quotes.size()) {
            Utils::copyToClipboard(m_quotes.at(index).amountTo);
        }
    });
    connect(&appData()->prices, &Prices::fiatPricesUpdated, this, [this] { if (!m_quotes.isEmpty()) showOffers(); });
    connect(&appData()->prices, &Prices::cryptoPricesUpdated, this, [this] { if (!m_quotes.isEmpty()) showOffers(); });
    connect(ui->tree_offers, &QTreeWidget::itemSelectionChanged, this, [this] {
        ui->btn_create->setEnabled(!ui->tree_offers->selectedItems().isEmpty());
    });

    connect(ui->tree_trades, &QTreeWidget::itemDoubleClicked, this, &SwapWidget::onShowTradeDetails);
    connect(ui->tree_trades, &QTreeWidget::itemSelectionChanged, this, [this] {
        ui->btn_details->setEnabled(!ui->tree_trades->selectedItems().isEmpty());
    });
    connect(ui->btn_details, &QPushButton::clicked, this, &SwapWidget::onShowTradeDetails);
    connect(ui->btn_refresh, &QPushButton::clicked, m_manager, &SwapManager::refreshNow);
    connect(m_manager, &SwapManager::tradesChanged, this, &SwapWidget::refreshTrades);
    privacy::onChange(this, [this] { refreshTrades(); });
    // A notification when a swap ends, also with the Swap tab closed (the
    // statuses at startup are only remembered).
    connect(m_manager, &SwapManager::tradesChanged, this, &SwapWidget::notifyTradeChanges);
    notifyTradeChanges();

    // Record the txid when the user confirms a deposit sent from this wallet.
    connect(m_wallet, &Wallet::transactionCommitted, this,
            [this](bool success, PendingTransaction *, const QStringList &txids, const QMap<QString, QString> &) {
        if (m_pendingDepositTrade.isEmpty()) {
            return;
        }
        if (success && !txids.isEmpty() && m_wallet->tmpTxDescription == m_pendingDepositDescription) {
            m_manager->setDepositTx(m_pendingDepositProvider, m_pendingDepositTrade, txids.first());
        }
        m_pendingDepositTrade.clear();
    });

    // Tor mode switched in the settings while this tab is on screen.
    connect(WindowManager::instance(), &WindowManager::proxySettingsChanged, this, &SwapWidget::updateTorMode);
    updateTorMode();
    updateForm();
    refreshTrades();
}

void SwapWidget::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    updateTorMode();   // the proxy settings may have changed
}

void SwapWidget::updateTorMode() {
    if (!m_torNotice) {
        return;   // still in the constructor
    }
    const bool torMode = !m_manager->demoMode() && TrocadorSwapProvider::proxyActive();
    const bool onAtomicTab = ui->tabWidget->currentWidget() == m_atomicTab;
    const auto providers = m_manager->providers();

    ui->frame_demo->setVisible(m_manager->demoMode() && !onAtomicTab);
    m_torNotice->setInfo(icons()->icon("info2.svg"), providers.isEmpty()
        ? "Exchange swaps are not available with this proxy. Atomic swaps work over Tor. Swaps already started "
          "still complete at the exchange; their status updates resume when Tor mode is on or the proxy is off."
        : "Tor mode is on: only exchanges that accept Tor are offered, through Biscuit's onion address. Trocador is off "
          "because it requires the IP address of each swap to be recorded; swaps already started with it still "
          "complete, and their status updates resume when Tor mode is off.");
    m_torNotice->setVisible(torMode && !onAtomicTab);
    ui->tab_new->setEnabled(m_mainnet && !providers.isEmpty());
    // The coin list comes from the first usable provider: ask again when it
    // changes (Tor mode switched on or off).
    const QString from = providers.isEmpty() ? QString() : providers.first()->id();
    if (from != m_assetsFrom && !m_loadingAssets) {
        m_assetsLoaded = false;
    }
    if (!from.isEmpty() && !m_assetsLoaded && !m_loadingAssets) {
        loadAssets();
    }
    const bool onlyTrocador = providers.size() == 1 && providers.first()->id() == "trocador";
    ui->btn_offers->setEnabled(!(onlyTrocador && TrocadorSwapProvider::keyRejected()));
    if (onlyTrocador && TrocadorSwapProvider::keyRejected()) {
        ui->label_status->setText("Swaps are unavailable in this version of Biscuit. Please update Biscuit.");
    }
}

SwapWidget::~SwapWidget() = default;

// ------------------------------------------------------------------- assets

Asset SwapWidget::xmr() const {
    return {"xmr", "Mainnet"};
}

Asset SwapWidget::assetOf(const QComboBox *combo) {
    const QStringList parts = combo->currentData().toStringList();
    return parts.size() == 2 ? Asset{parts.at(0), parts.at(1)} : Asset{};
}

void SwapWidget::selectAsset(QComboBox *combo, const Asset &asset) {
    const int index = combo->findData(QStringList{asset.ticker, asset.network});
    if (index >= 0) {
        combo->setCurrentIndex(index);
    }
}

bool SwapWidget::sendsXmr() const {
    return assetOf(ui->combo_from) == xmr();
}

bool SwapWidget::receivesXmr() const {
    return assetOf(ui->combo_to) == xmr();
}

bool SwapWidget::fixedRate() const {
    return ui->combo_rate->currentIndex() == 1;
}

// Floating rate: the amount typed is the one sent. Fixed rate: it is the exact
// amount received (as in Cake Wallet), and the estimate shows what to send.
void SwapWidget::placeAmountField() {
    ui->layout_sendAmount->removeWidget(ui->line_amount);
    ui->layout_get->removeWidget(ui->line_amount);
    ui->layout_send->removeWidget(ui->label_estimate);
    ui->layout_get->removeWidget(ui->label_estimate);
    if (fixedRate()) {
        ui->layout_get->insertWidget(0, ui->line_amount);
        ui->layout_send->insertWidget(3, ui->label_estimate);   // after Max and the ⇄ button
        ui->layout_get->setSpacing(0);
    } else {
        ui->layout_sendAmount->insertWidget(0, ui->line_amount);
        ui->layout_get->insertWidget(1, ui->label_estimate);    // after the coin
        ui->layout_get->setSpacing(12);
    }
    ui->tree_offers->headerItem()->setText(OfferGet, fixedRate() ? "You send" : "You get");
    // Max fills the amount sent: meaningless when the amount typed is the one
    // received, or when the coins are sent from a wallet outside Biscuit.
    m_btnMax->setVisible(!fixedRate() && walletHolds(assetOf(ui->combo_from)));
}

void SwapWidget::loadAssets() {
    const auto providers = m_manager->providers();
    if (providers.isEmpty()) {
        ui->label_status->setText("All swap providers are disabled in the settings.");
        return;
    }
    // The first provider's list: the others offer the same coins Biscuit holds.
    m_loadingAssets = true;
    const QString from = providers.first()->id();
    ui->label_status->clear();
    providers.first()->supportedAssets([this, from](const QList<AssetInfo> &partnerAssets, const QString &error) {
        m_loadingAssets = false;
        if (!error.isEmpty()) {
            ui->label_status->setText("Unable to load coins: " + error);
            return;
        }
        m_assetsLoaded = true;
        m_assetsFrom = from;
        const QList<AssetInfo> assets = walletAssets(partnerAssets);
        m_updating = true;
        for (QComboBox *combo : {ui->combo_from, ui->combo_to}) {
            combo->clear();
            for (const AssetInfo &info : assets) {
                combo->addItem(info.asset.displayName(), QStringList{info.asset.ticker, info.asset.network});
                combo->setItemData(combo->count() - 1, info.name, Qt::ToolTipRole);
            }
        }
        selectAsset(ui->combo_from, xmr());
        ui->combo_to->setCurrentIndex(ui->combo_to->findData(QStringList{"btc", "Mainnet"}) >= 0
                                      ? ui->combo_to->findData(QStringList{"btc", "Mainnet"}) : 1);
        m_updating = false;
        updateForm();
    });
}

// --------------------------------------------------------------------- form

void SwapWidget::onFromChanged() {
    if (m_updating) {
        return;
    }
    m_updating = true;
    // Any two different coins (BTC → ETH, USDT → LTC…). The same coin on
    // both sides: the other side moves away from it.
    if (assetOf(ui->combo_from) == assetOf(ui->combo_to)) {
        moveAway(ui->combo_to);
    }
    m_updating = false;
    updateForm();
}

void SwapWidget::moveAway(QComboBox *combo) {
    // XMR if possible, otherwise the first other coin.
    const Asset same = assetOf(combo);
    if (same != xmr()) {
        selectAsset(combo, xmr());
        return;
    }
    combo->setCurrentIndex(combo->currentIndex() == 0 ? 1 : 0);
}

void SwapWidget::onToChanged() {
    if (m_updating) {
        return;
    }
    m_updating = true;
    if (assetOf(ui->combo_from) == assetOf(ui->combo_to)) {
        moveAway(ui->combo_from);
    }
    m_updating = false;
    updateForm();
}

void SwapWidget::onReverse() {
    const Asset from = assetOf(ui->combo_from);
    const Asset to = assetOf(ui->combo_to);
    m_updating = true;
    selectAsset(ui->combo_from, to);
    selectAsset(ui->combo_to, from);
    m_updating = false;
    // Addresses belong to the other side now.
    ui->line_receive->clear();
    ui->line_refund->clear();
    updateForm();
}

void SwapWidget::onClear() {
    ui->line_amount->clear();
    ui->line_receive->clear();
    ui->line_refund->clear();
    clearOffers();
}

void SwapWidget::updateForm() {
    const Asset from = assetOf(ui->combo_from);
    const Asset to = assetOf(ui->combo_to);
    const bool sendXmr = sendsXmr();

    updateWalletChoices();
    if (to.isValid()) {
        ui->line_receive->setPlaceholderText(QString("%1 address").arg(to.displayName()));
    }
    if (from.isValid()) {
        ui->line_refund->setPlaceholderText(sendXmr ? QString("XMR address")
                                                    : QString("%1 address, used only if the swap fails (optional)").arg(from.displayName()));
    }
    clearOffers();
}

void SwapWidget::updateWalletChoices() {
    const Asset from = assetOf(ui->combo_from);
    const Asset to = assetOf(ui->combo_to);
    // Coins are received, and refunded, to this wallet by default, or to any
    // address. XMR: a new subaddress of this wallet for each swap (never the
    // main address). A coin not added to this wallet: another address only.
    auto setWalletChoice = [this](QComboBox *combo, const Asset &asset) {
        const bool held = walletHolds(asset);
        combo->setItemText(ModeNewWalletAddress,
                           asset == xmr() ? QString("New XMR subaddress (Biscuit)")
                           : held         ? QString("My %1 wallet (Biscuit)").arg(asset.ticker.toUpper())
                                          : QString("My %1 wallet (not added to Biscuit)").arg(asset.ticker.toUpper()));
        if (auto *model = qobject_cast<QStandardItemModel *>(combo->model())) {
            model->item(ModeNewWalletAddress)->setEnabled(held);
        }
        if (!held && combo->currentIndex() == ModeNewWalletAddress) {
            const QSignalBlocker blocker(combo);
            combo->setCurrentIndex(ModeNewWalletAddress + 1);
        }
    };
    if (to.isValid()) {
        setWalletChoice(ui->combo_receiveMode, to);
    }
    if (from.isValid()) {
        setWalletChoice(ui->combo_refundMode, from);
    }
    m_btnMax->setVisible(!fixedRate() && walletHolds(from));
    ui->line_receive->setVisible(ui->combo_receiveMode->currentIndex() != ModeNewWalletAddress);
    ui->line_refund->setVisible(ui->combo_refundMode->currentIndex() != ModeNewWalletAddress);
    m_scanReceive->setVisible(ui->line_receive->isVisibleTo(this));
    m_scanRefund->setVisible(ui->line_refund->isVisibleTo(this));
    updateWalletRows();
}

void SwapWidget::clearOffers() {
    m_quotes.clear();
    ui->tree_offers->clear();
    showOffersRows(false);
    ui->label_estimate->clear();
    ui->btn_create->setEnabled(false);
}

void SwapWidget::setBusy(bool busy, const QString &status) {
    ui->btn_offers->setEnabled(!busy);
    ui->btn_create->setEnabled(!busy && !ui->tree_offers->selectedItems().isEmpty());
    ui->label_status->setText(status);
}

// ------------------------------------------------------------------- offers

void SwapWidget::onGetOffers() {
    const Asset from = assetOf(ui->combo_from);
    const Asset to = assetOf(ui->combo_to);
    if (!from.isValid() || !to.isValid()) {
        return;
    }
    const QString amountText = ui->line_amount->text().trimmed();
    if (!amount::isValid(amountText) || amount::isZero(amountText)) {
        Utils::showError(this, "Invalid amount", "Enter a positive amount, with a dot as decimal separator.");
        return;
    }
    if ((fixedRate() ? receivesXmr() : sendsXmr()) && !amount::toAtomic(amountText, moneroDecimals)) {
        Utils::showError(this, "Invalid amount", "Monero amounts have at most 12 decimals.");
        return;
    }
    // ETH has 18 decimals, USDT and USDC 6: more could not be sent.
    const QString typedTicker = walletTicker(fixedRate() ? to : from);
    if (typedTicker == biscuit::coins::solana().ticker && !biscuit::coins::sol::parseAmount(amountText)) {
        Utils::showError(this, "Invalid amount", "SOL amounts have at most 9 decimals.");
        return;
    }
    const auto *typedAsset = biscuit::coins::assetInfo(typedTicker);
    if (typedAsset && !biscuit::coins::eth::parseAmount(amountText, typedAsset->decimals)) {
        Utils::showError(this, "Invalid amount", QString("%1 amounts have at most %2 decimals.")
                                                 .arg(typedAsset->symbol).arg(typedAsset->decimals));
        return;
    }
    if (typedTicker == biscuit::coins::tronCoin().ticker
        && !biscuit::coins::eth::parseAmount(amountText, biscuit::coins::tron::trxDecimals)) {
        Utils::showError(this, "Invalid amount", "TRX amounts have at most 6 decimals.");
        return;
    }

    QuoteRequest request;
    request.from = from;
    request.to = to;
    request.rateType = fixedRate() ? RateType::Fixed : RateType::Floating;
    (fixedRate() ? request.amountTo : request.amountFrom) = amount::normalize(amountText);
    request.minKycRating = minimumRating(from, to);

    clearOffers();
    setBusy(true, "Asking swap partners for offers…");

    m_manager->requestQuotes(request, [this](const QList<Quote> &ranked, const QStringList &errors) {
        m_quotes = ranked;
        showOffers();

        if (ranked.isEmpty()) {
            setBusy(false, errors.isEmpty() ? "No offer for this pair and amount." : errors.join("\n"));
            return;
        }
        // Best offer preselected; the user can pick another one.
        ui->tree_offers->setCurrentItem(ui->tree_offers->topLevelItem(0));
        const Quote &best = ranked.first();
        ui->label_estimate->setText(best.rateType == RateType::Fixed
                                    ? QString("%1 %2").arg(best.amountFrom, best.from.ticker.toUpper())
                                    : QString("≈ %1 %2").arg(best.amountTo, best.to.ticker.toUpper()));
        QString status = ranked.size() == 1 ? "1 offer." : QString("%1 offers.").arg(ranked.size());
        const bool rare = std::any_of(ranked.begin(), ranked.end(), [](const Quote &q) { return q.kycRating != KycRating::A; });
        if (rare) {
            status += " No exchange that never asks for ID offers Tron: those rated B rarely ask, but may "
                      "ask before releasing a swap.";
        }
        setBusy(false, status);
    });
}

// The offers with their value and cost compared with the market (redrawn
// when prices change, the selected offer is kept).
// The offers table and "Create swap" appear only once
// there are offers: before that, the form stays short.
void SwapWidget::showOffersRows(bool visible) {
    ui->formLayout->setRowVisible(ui->tree_offers, visible);
    if (m_ratingsLink) {
        ui->formLayout->setRowVisible(m_ratingsLink, visible);
    }
    ui->btn_create->setVisible(visible);
}

void SwapWidget::showOffers() {
    showOffersRows(!m_quotes.isEmpty());
    const QTreeWidgetItem *current = ui->tree_offers->currentItem();
    const int selected = current ? current->data(OfferExchange, QuoteIndexRole).toInt() : 0;
    ui->tree_offers->clear();
    const QString fiat = preferredFiat();
    for (int i = 0; i < m_quotes.size(); ++i) {
        const Quote &q = m_quotes.at(i);
        const bool fixed = q.rateType == RateType::Fixed;
        auto *item = new QTreeWidgetItem(ui->tree_offers);
        item->setText(OfferExchange, q.exchange);
        if (q.kycRating != KycRating::A) {
            // Rated below A (Tron only): said in the row, not just in a tooltip.
            item->setText(OfferExchange, QString("%1 · rated %2").arg(q.exchange, kycRatingToString(q.kycRating)));
            item->setForeground(OfferExchange, QBrush(QColor("#c77c00")));
            item->setToolTip(OfferExchange, QString("Rated %1 by Trocador: %2. It may ask for ID before releasing "
                                                    "a swap. No exchange rated A offers Tron.")
                             .arg(kycRatingToString(q.kycRating), kycRatingDescription(q.kycRating).toLower()));
        }
        item->setText(OfferGet, fixed ? QString("%1 %2").arg(q.amountFrom, q.from.ticker.toUpper())
                                      : QString("%1 %2").arg(q.amountTo, q.to.ticker.toUpper()));

        const double sent = fiatValue(q.from, q.amountFrom);
        const double received = fiatValue(q.to, q.amountTo);
        const double shown = fixed ? sent : received;
        item->setText(OfferValue, shown > 0 ? Utils::amountToCurrencyString(shown, fiat) : QString("–"));
        if (const auto cost = swapCostPercent(sent, received)) {
            item->setText(OfferCost, QString("%1 (%2)").arg(formatCostPercent(*cost),
                                                            Utils::amountToCurrencyString(sent - received, fiat)));
            if (swapCostNeedsWarning(*cost)) {
                item->setForeground(OfferCost, QBrush(Qt::red));
            }
            item->setToolTip(OfferCost, QString("You send %1 and get %2 at market prices (Biscuit's public price data): "
                                                "this swap costs %3 of what you send, fees included.")
                             .arg(Utils::amountToCurrencyString(sent, fiat), Utils::amountToCurrencyString(received, fiat),
                                  formatCostPercent(*cost)));
        } else {
            item->setText(OfferCost, "–");
            item->setToolTip(OfferCost, "No market price: public price data is off or not loaded yet.");
        }
        for (int column : {OfferGet, OfferValue, OfferCost}) {
            item->setTextAlignment(column, Qt::AlignRight | Qt::AlignVCenter);
        }
        item->setText(OfferEta, q.etaMinutes ? QString("~%1 min").arg(*q.etaMinutes) : "–");
        const SwapProvider *p = m_manager->provider(q.providerId);
        item->setText(OfferVia, p ? p->displayName() : q.providerId);
        item->setData(OfferExchange, QuoteIndexRole, i);
    }
    for (int c = OfferGet; c < ui->tree_offers->columnCount(); ++c) {
        ui->tree_offers->resizeColumnToContents(c);
    }
    if (QTreeWidgetItem *item = ui->tree_offers->topLevelItem(std::min(selected, ui->tree_offers->topLevelItemCount() - 1))) {
        ui->tree_offers->setCurrentItem(item);
    }
}

// Amounts as plain numbers, ready to paste in Calc or elsewhere.
void SwapWidget::showOffersMenu(const QPoint &pos) {
    const QTreeWidgetItem *item = ui->tree_offers->itemAt(pos);
    if (!item) {
        return;
    }
    const int index = item->data(OfferExchange, QuoteIndexRole).toInt();
    if (index < 0 || index >= m_quotes.size()) {
        return;
    }
    const Quote q = m_quotes.at(index);
    QMenu menu(this);
    menu.addAction(QString("Copy amount you get (%1 %2)").arg(q.amountTo, q.to.ticker.toUpper()),
                   [q] { Utils::copyToClipboard(q.amountTo); });
    menu.addAction(QString("Copy amount you send (%1 %2)").arg(q.amountFrom, q.from.ticker.toUpper()),
                   [q] { Utils::copyToClipboard(q.amountFrom); });
    menu.exec(ui->tree_offers->viewport()->mapToGlobal(pos));
}

// Everything the selected wallet can send, network fee deducted, with the
// exact decimals.
void SwapWidget::onMax() {
    const Asset from = assetOf(ui->combo_from);
    if (from == xmr()) {
        // The Monero fee is taken from this amount when the deposit is sent
        // (see sendDeposit), so the whole unlocked balance can be offered.
        const quint64 unlocked = m_wallet->unlockedBalance();
        if (unlocked == 0) {
            Utils::showInfo(this, "Nothing to send", "This wallet has no unlocked XMR yet.");
            return;
        }
        ui->line_amount->setText(amount::fromAtomic(unlocked, moneroDecimals));
        clearOffers();
        return;
    }

    using namespace biscuit::coins;
    const QString ticker = walletTicker(from);
    const CoinParams *params = coinOfTicker(ticker);
    CoinVault *vault = CoinVault::forWallet(m_wallet);
    if (!params || !vault) {
        return;
    }
    if (!m_coins->ensureReady(this, *params) && !vault->hasCoin(*params)) {
        return;
    }
    if (params->ethereum) {
        // ETH: the balance less the most a transfer can cost; a token: all of it.
        // "USDT.ARB": USDT, from the wallet on Arbitrum.
        const eth::Asset *asset = eth::findAsset(ticker);
        const EthWallet *eth = vault->evmWallet(ticker);
        if (!asset || !eth || eth->status() != EthWallet::Status::Synchronized) {
            Utils::showInfo(this, "Not synchronized", QString("Wait until your Ethereum wallet is synchronized on %1.")
                                                      .arg(asset ? asset->network->name : QString("Ethereum")));
            return;
        }
        // ETH: as Max in Send, with the narrow fee reserve (almost nothing left).
        const eth::u128 available = asset->symbol == "ETH" ? eth->sendableEther() : eth->balance(asset->symbol);
        if (available == 0) {
            Utils::showInfo(this, "Nothing to send", QString("Your Ethereum wallet \"%1\" has no %2 to send.")
                                                     .arg(vault->selectedName(*params), eth::assetName(ticker)));
            return;
        }
        ui->line_amount->setText(eth::formatAmount(available, asset->decimals));
        clearOffers();
        return;
    }
    if (params->solana) {
        // The balance less the network fee: the wallet is left empty.
        const SolWallet *sol = vault->solana();
        if (!sol || sol->status() != SolWallet::Status::Synchronized) {
            Utils::showInfo(this, "Not synchronized", "Wait until your Solana wallet is synchronized.");
            return;
        }
        if (sol->sendable() == 0) {
            Utils::showInfo(this, "Nothing to send", QString("Your Solana wallet \"%1\" has no SOL to send.")
                                                     .arg(vault->selectedName(*params)));
            return;
        }
        ui->line_amount->setText(sol::formatAmount(sol->sendable()));
        clearOffers();
        return;
    }
    if (params->tron) {
        // TRX: the balance less the fee to an address in use (the exchange's);
        // USDT: all of it, its fee is paid in TRX.
        const TronWallet *trx = vault->tronWallet();
        if (!trx || trx->status() != TronWallet::Status::Synchronized) {
            Utils::showInfo(this, "Not synchronized", "Wait until your Tron wallet is synchronized.");
            return;
        }
        const bool token = ticker != params->ticker;
        tron::u128 available = token ? trx->balance("USDT") : 0;
        if (!token) {
            const qint64 fee = trx->estimatedFee("TRX").value_or(0);
            available = trx->balance() > fee ? tron::u128(trx->balance() - fee) : 0;
        }
        if (available == 0) {
            Utils::showInfo(this, "Nothing to send", QString("Your Tron wallet \"%1\" has no %2 to send.")
                                                     .arg(vault->selectedName(*params), token ? "USDT" : "TRX"));
            return;
        }
        ui->line_amount->setText(eth::formatAmount(available, token ? TronWallet::decimals("USDT") : tron::trxDecimals));
        clearOffers();
        return;
    }
    CoinWallet *coin = vault->wallet(*params);
    if (coin->status() != CoinWallet::Status::Synchronized) {
        Utils::showInfo(this, "Not synchronized", QString("Wait until your %1 wallet is synchronized.").arg(params->name));
        return;
    }
    // Same computation as sending everything from Send (normal fee).
    QString error;
    const auto plan = coin->planSend(coin->receiveAddress(), 0, coin->feeRate(6), true, &error);
    if (!plan) {
        Utils::showInfo(this, "Nothing to send",
                        QString("Your %1 wallet \"%2\" has no confirmed %1 to send (%3). "
                                "Pick the wallet holding your coins under \"From wallet\".")
                        .arg(params->ticker, vault->selectedName(*params), error));
        return;
    }
    ui->line_amount->setText(amount::fromAtomic(plan->amount, params->decimals));
    clearOffers();
}

QString SwapWidget::newWalletAddress(const QString &label) {
    if (!m_wallet->subaddress()->addRow(label)) {
        return {};
    }
    const quint32 account = m_wallet->currentSubaddressAccount();
    const quint32 count = m_wallet->numSubaddresses(account);
    return count > 0 ? m_wallet->address(account, count - 1) : QString();
}

void SwapWidget::onCreateSwap() {
    const auto items = ui->tree_offers->selectedItems();
    if (items.isEmpty()) {
        return;
    }
    const int index = items.first()->data(OfferExchange, QuoteIndexRole).toInt();
    if (index >= 0 && index < m_quotes.size()) {
        createTrade(m_quotes.at(index));
    }
}

void SwapWidget::updateWalletRows() {
    if (!m_fromWalletRow) {
        return;   // still building the form
    }
    const auto *vault = biscuit::coins::CoinVault::forWallet(m_wallet);
    const bool unlocked = vault && vault->isUnlocked();
    const Asset from = assetOf(ui->combo_from);
    const Asset to = assetOf(ui->combo_to);
    const bool receiveInWallet = ui->combo_receiveMode->currentIndex() == ModeNewWalletAddress;
    // Bars: Bitcoin, Litecoin, Dogecoin, Ethereum (showing the swapped ETH,
    // USDT or USDC), Solana, Tron (TRX or USDT).
    auto activate = [](const QList<biscuit::coins::CoinWalletBar *> &bars, const QString &ticker) {
        const auto *params = biscuit::coins::coinOfTicker(ticker);
        const auto &order = biscuit::coins::walletCoins();
        for (int i = 0; i < bars.size(); ++i) {
            bars.at(i)->setActive(params == order.value(i));
            if (params && (params->ethereum || params->tron)) bars.at(i)->setAsset(ticker);
        }
        return params != nullptr;
    };
    const bool fromCoin = activate(m_fromBars, walletTicker(from));
    const bool toCoin = activate(m_toBars, walletTicker(to));
    ui->formLayout->setRowVisible(m_fromWalletRow, unlocked && fromCoin);
    ui->formLayout->setRowVisible(m_toWalletRow, unlocked && receiveInWallet && toCoin);
}

// Bitcoin/Litecoin/Ethereum deposit from the selected wallet, through the same
// path and confirmation as the Send tab.
void SwapWidget::sendCoinDeposit(const Trade &trade) {
    using namespace biscuit::coins;
    const QString ticker = walletTicker(trade.from);
    const CoinParams *params = coinOfTicker(ticker);
    CoinVault *vault = CoinVault::forWallet(m_wallet);
    if (!params || !vault) {
        return;
    }
    if (!walletHolds(trade.from)) {
        Utils::showInfo(this, QString("%1 is not in this wallet").arg(assetLabel(ticker)),
                        QString("Send exactly %1 %2 to the deposit address of this swap from your other wallet.")
                        .arg(trade.amountFrom, ticker));
        return;
    }
    if (!m_coins->ensureReady(this, *params) && !vault->hasCoin(*params)) {
        return;
    }
    if (params->ethereum) {
        // The exact amount: an Ethereum send never needs "everything".
        m_pendingDepositProvider = trade.providerId;
        m_pendingDepositTrade = trade.tradeId;
        m_coins->sendEthereum(this, ticker, trade.depositAddress, trade.amountFrom);
        return;
    }
    if (params->tron) {
        // TRX, whole balance (Max), floating rate: everything, if the fee went
        // up since. USDT: the exact amount, its fee is paid in TRX.
        const bool token = ticker != params->ticker;
        const TronWallet *trx = vault->tronWallet();
        const auto sun = eth::parseAmount(trade.amountFrom, tron::trxDecimals);
        const qint64 fee = trx ? trx->estimatedFee("TRX").value_or(0) : 0;
        const bool all = !token && trade.rateType != RateType::Fixed && trx && sun
                         && *sun + tron::u128(fee) >= tron::u128(trx->balance());
        m_pendingDepositProvider = trade.providerId;
        m_pendingDepositTrade = trade.tradeId;
        m_coins->sendTron(this, token ? QString("USDT") : QString("TRX"), trade.depositAddress,
                          all ? QString("all") : trade.amountFrom);
        return;
    }
    if (params->solana) {
        // A swap of the whole balance (Max), floating rate: everything, if the
        // fee went up since.
        const SolWallet *sol = vault->solana();
        const auto lamports = sol::parseAmount(trade.amountFrom);
        const bool all = trade.rateType != RateType::Fixed && sol && lamports && *lamports >= sol->sendable();
        m_pendingDepositProvider = trade.providerId;
        m_pendingDepositTrade = trade.tradeId;
        m_coins->sendSolana(this, trade.depositAddress, all ? QString("all") : trade.amountFrom);
        return;
    }
    const auto atomic = amount::toAtomic(trade.amountFrom, params->decimals);
    if (!atomic || *atomic == 0) {
        Utils::showError(this, "Invalid amount", "The swap amount cannot be sent from this wallet.");
        return;
    }
    // A swap of the whole balance (Max): if the network fee went up since, the
    // exact amount no longer fits. Floating rate: send everything instead.
    QString amountText = amount::fromAtomic(*atomic, params->decimals);
    CoinWallet *coin = vault->wallet(*params);
    if (trade.rateType != RateType::Fixed && coin->status() == CoinWallet::Status::Synchronized) {
        QString error;
        const auto all = coin->planSend(trade.depositAddress, 0, coin->feeRate(6), true, &error);
        if (all && *atomic >= all->amount) {
            amountText = "all";
        }
    }

    m_pendingDepositProvider = trade.providerId;
    m_pendingDepositTrade = trade.tradeId;
    m_coins->send(this, *params, trade.depositAddress, amountText, 6);
}

void SwapWidget::notifyTradeChanges() {
    for (const Trade &t : m_manager->trades()) {
        if (!m_notices.newState(t.providerId + ':' + t.tradeId, tradeStatusToString(t.status))) {
            continue;
        }
        QString title, help;
        switch (t.status) {
            case TradeStatus::Finished: title = "Swap finished"; break;
            case TradeStatus::Refunded: title = "Swap refunded"; help = "The deposit went back to the refund address."; break;
            case TradeStatus::Failed: title = "Swap failed"; help = "Open Swap for the support details."; break;
            case TradeStatus::Halted: title = "Swap halted"; help = "Open Swap for the support details."; break;
            case TradeStatus::Expired: title = "Swap expired"; help = "No deposit arrived in time."; break;
            case TradeStatus::PaidPartially: title = "Swap: deposit too small"; help = "Open Swap for the support details."; break;
            default: continue;   // in progress: the Swap tab shows it
        }
        const bool hide = conf()->get(Config::hideBalance).toBool();
        QString text = hide ? QString("%1 → %2").arg(t.from.displayName(), t.to.displayName())
                            : QString("%1 %2 → %3 %4").arg(t.amountFrom, t.from.displayName(), t.amountTo, t.to.displayName());
        if (!help.isEmpty()) text += "\n" + help;
        windowManager()->notify(title, text, 8000);
    }
}

QString SwapWidget::walletTicker(const Asset &asset) {
    if (asset.network == QLatin1String("Mainnet")) {
        if (asset.ticker == QLatin1String("btc")) return "BTC";
        if (asset.ticker == QLatin1String("ltc")) return "LTC";
        if (asset.ticker == QLatin1String("doge")) return "DOGE";
        if (asset.ticker == QLatin1String("sol")) return "SOL";
        if (asset.ticker == QLatin1String("trx")) return "TRX";
    } else if (asset.network == QLatin1String("TRC20")) {
        if (asset.ticker == QLatin1String("usdt")) return biscuit::coins::tronUsdtId;
    } else if (asset.network == QLatin1String("ERC20")) {
        if (asset.ticker == QLatin1String("eth")) return "ETH";
        if (asset.ticker == QLatin1String("usdt")) return "USDT";
        if (asset.ticker == QLatin1String("usdc")) return "USDC";
    } else if (asset.network == QLatin1String("Arbitrum")) {
        if (asset.ticker == QLatin1String("eth")) return "ETH.ARB";
        if (asset.ticker == QLatin1String("usdt")) return "USDT.ARB";
        if (asset.ticker == QLatin1String("usdc")) return "USDC.ARB";
    }
    return {};
}

void SwapWidget::updateScanIcons() {
    const QIcon icon = icons()->icon(ColorScheme::hasDarkBackground(this) ? "camera_white.png" : "camera_dark.png");
    for (QPushButton *button : {m_scanReceive, m_scanRefund}) {
        if (button) button->setIcon(icon);
    }
}

void SwapWidget::changeEvent(QEvent *event) {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::PaletteChange) {
        updateScanIcons();   // light or dark theme
    }
}

bool SwapWidget::walletHolds(const Asset &asset) const {
    if (asset == xmr()) {
        return true;
    }
    using namespace biscuit::coins;
    const QString ticker = walletTicker(asset);
    const CoinVault *vault = CoinVault::forWallet(m_wallet);
    return !ticker.isEmpty() && vault && vault->assetState(ticker) != CoinVault::CoinState::NotAdded;
}

QString SwapWidget::coinWalletLabel(const Asset &asset) const {
    using namespace biscuit::coins;
    const CoinParams *params = coinOfTicker(walletTicker(asset));
    CoinVault *vault = CoinVault::forWallet(m_wallet);
    const QString kind = params && (params->ethereum || params->solana || params->tron) ? params->name : asset.ticker.toUpper();
    if (params && vault && vault->wallets(*params).size() > 1) {
        return QString("your %1 wallet \"%2\" in Biscuit").arg(kind, vault->selectedName(*params));
    }
    return QString("your %1 wallet in Biscuit").arg(kind);
}

QString SwapWidget::coinWalletAddress(const Asset &asset) {
    using namespace biscuit::coins;
    const QString ticker = walletTicker(asset);
    const CoinParams *params = coinOfTicker(ticker);
    CoinVault *vault = CoinVault::forWallet(m_wallet);
    if (!params || !vault) {
        return {};
    }
    // Offers to add the coin or asks the password when needed; it then
    // returns false, but the coin may be ready now.
    if (!m_coins->ensureReady(this, *params) && !vault->hasCoin(*params)) {
        return {};
    }
    // A token not shown yet: same address as its coin (ETH, TRX), but say it first.
    if ((params->ethereum || params->tron) && vault->assetState(ticker) != CoinVault::CoinState::Ready
        && !addAssetToWallet(vault, ticker, this)) {
        return {};
    }
    const QString address = params->ethereum ? (vault->ethereum() ? vault->ethereum()->addressText() : QString())
                            : params->solana ? (vault->solana() ? vault->solana()->addressText() : QString())
                            : params->tron   ? (vault->tronWallet() ? vault->tronWallet()->addressText() : QString())
                                             : vault->wallet(*params)->receiveAddress();
    if (address.isEmpty()) {
        Utils::showError(this, "Address not ready", QString("Your %1 wallet is not ready yet. Try again in a moment.").arg(params->name));
    }
    return address;
}

void SwapWidget::validateTypedAddresses(QList<QPair<Asset, QString>> addresses, std::function<void()> done) {
    if (addresses.isEmpty()) {
        done();
        return;
    }
    const auto [asset, address] = addresses.takeFirst();
    setBusy(true, "Checking address…");
    m_manager->validateAddress(asset, address, [this, asset, addresses, done](std::optional<bool> valid, const QString &error) {
        setBusy(false);
        if (!valid.has_value()) {
            Utils::showError(this, "Unable to check address", error);
            return;
        }
        if (!*valid) {
            Utils::showError(this, "Invalid address", QString("This is not a valid %1 address.").arg(asset.displayName()));
            return;
        }
        validateTypedAddresses(addresses, done);
    });
}

void SwapWidget::createTrade(const Quote &quote) {
    const bool sendXmr = quote.from == xmr();
    const bool receiveXmr = quote.to == xmr();
    const bool receiveInWallet = ui->combo_receiveMode->currentIndex() == ModeNewWalletAddress;
    const bool refundInWallet = ui->combo_refundMode->currentIndex() == ModeNewWalletAddress;
    const QString receiveTyped = ui->line_receive->text().trimmed();
    const QString refundTyped = ui->line_refund->text().trimmed();

    if (!receiveInWallet && receiveTyped.isEmpty()) {
        Utils::showError(this, "Missing address", QString("Enter the %1 address where you want to get the coins.")
                                                          .arg(quote.to.displayName()));
        ui->line_receive->setFocus();
        return;
    }
    if (sendXmr && !refundInWallet && refundTyped.isEmpty()) {
        Utils::showError(this, "Missing refund address", "Enter the XMR address used if the swap fails.");
        ui->line_refund->setFocus();
        return;
    }
    // XMR addresses typed by the user are checked locally, the others by the
    // swap partner (the refund address is optional when receiving XMR).
    QList<QPair<Asset, QString>> external;
    for (const auto &[asset, address] : {qMakePair(quote.to, receiveInWallet ? QString() : receiveTyped),
                                        qMakePair(quote.from, refundInWallet ? QString() : refundTyped)}) {
        if (address.isEmpty()) {
            continue;
        }
        if (asset == xmr()) {
            if (!WalletManager::addressValid(address, constants::networkType)) {
                Utils::showError(this, "Invalid address", "This is not a valid Monero address.");
                return;
            }
            continue;
        }
        // Ethereum addresses are checked here first (a typo in the checksum),
        // then by the swap partner like the others.
        if (asset.network == QLatin1String("ERC20") || asset.network == QLatin1String("Arbitrum")) {
            QString error;
            if (!biscuit::coins::eth::parseAddress(address, &error)) {
                Utils::showError(this, "Invalid address", error);
                return;
            }
        }
        if (asset == Asset{"sol", "Mainnet"}) {
            QString error;
            if (!biscuit::coins::sol::parseAddress(address, &error)) {
                Utils::showError(this, "Invalid address", error);
                return;
            }
        }
        // Tron: T… with a checksum (a 0x address here would be lost).
        if (asset == Asset{"trx", "Mainnet"} || asset == Asset{"usdt", "TRC20"}) {
            QString error;
            if (!biscuit::coins::tron::parseAddress(address, &error)) {
                Utils::showError(this, "Invalid address", error);
                return;
            }
        }
        external.append({asset, address});
    }

    // Bitcoin and Litecoin addresses of this wallet are known before asking
    // for confirmation (their wallet may need to be set up or unlocked first).
    QString payout = receiveInWallet ? QString() : receiveTyped;
    QString refund = refundInWallet ? QString() : refundTyped;
    if (receiveInWallet && !receiveXmr) {
        payout = coinWalletAddress(quote.to);
        if (payout.isEmpty()) {
            return;
        }
    }
    if (refundInWallet && !sendXmr) {
        refund = coinWalletAddress(quote.from);
        if (refund.isEmpty()) {
            return;
        }
    }

    auto proceed = [this, quote, payout, refund, receiveInWallet, refundInWallet, sendXmr, receiveXmr]() mutable {
        QMessageBox box(this);
        box.setWindowTitle("Create swap");
        box.setIcon(QMessageBox::Question);
        box.setText(QString(quote.rateType == RateType::Fixed ? "Swap %1 %2 for exactly %3 %4 (fixed rate)?"
                                                              : "Swap %1 %2 for about %3 %4?")
                    .arg(quote.amountFrom, quote.from.ticker.toUpper(), quote.amountTo, quote.to.ticker.toUpper()));
        box.setInformativeText(QString("Exchange: %1 (no KYC)\nYou get the coins at: %2")
                               .arg(quote.exchange,
                                    receiveInWallet ? (receiveXmr ? QString("a new subaddress of your XMR wallet")
                                                               : coinWalletLabel(quote.to))
                                                    : payout));
        box.setStandardButtons(QMessageBox::Yes | QMessageBox::Cancel);
        if (box.exec() != QMessageBox::Yes) {
            return;
        }

        // A Monero subaddress is only created once the swap is confirmed. Its
        // label names the swap, so it is easy to find in the address list.
        const QString swapName = QString("Swap %1 → %2%3").arg(quote.from.ticker.toUpper(), quote.to.ticker.toUpper(),
                                                               receiveXmr ? QString() : QString(" (refund)"));
        std::optional<quint32> subaddressIndex;
        if ((receiveInWallet && receiveXmr) || (refundInWallet && sendXmr)) {
            const QString walletAddress = newWalletAddress(swapName);
            if (walletAddress.isEmpty()) {
                Utils::showError(this, "Unable to create a wallet address", m_wallet->subaddress()->getError());
                return;
            }
            (receiveXmr ? payout : refund) = walletAddress;
            subaddressIndex = m_wallet->numSubaddresses(m_wallet->currentSubaddressAccount()) - 1;
        }

        TradeRequest request;
        request.quote = quote;
        request.payoutAddress = payout;
        request.refundAddress = refund;

        setBusy(true, "Creating swap…");
        m_manager->createTrade(request, [this, swapName, subaddressIndex](const std::optional<Trade> &trade, const QString &error) {
            setBusy(false);
            if (!trade) {
                Utils::showError(this, "Unable to create swap", error);
                return;
            }
            if (subaddressIndex) {
                m_wallet->subaddress()->setLabel(*subaddressIndex, QString("%1 · %2 %3").arg(swapName, trade->exchange, trade->tradeId));
            }
            onClear();
            showTrade(trade->providerId, trade->tradeId);
        });
    };

    validateTypedAddresses(external, proceed);
}

// ------------------------------------------------------------------ history

void SwapWidget::refreshTrades() {
    ui->tree_trades->clear();
    const QList<Trade> trades = m_manager->trades();
    for (const Trade &t : trades) {
        auto *item = new QTreeWidgetItem(ui->tree_trades);
        item->setText(TradeDate, t.createdAt.toLocalTime().toString("yyyy-MM-dd HH:mm"));
        item->setText(TradePair, QString("%1 → %2").arg(t.from.ticker.toUpper(), t.to.ticker.toUpper()));
        item->setText(TradeSent, privacy::amount(t.amountFrom));
        item->setTextAlignment(TradeSent, Qt::AlignRight | Qt::AlignVCenter);
        item->setText(TradeReceived, privacy::amount(t.amountTo));
        item->setTextAlignment(TradeReceived, Qt::AlignRight | Qt::AlignVCenter);
        item->setText(TradeStatusCol, tradeStatusText(t));
        if (needsSupport(t.status)) {
            item->setIcon(TradeStatusCol, icons()->icon("warning.png"));
        }
        item->setText(TradeExchange, t.providerId == demo::providerId ? t.exchange + " (demo)" : t.exchange);
        item->setData(TradeDate, ProviderRole, t.providerId);
        item->setData(TradeDate, TradeIdRole, t.tradeId);
    }
    for (int c = 0; c < ui->tree_trades->columnCount(); ++c) {
        if (c != TradeStatusCol) {
            ui->tree_trades->resizeColumnToContents(c);
        }
    }
    ui->tabWidget->setTabText(ui->tabWidget->indexOf(ui->tab_history),
                              trades.isEmpty() ? QString("History") : QString("History (%1)").arg(trades.size()));
}

void SwapWidget::onShowTradeDetails() {
    const auto items = ui->tree_trades->selectedItems();
    if (items.isEmpty()) {
        return;
    }
    showTrade(items.first()->data(TradeDate, ProviderRole).toString(),
              items.first()->data(TradeDate, TradeIdRole).toString());
}

void SwapWidget::showTrade(const QString &providerId, const QString &tradeId) {
    auto *dialog = new SwapTradeDialog(m_manager, providerId, tradeId, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(dialog, &SwapTradeDialog::sendDepositRequested, this, &SwapWidget::sendDeposit);
    dialog->show();
}

void SwapWidget::sendDeposit(const Trade &trade) {
    if (demo::isDemoAddress(trade.depositAddress)) {
        Utils::showInfo(this, "Demo swap", "This is a simulated swap: there is nothing to send.");
        return;
    }
    if (trade.from != xmr()) {
        sendCoinDeposit(trade);
        return;
    }
    if (!WalletManager::addressValid(trade.depositAddress, constants::networkType)) {
        Utils::showError(this, "Invalid deposit address", "The exchange returned an address that is not a valid Monero address.");
        return;
    }
    const auto atomic = amount::toAtomic(trade.amountFrom, moneroDecimals);
    if (!atomic || *atomic == 0) {
        Utils::showError(this, "Invalid amount", "The swap amount cannot be sent from this wallet.");
        return;
    }

    // Swapping exactly the whole balance (Max): the network fee is taken from
    // the amount sent. Floating rate only: a fixed rate expects the exact amount.
    const quint64 unlocked = m_wallet->unlockedBalance();
    const bool wholeBalance = *atomic == unlocked && trade.rateType != RateType::Fixed;

    m_pendingDepositProvider = trade.providerId;
    m_pendingDepositTrade = trade.tradeId;
    m_pendingDepositDescription = QString("Swap %1 → %2 (%3 %4)")
            .arg(trade.from.ticker.toUpper(), trade.to.ticker.toUpper(), trade.exchange, trade.tradeId);

    // The main window shows the usual confirmation dialog: nothing is sent
    // without the user's explicit approval.
    m_wallet->createTransaction(trade.depositAddress, wholeBalance ? unlocked : *atomic, m_pendingDepositDescription,
                                false, 0, wholeBalance);
}
