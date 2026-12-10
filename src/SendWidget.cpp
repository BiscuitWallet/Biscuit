// SPDX-License-Identifier: BSD-3-Clause
// SPDX-FileCopyrightText: The Monero Project

#include "SendWidget.h"

#include <QMessageBox>
#include "ui_SendWidget.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>

#include "coins/CoinPicker.h"
#include "coins/CoinSendController.h"
#include "coins/CoinWalletBar.h"
#include "coins/NetworkPicker.h"
#include "coins/core/CoinParams.h"
#include "coins/CoinVault.h"
#include "coins/CoinWallet.h"

#include "ColorScheme.h"
#include "constants.h"
#include "utils/Privacy.h"
#include "utils/AppData.h"
#include "utils/config.h"
#include "Icons.h"
#include "libwalletqt/Wallet.h"
#include "libwalletqt/WalletManager.h"

#if defined(WITH_SCANNER)
#include "wizard/offline_tx_signing/OfflineTxSigningWizard.h"
#include "qrcode/scanner/QrCodeScanDialog.h"
#include <QMediaDevices>
#endif

SendWidget::SendWidget(Wallet *wallet, QWidget *parent)
    : QWidget(parent)
    , ui(new Ui::SendWidget)
    , m_wallet(wallet)
{
    ui->setupUi(this);

    QString amount_rx = R"(^\d{0,8}[\.,]\d{0,12}|(all)$)";
    QRegularExpression rx;
    rx.setPattern(amount_rx);
    ui->lineAmount->setValidator(new QRegularExpressionValidator(rx, this));

    connect(m_wallet, &Wallet::initiateTransaction, this, &SendWidget::disableSendButton);
    connect(m_wallet, &Wallet::transactionCreated, this, &SendWidget::enableSendButton);
    connect(m_wallet, &Wallet::beginCommitTransaction, this, &SendWidget::disableSendButton);
    connect(m_wallet, &Wallet::transactionCommitted, this, &SendWidget::enableSendButton);

    connect(WalletManager::instance(), &WalletManager::openAliasResolved, this, &SendWidget::onOpenAliasResolved);

    connect(ui->btnScan, &QPushButton::clicked, this, &SendWidget::scanClicked);
    connect(ui->btnSend, &QPushButton::clicked, this, &SendWidget::sendClicked);
    connect(ui->btnClear, &QPushButton::clicked, this, &SendWidget::clearClicked);
    connect(ui->btnMax, &QPushButton::clicked, this, &SendWidget::btnMaxClicked);
    connect(ui->comboCurrencySelection, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &SendWidget::currencyComboChanged);
    connect(ui->lineAmount, &QLineEdit::textChanged, this, &SendWidget::amountEdited);
    connect(ui->lineAddress, &QPlainTextEdit::textChanged, this, &SendWidget::addressEdited);
    connect(ui->btn_openAlias, &QPushButton::clicked, this, &SendWidget::aliasClicked);
    connect(ui->lineAddress, &PayToEdit::dataPasted, this, &SendWidget::onDataFromQR);
    ui->label_conversionAmount->setText("");
    ui->label_conversionAmount->hide();
    ui->btn_openAlias->hide();

    ui->label_PayTo->setHelpText("Recipient of the funds",
                                 "You may enter a Monero address, or an alias (email-like address that forwards to a Monero address)",
                                 "send_transaction");
    ui->label_Description->setHelpText("Description of the transaction (optional)",
                                       "The description is not sent to the recipient of the funds. It is stored in your wallet cache, "
                                       "and displayed in the 'History' tab.",
                                       "send_transaction");
    ui->label_Amount->setHelpText("Amount to be sent","This is the exact amount the recipient will receive. "
                                  "In addition to this amount a transaction fee will be subtracted from your balance. "
                                  "You will be able to review the transaction fee before the transaction is broadcast.\n\n"
                                  "To send all your balance, click the Max button to the right.","send_transaction");

    ui->lineAddress->setNetType(constants::networkType);
    this->setupComboBox();

    this->setManualFeeSelectionEnabled(conf()->get(Config::manualFeeTierSelection).toBool());
    this->setSubtractFeeFromAmountEnabled(conf()->get(Config::subtractFeeFromAmount).toBool());

    // Biscuit: one Send tab for every coin. A Bitcoin or Litecoin address is
    // detected when pasted, and the amount, fee and send path adapt to it.
    ui->label_PayTo->setHelpText("Recipient of the funds",
                                 "You may enter an address of any coin of this wallet, a payment URI, or an alias. "
                                 "Biscuit detects the coin from the address.",
                                 "send_transaction");
    m_coinSend = new biscuit::coins::CoinSendController(m_wallet, this);
    connect(m_coinSend, &biscuit::coins::CoinSendController::sent, this, &SendWidget::clearFields);

    // The coin to send, as in Receive; for Bitcoin and Litecoin, the wallet it
    // is sent from. Pasting an address of another coin switches to that coin.
    m_coinPicker = new biscuit::coins::CoinPicker(this);
    biscuit::coins::addWalletCoins(m_coinPicker, true);
    ui->formLayout->insertRow(0, m_coinPicker);
    auto *vault = biscuit::coins::CoinVault::forWallet(m_wallet);
    for (const auto *params : biscuit::coins::walletCoins()) {
        auto *bar = new biscuit::coins::CoinWalletBar(vault, *params, this);
        ui->formLayout->insertRow(1 + m_walletBars.size(), bar);
        m_walletBars << bar;
    }
    // Monero: its balance on the right, like the Bitcoin/Litecoin wallets.
    m_xmrBalanceRow = new QWidget(this);
    auto *xmrLayout = new QHBoxLayout(m_xmrBalanceRow);
    xmrLayout->setContentsMargins(0, 0, 0, 0);
    xmrLayout->addStretch();
    m_xmrBalance = new QLabel(m_xmrBalanceRow);
    m_xmrBalance->setTextFormat(Qt::RichText);
    xmrLayout->addWidget(m_xmrBalance);
    ui->formLayout->insertRow(1 + m_walletBars.size(), m_xmrBalanceRow);
    // An Ethereum asset's network, under its wallet: chosen, never guessed
    // from the address (the same 0x address on every network).
    m_networkPicker = new biscuit::coins::NetworkPicker(vault, this);
    ui->formLayout->insertRow(2 + m_walletBars.size(), m_networkPicker);
    connect(m_networkPicker, &biscuit::coins::NetworkPicker::currentAssetChanged, this, &SendWidget::updateCoinMode);
    connect(m_wallet, &Wallet::balanceUpdated, this, &SendWidget::updateXmrBalance);
    privacy::onChange(this, [this] {
        updateXmrBalance();
        updateCoinFeeLabel();
    });
    updateXmrBalance();
    connect(m_coinPicker, &biscuit::coins::CoinPicker::currentIndexChanged, this, &SendWidget::updateCoinMode);
    for (auto signal : {&biscuit::coins::CoinVault::unlocked, &biscuit::coins::CoinVault::locked,
                        &biscuit::coins::CoinVault::walletsChanged}) {
        connect(vault, signal, this, &SendWidget::updateCoinMode);
    }
    biscuit::coins::showWalletCoins(m_coinPicker, vault, true);

    m_coinHint = new QLabel(this);
    m_coinHint->setStyleSheet("color: gray;");
    int row = 0;
    QFormLayout::ItemRole role;
    ui->formLayout->getWidgetPosition(ui->label_PayTo, &row, &role);
    ui->formLayout->insertRow(row + 1, QString(), m_coinHint);

    // Coin control: the coins chosen in the Coins tab, until sent or cleared.
    m_coinSelectionRow = new QWidget(this);
    auto *selectionLayout = new QHBoxLayout(m_coinSelectionRow);
    selectionLayout->setContentsMargins(0, 0, 0, 0);
    m_coinSelection = new QLabel(m_coinSelectionRow);
    auto *clearSelection = new QPushButton("Use any coins", m_coinSelectionRow);
    clearSelection->setAutoDefault(false);
    connect(clearSelection, &QPushButton::clicked, this, [this] {
        if (m_coin) {
            biscuit::coins::CoinVault::forWallet(m_wallet)->setCoinSelection(*m_coin, {});
        }
    });
    selectionLayout->addWidget(m_coinSelection);
    selectionLayout->addWidget(clearSelection);
    selectionLayout->addStretch();
    ui->formLayout->insertRow(row + 2, QString(), m_coinSelectionRow);

    // Under the address: a contact or an address paid before, said plainly;
    // one that only looks like it (address poisoning), said loudly.
    m_addressCheck = new QLabel(this);
    m_addressCheck->setWordWrap(true);
    m_addressCheck->setTextFormat(Qt::RichText);
    m_addressCheck->setTextInteractionFlags(Qt::TextSelectableByMouse);
    ui->formLayout->insertRow(row + 2, QString(), m_addressCheck);
    ui->formLayout->setRowVisible(m_addressCheck, false);
    connect(vault, &biscuit::coins::CoinVault::coinSelectionChanged, this, &SendWidget::updateCoinMode);

    m_coinUnit = new QLabel(this);
    ui->horizontalLayout_2->addWidget(m_coinUnit);
    // Ethereum fees follow the node: the estimate follows them, and its value
    // follows the preferred currency.
    connect(vault, &biscuit::coins::CoinVault::walletUpdated, this, &SendWidget::updateCoinFeeLabel);
    connect(conf(), &Config::changed, this, [this](Config::ConfigKey key) {
        if (key == Config::preferredFiatCurrency) {
            this->updateCoinFeeLabel();
            this->updateConversionLabel();
        }
    });

    m_coinFeeTitle = new QLabel("Network fee", this);
    m_coinFee = new QComboBox(this);
    for (const auto &level : biscuit::coins::feeLevels(biscuit::coins::bitcoin())) {
        m_coinFee->addItem(level.label, level.targetBlocks);
    }
    m_coinFee->setCurrentIndex(1);
    m_coinFeeRate = new QLabel(this);
    m_coinFeeRate->setTextFormat(Qt::RichText);   // the "not enough ETH" line
    m_coinFeeRate->setTextInteractionFlags(Qt::TextSelectableByMouse);   // to copy the fee
    m_coinFeeRate->setWordWrap(true);   // the gas line can be long when the network is busy
    m_coinFeeRate->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);   // the whole width, not a column
    auto *feeRow = new QHBoxLayout;
    feeRow->setSpacing(12);
    feeRow->addWidget(m_coinFee);
    feeRow->addWidget(m_coinFeeRate, 1);   // the text takes the rest of the row
    ui->formLayout->getWidgetPosition(ui->label_Amount, &row, &role);
    ui->formLayout->insertRow(row + 1, m_coinFeeTitle, feeRow);
    connect(m_coinFee, &QComboBox::currentIndexChanged, this, &SendWidget::updateCoinFeeLabel);

    this->updateCoinMode();
}

void SendWidget::showCoin(int coinIndex) {
    m_coinPicker->setCurrentIndex(coinIndex);
    this->updateCoinMode();
}

void SendWidget::updateCoinMode() {
    const QString addressText = ui->lineAddress->text();
    const auto destination = biscuit::coins::detectCoinDestination(addressText);
    // Only a new address picks the tab (and the network): a tab or network
    // the user clicks stays, even with another coin's address still typed
    // (after a send refused, say), which that coin then refuses.
    const bool newAddress = addressText != m_detectedAddress;
    // A pasted address selects its coin (Bitcoin, Litecoin, Ethereum or Monero).
    // An Ethereum address on the USDT or USDC tab stays there: same addresses.
    // A token tab keeps an address of any of its networks' coins: 0x… for
    // USDT on Ethereum or Arbitrum, T… for USDT on Tron (its network then follows).
    int detected = -1;
    const QString tabTicker = m_coinPicker->ticker(m_coinPicker->currentIndex());
    const auto *current = biscuit::coins::coinOfTicker(tabTicker);
    QString addressNetwork;
    if (newAddress && destination && tabTicker != "ETH" && biscuit::coins::eth::assetSymbols().contains(tabTicker)) {
        const auto *vault = biscuit::coins::CoinVault::forWallet(m_wallet);
        for (const QString &id : vault->enabledAssets(tabTicker)) {
            const auto *info = biscuit::coins::assetInfo(id);
            if (info && info->coin == destination->params && (addressNetwork.isEmpty() || id == m_networkPicker->currentAsset())) {
                addressNetwork = id;
            }
        }
    }
    if (!addressNetwork.isEmpty()) {
        detected = m_coinPicker->currentIndex();
    } else if (destination && current && destination->params == current) {
        detected = m_coinPicker->currentIndex();
    } else if (destination) {
        detected = m_coinPicker->indexOf(destination->params->ticker);
    } else if (WalletManager::addressValid(ui->lineAddress->text().trimmed(), constants::networkType)) {
        detected = 0;
    }
    if (!newAddress) {
        detected = -1;
    }
    // Not a coin of this wallet: stays on Monero, which refuses the address.
    if (detected >= 0 && m_coinPicker->currentIndex() != detected && m_coinPicker->isCoinVisible(detected)) {
        QSignalBlocker blocker(m_coinPicker);
        m_coinPicker->setCurrentIndex(detected);
    }
    // Done with this address once its tab is shown (a tab hidden while the
    // wallet is locked: tried again after unlocking).
    if (detected < 0 || m_coinPicker->currentIndex() == detected) {
        m_detectedAddress = addressText;
    }
    const int coinIndex = m_coinPicker->currentIndex();
    const QString ticker = m_coinPicker->ticker(coinIndex);
    // The tab is the asset ("USDT"), the network picker says which one
    // ("USDT.ARB", "USDT.TRX"). A new tab starts where the money is.
    const bool assetTab = biscuit::coins::eth::assetSymbols().contains(ticker);
    {
        // Another coin: no symbol, so that it stays hidden whatever changes.
        const QSignalBlocker blocker(m_networkPicker);
        m_networkPicker->setSymbol(assetTab ? ticker : QString());
        if (assetTab && ticker != m_assetTab) {
            m_networkPicker->selectByBalance();
        }
        if (!addressNetwork.isEmpty() && m_networkPicker->currentAsset() != addressNetwork) {
            m_networkPicker->setCurrentAsset(addressNetwork);
        }
    }
    m_assetTab = assetTab ? ticker : QString();
    const QString network = assetTab ? m_networkPicker->currentAsset() : QString();
    m_asset = !assetTab ? QString() : !network.isEmpty() ? network : ticker;
    ui->formLayout->setRowVisible(m_networkPicker, !network.isEmpty());
    // The coin whose wallet sends: the network's ("USDT.TRX": Tron).
    const auto *assetInfo = assetTab ? biscuit::coins::assetInfo(m_asset) : nullptr;
    m_coin = assetInfo ? assetInfo->coin : biscuit::coins::coinOfTicker(ticker);
    const bool coinMode = m_coin != nullptr;
    const bool ethereum = coinMode && m_coin->ethereum;
    const bool solana = coinMode && m_coin->solana;
    const bool tron = coinMode && m_coin->tron;
    const bool accountCoin = ethereum || solana || tron;   // one fee, from the node; no coin control

    const auto &barCoins = biscuit::coins::walletCoins();
    for (int i = 0; i < m_walletBars.size(); ++i) {
        // A bar also hides itself while the coin is locked or not added.
        auto *bar = static_cast<biscuit::coins::CoinWalletBar *>(m_walletBars.at(i));
        bar->setActive(m_coin == barCoins.value(i));
        if (assetTab) {
            bar->setAssetGroup(ticker);
        } else if (tron && barCoins.value(i) == m_coin) {
            bar->setAsset(QString());   // the TRX tab: TRX alone
        }
    }
    ui->lineAddress->setPlaceholderText(!m_coin   ? QString("Monero address (4… or 8…)")
                                        : ethereum ? QString("Ethereum address (0x…)")
                                        : solana ? QString("Solana address")
                                        : tron ? QString("Tron address (T…)")
                                        : QString("%1 address (%2…)").arg(m_coin->name, *m_coin == biscuit::coins::bitcoin() ? "bc1"
                                                                                        : m_coin->legacy ? "D" : "ltc1"));
    ui->formLayout->setRowVisible(m_xmrBalanceRow, !coinMode);

    ui->formLayout->setRowVisible(m_coinHint, coinMode);
    const QStringList chosen = coinMode && !accountCoin ? biscuit::coins::CoinVault::forWallet(m_wallet)->coinSelection(*m_coin) : QStringList();
    m_coinSelection->setText(QString("Coin control: only the %1 coin(s) selected in the Coins tab").arg(chosen.size()));
    ui->formLayout->setRowVisible(m_coinSelectionRow, !chosen.isEmpty());
    ui->formLayout->setRowVisible(m_coinFeeTitle, coinMode);
    m_coinFee->setVisible(coinMode && !accountCoin);
    m_coinUnit->setVisible(coinMode);
    ui->comboCurrencySelection->setVisible(!coinMode);

    // Monero-only options.
    const bool manualFee = conf()->get(Config::manualFeeTierSelection).toBool();
    ui->label_feeTarget->setVisible(!coinMode && manualFee);
    ui->combo_feePriority->setVisible(!coinMode && manualFee);
    ui->check_subtractFeeFromAmount->setVisible(!coinMode && conf()->get(Config::subtractFeeFromAmount).toBool());

    if (coinMode) {
        const auto *vault = biscuit::coins::CoinVault::forWallet(m_wallet);
        const auto state = vault->coinState(*m_coin);
        QString hint = state == biscuit::coins::CoinVault::CoinState::Ready
                                ? QString("Sent from your %1 wallet \"%2\"").arg(accountCoin ? m_coin->name : m_coin->ticker,
                                                                                   vault->selectedName(*m_coin))
                            : state == biscuit::coins::CoinVault::CoinState::Locked
                                ? QString("Sent from the %1 wallet of Biscuit").arg(m_coin->name)
                                : QString("%1 is not in this wallet yet: add it with + above.").arg(m_coin->name);
        const auto *asset = ethereum ? biscuit::coins::eth::findAsset(m_asset) : nullptr;
        if (asset && asset->network != &biscuit::coins::eth::mainnet()) {
            hint += QString(" · on %1; the network fee is paid in ETH on %1").arg(asset->network->name);
        } else if (ethereum && m_asset != "ETH") {
            hint += QString(" · on Ethereum (ERC-20); the network fee is paid in ETH");
        } else if (tron && assetInfo) {
            hint += QString(" · on Tron (TRC-20); the network fee is paid in TRX");
        }
        m_coinHint->setText(hint);
        m_coinUnit->setText(assetInfo ? assetInfo->symbol : m_coin->ticker);
        // Times follow the coin's blocks.
        const auto levels = biscuit::coins::feeLevels(*m_coin);
        for (int i = 0; i < levels.size() && i < m_coinFee->count(); ++i) {
            m_coinFee->setItemText(i, levels[i].label);
        }
        if (destination && !destination->amount.isEmpty() && ui->lineAmount->text().isEmpty()) {
            ui->lineAmount->setText(destination->amount);
        }
        this->updateCoinFeeLabel();
    }
    this->updateAddressCheck();
    this->updateConversionLabel();
}

void SendWidget::updateAddressCheck() {
    using namespace biscuit::coins;
    m_lookAlike = {};
    const auto destination = detectCoinDestination(ui->lineAddress->text());
    const auto *vault = CoinVault::forWallet(m_wallet);
    // The coin of the address, when it is the one being sent (USDT on Tron: Tron).
    if (!m_coin || !destination || destination->params != m_coin || !vault->isUnlocked()) {
        ui->formLayout->setRowVisible(m_addressCheck, false);
        return;
    }
    const auto known = knownAddresses(vault, *m_coin);
    if (const auto k = findKnown(destination->address, known)) {
        m_addressCheck->setText(QString("<span style=\"color: gray;\">This is %1.</span>").arg(k->label.toHtmlEscaped()));
        ui->formLayout->setRowVisible(m_addressCheck, true);
        return;
    }
    const auto k = lookAlike(destination->address, known);
    if (!k) {
        ui->formLayout->setRowVisible(m_addressCheck, false);
        return;
    }
    m_lookAlike = *k;
    m_addressCheck->setText(QString(
        "<span style=\"color: #c0392b;\"><b>Careful: this is not %1.</b> It starts and ends the same, the middle "
        "differs:</span><br><tt>This one:&nbsp;&nbsp;%2</tt><br><tt>Known one: %3</tt><br>"
        "<span style=\"color: #c0392b;\">Scammers send tiny amounts from look-alike addresses so that one gets "
        "copied from the history. Take the address from the person you pay, not from your history.</span>")
        .arg(k->label.toHtmlEscaped(), groupedAddress(destination->address, k->address), groupedAddress(k->address, destination->address)));
    ui->formLayout->setRowVisible(m_addressCheck, true);
}

void SendWidget::updateXmrBalance() {
    const quint64 total = m_wallet->balance();
    const quint64 unlocked = m_wallet->unlockedBalance();
    QString text = QString("Balance: <b>%1 XMR</b>").arg(privacy::amount(WalletManager::displayAmount(total, false)));
    if (total > unlocked) {
        // Coins received recently are spendable after 10 confirmations (~20 min).
        text += QString(" (%1 XMR spendable now)").arg(privacy::amount(WalletManager::displayAmount(unlocked, false)));
    }
    m_xmrBalance->setText(text);
}

void SendWidget::updateCoinFeeLabel() {
    if (!m_coin) {
        return;
    }
    if (m_coin->ethereum) {
        const auto fee = m_coinSend->ethereumFee(m_asset);
        QString text, tip;
        if (fee) {
            // Money first, the ETH amount short; the exact figures in the tooltip.
            using biscuit::coins::fiatAmount;
            using biscuit::coins::shortAmount;
            const QString about = fiatAmount("ETH", fee->first), most = fiatAmount("ETH", fee->second);
            text = !about.isEmpty() ? QString("≈ %1 (%2 ETH) · at most %3").arg(about, shortAmount(fee->first), most)
                                    : QString("about %1 ETH · at most %2 ETH").arg(shortAmount(fee->first), shortAmount(fee->second));
            tip = QString("About %1 ETH, at most %2 ETH.\nYou usually pay about the first; the second is the most it can "
                          "cost if fees rise before the transaction is in a block.").arg(fee->first, fee->second);
        }
        // How busy Ethereum is: most days of 2026 stay under 1 gwei. Arbitrum:
        // a fraction of a cent whatever its gas price, nothing to watch.
        const auto *asset = biscuit::coins::eth::findAsset(m_asset);
        const bool mainnet = asset && asset->network == &biscuit::coins::eth::mainnet();
        if (const auto gwei = mainnet ? m_coinSend->ethereumGwei(m_asset) : std::nullopt) {
            const QString value = QString::number(*gwei, 'f', *gwei < 10 ? 2 : 1);
            text += "<br>" + (*gwei >= 6 ? QString("<span style=\"color: #c0392b;\"><b>%1 gwei · very busy</b> · waiting is often cheaper</span>").arg(value)
                              : *gwei >= 2 ? QString("<span style=\"color: #d35400;\">%1 gwei · busy</span>").arg(value)
                                           : QString("<span style=\"color: gray;\">%1 gwei · calm</span>").arg(value));
            tip += QString("\n\nGas price now: %1 gwei. On most days Ethereum stays under 1 gwei; when it is busy, "
                           "fees can be 10 times higher for a few hours.").arg(value);
        }
        m_coinFeeRate->setToolTip(tip);
        // A token with no ETH to pay its fee: said plainly, before trying.
        const auto *eth = biscuit::coins::CoinVault::forWallet(m_wallet)->evmWallet(m_asset);
        if (fee && eth && asset && asset->symbol != "ETH"
            && eth->balance("ETH") < biscuit::coins::eth::parseAmount(fee->second, biscuit::coins::eth::etherDecimals).value_or(0)) {
            const QString on = mainnet ? QString() : QString(" on %1").arg(asset->network->name);
            text += QString("<br><span style=\"color: #c0392b;\">This wallet has %1 ETH%2: not enough for the network fee. "
                            "Receive a little ETH%2 on this address first.</span>")
                    .arg(privacy::amount(biscuit::coins::eth::formatAmount(eth->balance("ETH"), biscuit::coins::eth::etherDecimals)), on);
        }
        m_coinFeeRate->setText(text);
        return;
    }
    if (m_coin->tron) {
        // TRX burned. A USDT send costs twice as much to an address that holds
        // none yet: both prices, until the node gave that of this recipient.
        using namespace biscuit::coins;
        const auto *info = assetInfo(m_asset);
        const QString asset = info ? info->symbol : QString("TRX");
        const bool token = asset != "TRX";
        auto *vault = CoinVault::forWallet(m_wallet);
        auto *trx = vault->tronWallet();
        const auto destination = detectCoinDestination(ui->lineAddress->text());
        const QString recipient = destination && destination->params == m_coin ? destination->address : QString();
        if (trx && !recipient.isEmpty()) {
            trx->priceSend(asset, recipient);   // once per address; walletUpdated brings the answer here
        }
        const auto exact = trx && !recipient.isEmpty() ? trx->feeTo(asset, recipient) : std::nullopt;
        const auto range = trx && token ? trx->usdtFees() : std::nullopt;
        const auto fee = exact ? exact : range ? std::optional<qint64>(range->toHolder)
                         : trx ? trx->estimatedFee(asset) : std::nullopt;
        const auto priced = [](qint64 sun) {
            return QString("%1 TRX").arg(eth::formatAmount(tron::u128(sun), tron::trxDecimals).toDouble(), 0, 'f', 2);
        };
        QString text;
        if (fee && *fee == 0) {
            text = token ? QString("free (this wallet's staked energy)") : QString("free (this wallet's daily bandwidth)");
        } else if (fee) {
            text = priced(*fee);
            if (token && !exact && range->toEmpty > range->toHolder) {
                text += QString(", or %1 if the recipient has no USDT yet").arg(priced(range->toEmpty));
            } else if (token && exact && *exact > (range->toHolder + range->toEmpty) / 2) {
                text += " · the recipient has no USDT yet, which doubles the fee";
            }
        }
        if (fee && trx && token && trx->balance() < *fee) {
            text += QString("<br><span style=\"color: #c0392b;\">This wallet has %1 TRX: not enough for the network fee. "
                            "Receive some TRX on this address first.</span>")
                    .arg(privacy::amount(eth::formatAmount(trx->balance(), tron::trxDecimals)));
        }
        // The same asset on Arbitrum, for a fraction of the price.
        if (token && fee && *fee > 0) {
            for (const QString &id : vault->enabledAssets(asset)) {
                const auto *other = assetInfo(id);
                if (!other || other->network != eth::arbitrumOne().name || vault->selectedAssetBalance(id) == 0) continue;
                text += QString("<br><span style=\"color: gray;\">You also have %1 %2 on Arbitrum, where a send costs less than "
                                "a cent: if the recipient accepts it, ask for their Arbitrum address (0x…).</span>")
                        .arg(privacy::amount(eth::formatAmount(vault->selectedAssetBalance(id), other->decimals)), asset);
            }
        }
        m_coinFeeRate->setText(text);
        m_coinFeeRate->setToolTip(!fee ? QString() : token
            ? QString("Tron burns TRX for the energy and bandwidth a transaction uses. Biscuit takes nothing from it.")
            : QString("Tron burns TRX for the bandwidth a transaction uses. Sending to an address never used costs "
                      "about 1 TRX more. Biscuit takes nothing from it."));
        return;
    }
    if (m_coin->solana) {
        // A fraction of a cent: the money first, the exact SOL in the tooltip.
        const auto *sol = biscuit::coins::CoinVault::forWallet(m_wallet)->solana();
        const auto fee = sol ? sol->transferFee() : std::nullopt;
        const QString value = fee ? biscuit::coins::sol::formatAmount(*fee) : QString();
        const QString money = fee ? biscuit::coins::fiatAmount("SOL", value) : QString();
        m_coinFeeRate->setText(!fee ? QString() : !money.isEmpty() ? QString("≈ %1 (%2 SOL)").arg(money, value)
                                                                    : QString("%1 SOL").arg(value));
        m_coinFeeRate->setToolTip(fee ? QString("%1 SOL: Solana's fee per signature, and a small priority fee "
                                                "so that it goes through when the network is busy.").arg(value)
                                      : QString());
        return;
    }
    const auto rate = m_coinSend->feeRate(*m_coin, m_coinFee->currentData().toInt());
    QString text = rate ? biscuit::coins::feeRateText(*m_coin, *rate) : QString();
    // When the next blocks have room, every speed costs the same (common on
    // Litecoin): say so, it is not a fault.
    const auto fastest = m_coinSend->feeRate(*m_coin, 2);
    const auto slowest = m_coinSend->feeRate(*m_coin, 24);
    if (rate && fastest && slowest && qFuzzyCompare(*fastest, *slowest)) {
        text += QString(" · same for every speed right now: the %1 blocks are not full").arg(m_coin->name);
    }
    m_coinFeeRate->setText(text);
}

void SendWidget::currencyComboChanged(int index) {
    Q_UNUSED(index)
    QString amount = ui->lineAmount->text();
    if (amount.isEmpty()) {
        return;
    }
    this->amountEdited(amount);
}

void SendWidget::addressEdited() {
    QVector<PartialTxOutput> outputs = ui->lineAddress->getOutputs();

    bool freezeAmounts = !outputs.empty();

    ui->lineAmount->setReadOnly(freezeAmounts);
    ui->lineAmount->setFrame(!freezeAmounts);
    ui->btnMax->setDisabled(freezeAmounts);
    ui->comboCurrencySelection->setDisabled(freezeAmounts);

    if (!outputs.empty()) {
        ui->lineAmount->setText(WalletManager::displayAmount(ui->lineAddress->getTotal(), false));
        ui->comboCurrencySelection->setCurrentIndex(0);
    }

    ui->btn_openAlias->setVisible(ui->lineAddress->isOpenAlias());
    this->updateCoinMode();
}

void SendWidget::amountEdited(const QString &text) {
    Q_UNUSED(text)
    this->updateConversionLabel();
}

void SendWidget::fill(double amount) {
    ui->lineAmount->setText(QString::number(amount));
}

void SendWidget::fill(const QString &address, const QString &description, double amount, bool overrideDescription) {
    ui->lineAddress->setText(address);
    ui->lineAddress->moveCursor(QTextCursor::Start);

    if (overrideDescription || ui->lineDescription->text().isEmpty()) {
      ui->lineDescription->setText(description);
    }

    if (amount > 0)
        ui->lineAmount->setText(QString::number(amount));
    ui->lineAmount->setFocus();

    this->updateConversionLabel();
}

void SendWidget::fillAddress(const QString &address) {
    ui->lineAddress->setText(address);
    ui->lineAddress->moveCursor(QTextCursor::Start);
}

void SendWidget::scanClicked() {
#if defined(WITH_SCANNER)
    if (QMediaDevices::videoInputs().empty()) {
        Utils::showError(this, "Can't open QR scanner", "No available cameras found");
        return;
    }
    this->onDataFromQR(Utils::scanQrCode(this));
#else
    Utils::showError(this, "Can't open QR scanner", "Biscuit was built without webcam QR scanner support");
#endif
}

void SendWidget::sendClicked() {
    // Biscuit: Bitcoin and Litecoin go through their own wallet (the address
    // is checked against the selected coin before anything is sent).
    if (m_coin) {
        const auto destination = biscuit::coins::detectCoinDestination(ui->lineAddress->text());
        const QString address = destination ? destination->address : ui->lineAddress->text().trimmed();
        // A look-alike of a known address: asked once more, Cancel first.
        this->updateAddressCheck();
        if (!m_lookAlike.address.isEmpty()) {
            QMessageBox box(this);
            box.setWindowTitle("Look-alike address");
            box.setIcon(QMessageBox::Warning);
            box.setText(QString("This address only looks like %1.").arg(m_lookAlike.label));
            box.setInformativeText(QString("This one:   %1\nKnown one: %2\n\nIt starts and ends like the address you "
                                           "know, but the middle differs: this is how address poisoning scams work. "
                                           "Send only if you got this address from the person you pay.")
                                   .arg(address, m_lookAlike.address));
            auto *anyway = box.addButton("Send anyway", QMessageBox::DestructiveRole);
            box.addButton(QMessageBox::Cancel);
            box.setDefaultButton(QMessageBox::Cancel);
            box.exec();
            if (box.clickedButton() != anyway) {
                return;
            }
        }
        if (m_coin->ethereum) {
            m_coinSend->sendEthereum(this, m_asset, address, ui->lineAmount->text());
            return;
        }
        if (m_coin->solana) {
            m_coinSend->sendSolana(this, address, ui->lineAmount->text());
            return;
        }
        if (m_coin->tron) {
            const auto *info = biscuit::coins::assetInfo(m_asset);
            m_coinSend->sendTron(this, info ? info->symbol : QString("TRX"), address, ui->lineAmount->text());
            return;
        }
        m_coinSend->send(this, *m_coin, address, ui->lineAmount->text(), m_coinFee->currentData().toInt());
        return;
    }

    if (!m_wallet->isConnected()) {
        Utils::showError(this, "Unable to create transaction", "Wallet is not connected to a node.",
                         {"Wait for the wallet to automatically connect to a node.", "Go to File -> Settings -> Network -> Node to manually connect to a node."},
                         "nodes");
        return;
    }

    if (!m_wallet->isSynchronized()) {
        Utils::showError(this, "Unable to create transaction", "Wallet is not synchronized", {"Wait for wallet synchronization to complete"}, "synchronization");
        return;
    }

    QString recipient = ui->lineAddress->text().simplified().remove(' ');
    if (recipient.isEmpty()) {
        Utils::showError(this, "Unable to create transaction", "No address was entered", {"Enter an address in the 'Pay to' field."}, "send_transaction");
        return;
    }

    QVector<PartialTxOutput> outputs = ui->lineAddress->getOutputs();
    QVector<PayToLineError> errors = ui->lineAddress->getErrors();
    if (!errors.empty() && ui->lineAddress->isMultiline()) {
        QString errorText;
        for (auto &error: errors) {
            errorText += QString("Line #%1:\n%2\n").arg(QString::number(error.idx + 1), error.error);
        }

        Utils::showError(this, "Unable to create transaction", QString("Invalid address lines found:\n\n%1").arg(errorText), {}, "pay_to_many");
        return;
    }

    bool subtractFeeFromAmount = conf()->get(Config::subtractFeeFromAmount).toBool() && ui->check_subtractFeeFromAmount->isChecked();

    QString description = ui->lineDescription->text();

    if (!outputs.empty()) { // multi destination transaction
        if (outputs.size() > 15) {
            Utils::showError(this, "Unable to create transaction", "Maximum number of outputs (15) exceeded.", {}, "pay_to_many");
            return;
        }

        QVector<QString> addresses;
        QVector<quint64> amounts;
        for (auto &output : outputs) {
            addresses.push_back(output.address);
            amounts.push_back(output.amount);
        }

        QtFuture::connect(m_wallet, &Wallet::preTransactionChecksComplete)
                .then([this, addresses, amounts, description, subtractFeeFromAmount](int feeLevel){
                    m_wallet->createTransactionMultiDest(addresses, amounts, description, feeLevel, subtractFeeFromAmount);
                });

        m_wallet->preTransactionChecks(ui->combo_feePriority->currentIndex());

        return;
    }

    bool sendAll = (ui->lineAmount->text() == "all");
    QString currency = ui->comboCurrencySelection->currentText();
    quint64 amount = this->amount();

    if (amount == 0 && !sendAll) {
        Utils::showError(this, "Unable to create transaction", "No amount was entered", {}, "send_transaction", "Amount field");
        return;
    }

    if (currency != "XMR" && !sendAll) {
        if (!appData()->prices.canConvert(currency, "XMR")) {
            Utils::showError(this, "Unable to create transaction",
                             QString("No exchange rates were received, so the amount in %1 can't be converted to XMR.").arg(currency),
                             {"Enter the amount in XMR instead, or",
                              "Wait for exchange rates to be received, then try again."},
                             "send_transaction", "Amount field");
            return;
        }

        // Convert fiat amount to XMR, but only if we're not sending the entire balance
        amount = WalletManager::amountFromDouble(this->conversionAmount());
    }

    quint64 unlocked_balance = m_wallet->unlockedBalance();
    quint64 total_balance = m_wallet->balance();
    if (total_balance == 0) {
        Utils::showError(this, "Unable to create transaction", "No money to spend");
        return;
    }

    if (unlocked_balance == 0) {
        Utils::showError(this, "Unable to create transaction", QString("No spendable balance.\n\n%1 XMR becomes spendable within 10 blocks (~20 minutes).").arg(WalletManager::displayAmount(total_balance - unlocked_balance)), {"Wait for more balance to unlock.", "Click 'Help' to learn more about how balance works."}, "balance");
        return;
    }

    if (!sendAll && amount > unlocked_balance) {
        Utils::showError(this, "Unable to create transaction", QString("Not enough money to spend.\n\n"
                                                                       "Spendable balance: %1").arg(WalletManager::displayAmount(unlocked_balance)));
        return;
    }

    // TODO: allow using file-only airgapped signing without scanner

    if (m_wallet->keyImageSyncNeeded(amount, sendAll)) {
        #if defined(WITH_SCANNER)
        OfflineTxSigningWizard wizard(this, m_wallet);
        auto r = wizard.exec();
        m_wallet->setForceKeyImageSync(false);

        if (r == QDialog::Rejected) {
            return;
        }
        #else
        Utils::showError(this, "Can't open offline transaction signing wizard", "Biscuit was built without webcam QR scanner support");
        return;
        #endif
    }

    QtFuture::connect(m_wallet, &Wallet::preTransactionChecksComplete)
            .then([this, recipient, amount, description, sendAll, subtractFeeFromAmount](int feeLevel){
                m_wallet->createTransaction(recipient, amount, description, sendAll, feeLevel, subtractFeeFromAmount);
            });

    m_wallet->preTransactionChecks(ui->combo_feePriority->currentIndex());
}

void SendWidget::aliasClicked() {
    ui->btn_openAlias->setEnabled(false);
    auto alias = ui->lineAddress->text();
    WalletManager::instance()->resolveOpenAliasAsync(alias);
}

void SendWidget::clearClicked() {
    ui->lineAddress->clear();
    ui->lineAmount->clear();
    ui->lineDescription->clear();
}

void SendWidget::btnMaxClicked() {
    ui->lineAmount->setText("all");
    this->updateConversionLabel();
}

void SendWidget::updateConversionLabel() {
    if (m_coin) {
        // Display only: fiat value of the Bitcoin/Litecoin/Ethereum amount.
        const double coinAmount = ui->lineAmount->text().replace(',', '.').toDouble();
        const QString fiat = conf()->get(Config::preferredFiatCurrency).toString();
        const auto *asset = biscuit::coins::assetInfo(m_asset);
        const QString unit = asset ? asset->symbol : m_coin->ticker;   // "USDT.ARB": priced as USDT
        if (coinAmount > 0 && appData()->prices.canConvert(unit, fiat)) {
            ui->label_conversionAmount->setText(QString("~%1 %2").arg(
                    QString::number(appData()->prices.convert(unit, fiat, coinAmount), 'f', 2), fiat));
            ui->label_conversionAmount->show();
        } else {
            ui->label_conversionAmount->hide();
        }
        return;
    }

    auto amount = this->amountDouble();

    ui->label_conversionAmount->setText("");
    if (amount <= 0) {
        ui->label_conversionAmount->hide();
        return;
    }

    if (conf()->get(Config::disableWebsocket).toBool()) {
        return;
    }

    QString currency = ui->comboCurrencySelection->currentText();
    auto preferredFiatCurrency = conf()->get(Config::preferredFiatCurrency).toString();
    if (!appData()->prices.canConvert(currency, currency != "XMR" ? "XMR" : preferredFiatCurrency)) {
        ui->label_conversionAmount->hide();
        return;
    }

    QString conversionAmountStr = [this, &currency, &preferredFiatCurrency]{
        if (currency != "XMR") {
            return QString("~%1 XMR").arg(QString::number(this->conversionAmount(), 'f'));

        } else {
            double conversionAmount = appData()->prices.convert("XMR", preferredFiatCurrency, this->amountDouble());
            return QString("~%1 %2").arg(QString::number(conversionAmount, 'f', 2), preferredFiatCurrency);
        }
    }();

    ui->label_conversionAmount->setText(conversionAmountStr);
    ui->label_conversionAmount->show();
}

double SendWidget::conversionAmount() {
    QString currency = ui->comboCurrencySelection->currentText();
    return appData()->prices.convert(currency, "XMR", this->amountDouble());
}

quint64 SendWidget::amount() {
    // grab amount from "amount" text box
    QString amount = ui->lineAmount->text();
    if (amount == "all") {
        return 0;
    }

    amount.replace(',', '.');
    if (amount.isEmpty()) {
        return 0;
    }

    return WalletManager::amountFromString(amount);
}

double SendWidget::amountDouble() {
    quint64 amount = this->amount();
    return amount / constants::cdiv;
}

void SendWidget::onOpenAliasResolved(const QString &openAlias, const QString &address, bool dnssecValid) {
    ui->btn_openAlias->setEnabled(true);

    if (address.isEmpty()) {
        Utils::showError(this, "Unable to resolve OpenAlias", "Address empty.");
        return;
    }

    if (!dnssecValid) {
        Utils::showError(this, "Unable to resolve OpenAlias", "Address found, but the DNSSEC signatures could not be verified, so this address may be spoofed.");
        return;
    }

    bool valid = WalletManager::addressValid(address, constants::networkType);
    if (!valid) {
        Utils::showError(this, "Unable to resolve OpenAlias", QString("Address validation failed.\n\nOpenAlias: %1\nAddress: %2").arg(openAlias, address));
        return;
    }

    this->fill(address, openAlias);
    ui->btn_openAlias->hide();
}

void SendWidget::clearFields() {
    ui->lineAddress->clear();
    ui->lineAmount->clear();
    ui->lineDescription->clear();
    ui->label_conversionAmount->clear();
}

void SendWidget::payToMany() {
    ui->lineAddress->payToMany();
}

void SendWidget::disableSendButton() {
    ui->btnSend->setEnabled(false);
}

void SendWidget::enableSendButton() {
    if (m_disallowSending) {
        return;
    }
    ui->btnSend->setEnabled(true);
}

void SendWidget::disallowSending() {
    m_disallowSending = true;
    ui->btnSend->setEnabled(false);
}

void SendWidget::setWebsocketEnabled(bool enabled) {
    this->updateConversionLabel();
    if (enabled) {
        this->setupComboBox();
    } else {
        ui->comboCurrencySelection->clear();
        ui->comboCurrencySelection->insertItem(0, "XMR");
    }
}

void SendWidget::setManualFeeSelectionEnabled(bool enabled) {
    ui->label_feeTarget->setVisible(enabled);
    ui->combo_feePriority->setVisible(enabled);
}

void SendWidget::setSubtractFeeFromAmountEnabled(bool enabled) {
    ui->check_subtractFeeFromAmount->setVisible(enabled);
}

void SendWidget::onDataFromQR(const QString &data) {
    if (!data.isEmpty()) {
        QVariantMap uriData = m_wallet->parse_uri_to_object(data);
        if (!uriData.contains("error")) {
            ui->lineAddress->setText(uriData.value("address").toString());
            ui->lineDescription->setText(uriData.value("tx_description").toString());

            // Strip trailing zeroes
            auto amountStr = uriData.value("amount").toString();
            auto amount = WalletManager::amountFromString(amountStr);
            ui->lineAmount->setText(WalletManager::displayAmount(amount, false));
        } else {
            this->fillFromPaymentLink(data);
        }
    }
    else {
        Utils::showError(this, "Unable to decode QR code", "No QR code found.");
    }
}

// Biscuit: another coin's payment link, read the way Send expects it.
void SendWidget::fillFromPaymentLink(const QString &data) {
    const QString text = data.trimmed();
    const QString scheme = text.section(':', 0, 0).toLower();
    const qsizetype q = text.indexOf('?');
    if (scheme == "bitcoin" || scheme == "litecoin" || scheme == "dogecoin") {
        // Kept as a link, so that Send also reads its amount; a Bitcoin or
        // Litecoin address in lower case (QR codes are often in capitals).
        ui->lineAddress->setText(scheme + ":" + Utils::addressFromPaymentText(text) + (q < 0 ? QString() : text.mid(q)));
        return;
    }
    if (scheme != "ethereum") {
        ui->lineAddress->setText(text);
        return;
    }
    // Ethereum: a USDT or USDC payment request, or one on Arbitrum ("@42161"),
    // opens that tab, if it is added; otherwise say so, rather than letting ETH
    // go to someone expecting a token or another network.
    namespace eth = biscuit::coins::eth;
    const QString address = Utils::addressFromPaymentText(text);
    const QString path = text.mid(scheme.size() + 1).section('?', 0, 0);
    const QString target = path.section('/', 0, 0);   // "pay-0x…@42161" or "0x…"
    bool knownChain = true;
    const quint64 chainId = target.contains('@') ? target.section('@', 1).toULongLong(&knownChain) : eth::mainnetChainId;
    const eth::Network *network = nullptr;
    for (const eth::Network *n : eth::networks()) {
        if (knownChain && n->chainId == chainId) network = n;
    }
    if (!network) {
        Utils::showError(this, "Unknown network", "This QR code asks for a payment on a network Biscuit doesn't use. "
                                                  "Only Ethereum and Arbitrum One can be paid from here.");
        return;
    }
    QString assetId;
    if (path.contains("/transfer")) {
        const auto bytes = eth::parseAddress(target.section('@', 0, 0).remove("pay-"));
        const auto *token = bytes ? eth::tokenByContract(*network, *bytes) : nullptr;
        if (!token) {
            Utils::showError(this, "Unknown token", "This QR code asks for a token Biscuit doesn't hold. Only USDT and USDC "
                                                    "on Ethereum or Arbitrum can be sent.");
            return;
        }
        assetId = eth::assetId(*network, token->symbol);
    } else {
        assetId = eth::assetId(*network, "ETH");
    }
    // Its tab ("USDT"), then its network in that tab ("USDT.ARB"): both
    // before the address, which then stays on them.
    const auto *asset = eth::findAsset(assetId);
    const int index = asset ? m_coinPicker->indexOf(asset->symbol) : -1;
    const auto *vault = biscuit::coins::CoinVault::forWallet(m_wallet);
    if (index < 0 || !m_coinPicker->isCoinVisible(index) || (vault->isUnlocked() && !vault->enabledAssets(asset->symbol).contains(assetId))) {
        const QString name = eth::assetName(assetId);
        Utils::showError(this, QString("%1 isn't in this wallet").arg(name),
                         QString("This QR code asks for %1. Add it first (+ above, or Add network in its tab), "
                                 "then scan it again.").arg(name));
        return;
    }
    m_coinPicker->setCurrentIndex(index);
    m_networkPicker->setCurrentAsset(assetId);
    ui->lineAddress->setText(address);
}

void SendWidget::setupComboBox() {
    ui->comboCurrencySelection->clear();

    QStringList defaultCurrencies = {"XMR", "USD", "EUR", "CNY", "JPY", "GBP"};
    QString preferredCurrency = conf()->get(Config::preferredFiatCurrency).toString();

    if (defaultCurrencies.contains(preferredCurrency)) {
        defaultCurrencies.removeOne(preferredCurrency);
    }

    ui->comboCurrencySelection->insertItems(0, defaultCurrencies);
    ui->comboCurrencySelection->insertItem(1, preferredCurrency);
}

void SendWidget::onPreferredFiatCurrencyChanged() {
    this->updateConversionLabel();
    this->setupComboBox();
}

void SendWidget::skinChanged() {
    if (ColorScheme::hasDarkBackground(this)) {
        ui->btnScan->setIcon(icons()->icon("camera_white.png"));
    } else {
        ui->btnScan->setIcon(icons()->icon("camera_dark.png"));
    }
}

SendWidget::~SendWidget() = default;