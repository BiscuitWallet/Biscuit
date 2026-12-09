// SPDX-License-Identifier: BSD-3-Clause
// SPDX-FileCopyrightText: The Monero Project

#include "SettingsDialog.h"

#include <QCheckBox>
#include <QGridLayout>
#include "ui_SettingsDialog.h"

#include <QCloseEvent>
#include <QDesktopServices>
#include <QFileDialog>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QVBoxLayout>

#include "coins/ElectrumClient.h"
#include "libwalletqt/WalletManager.h"
#include "utils/AppData.h"
#include "utils/Icons.h"
#include "utils/NetworkManager.h"
#include "utils/nodes.h"
#include "utils/WebsocketNotifier.h"
#include "widgets/NetworkProxyWidget.h"
#include "utils/ColorScheme.h"
#include "widgets/PixelIcons.h"

Settings::Settings(Nodes *nodes, QWidget *parent)
        : QDialog(parent)
        , ui(new Ui::Settings)
        , m_nodes(nodes)
{
    ui->setupUi(this);

    this->setupAppearanceTab();
    this->setupNetworkTab();
    this->setupStorageTab();
    this->setupDisplayTab();
    this->setupMemoryTab();
    this->setupTransactionsTab();
    this->setupPluginsTab();
    this->setupMiscTab();

    connect(ui->selector, &QListWidget::currentItemChanged, [this](QListWidgetItem *current, QListWidgetItem *previous){
        ui->stackedWidget->setCurrentIndex(current->type());
    });

    ui->selector->setSelectionMode(QAbstractItemView::SingleSelection);
    ui->selector->setIconSize(QSize(16, 16));   // Biscuit: pixel icons, never scaled
    ui->selector->setSelectionBehavior(QAbstractItemView::SelectRows);

    new QListWidgetItem(PixelIcons::icon("appearance"), "Appearance", ui->selector, Pages::APPEARANCE);
    new QListWidgetItem(PixelIcons::icon("network"), "Network", ui->selector, Pages::NETWORK);
    new QListWidgetItem(PixelIcons::icon("storage"), "Storage", ui->selector, Pages::STORAGE);
    new QListWidgetItem(PixelIcons::icon("display"), "Display", ui->selector, Pages::DISPLAY);
//  new QListWidgetItem(icons()->icon("chipset_32px.png"), "Memory", ui->selector, Pages::MEMORY);
    new QListWidgetItem(PixelIcons::icon("transactions"), "Transactions", ui->selector, Pages::TRANSACTIONS);
    new QListWidgetItem(PixelIcons::icon("plugins"), "Plugins", ui->selector, Pages::PLUGINS);
    new QListWidgetItem(PixelIcons::icon("misc"), "Misc", ui->selector, Pages::MISC);

    ui->selector->setFixedWidth(ui->selector->sizeHintForColumn(0) + ui->selector->frameWidth() + 5);

//    for (int i = 0; i < ui->selector->count(); ++i) {
//        QListWidgetItem *item = ui->selector->item(i);
//        item->setSizeHint(QSize(item->sizeHint().width(), ui->selector->iconSize().height() + 8));
//    }

    connect(ui->closeButton, &QDialogButtonBox::accepted, [this]{
        // Save Proxy settings
        bool isProxySettingChanged = ui->proxyWidget->isProxySettingsChanged();
        ui->proxyWidget->setProxySettings();
        if (isProxySettingChanged) {
            emit proxySettingsChanged();
        }

        conf()->set(Config::lastSettingsPage, ui->selector->currentRow());
        this->close();
    });

    this->setSelection(conf()->get(Config::lastSettingsPage).toInt());

    this->adjustSize();
}

void Settings::setupAppearanceTab() {
    // [Theme]
    this->setupThemeComboBox();
    auto settingsTheme = conf()->get(Config::skin).toString();
    if (m_themes.contains(settingsTheme)) {
        ui->comboBox_theme->setCurrentIndex(m_themes.indexOf(settingsTheme));
    }
    connect(ui->comboBox_theme, QOverload<int>::of(&QComboBox::currentIndexChanged), [this](int pos){
        emit skinChanged(m_themes.at(pos));
    });

    // [Amount precision]
    for (int i = 0; i <= 12; i++) {
        ui->comboBox_amountPrecision->addItem(QString::number(i));
    }
    ui->comboBox_amountPrecision->setCurrentIndex(conf()->get(Config::amountPrecision).toInt());

    connect(ui->comboBox_amountPrecision, QOverload<int>::of(&QComboBox::currentIndexChanged), [this](int pos){
        conf()->set(Config::amountPrecision, pos);
        emit updateBalance();
    });

    // [Date format]
    QDateTime now = QDateTime::currentDateTime();
    for (const auto & format : m_dateFormats) {
        ui->comboBox_dateFormat->addItem(now.toString(format));
    }
    QString dateFormatSetting = conf()->get(Config::dateFormat).toString();
    if (m_dateFormats.contains(dateFormatSetting)) {
        ui->comboBox_dateFormat->setCurrentIndex(m_dateFormats.indexOf(dateFormatSetting));
    }

    connect(ui->comboBox_dateFormat, QOverload<int>::of(&QComboBox::currentIndexChanged), [this](int pos){
        conf()->set(Config::dateFormat, m_dateFormats.at(pos));
    });

    // [Time format]
    for (const auto & format : m_timeFormats) {
        ui->comboBox_timeFormat->addItem(now.toString(format));
    }
    QString timeFormatSetting = conf()->get(Config::timeFormat).toString();
    if (m_timeFormats.contains(timeFormatSetting)) {
        ui->comboBox_timeFormat->setCurrentIndex(m_timeFormats.indexOf(timeFormatSetting));
    }

    connect(ui->comboBox_timeFormat, QOverload<int>::of(&QComboBox::currentIndexChanged), [this](int pos){
        conf()->set(Config::timeFormat, m_timeFormats.at(pos));
    });


    // [Balance display]
    ui->comboBox_balanceDisplay->setCurrentIndex(conf()->get(Config::balanceDisplay).toInt());
    connect(ui->comboBox_balanceDisplay, QOverload<int>::of(&QComboBox::currentIndexChanged), [this](int pos){
        conf()->set(Config::balanceDisplay, pos);
        emit updateBalance();
    });

    // [Balance show fiat]
    ui->checkBox_balanceShowFiat->setChecked(conf()->get(Config::balanceShowFiat).toBool());
    connect(ui->checkBox_balanceShowFiat, &QCheckBox::toggled, [this](bool toggled){
       conf()->set(Config::balanceShowFiat, toggled);
       emit updateBalance();
    });

    // Biscuit: [Recent activity on Home], off by default.
    auto *recentActivity = new QCheckBox("Show recent activity on Home", this);
    recentActivity->setChecked(conf()->get(Config::homeRecentActivity).toBool());
    connect(recentActivity, &QCheckBox::toggled, [](bool toggled) {
        conf()->set(Config::homeRecentActivity, toggled);
    });
    // Right under "Show fiat balance", in the same form.
    int fiatRow = -1;
    QFormLayout::ItemRole fiatRole;
    ui->formLayout->getWidgetPosition(ui->checkBox_balanceShowFiat, &fiatRow, &fiatRole);
    ui->formLayout->insertRow(fiatRow + 1, static_cast<QWidget *>(nullptr), recentActivity);

    // [Preferred fiat currency]
    QStringList availableFiatCurrencies = appData()->prices.rates.keys();
    for (const auto &currency : availableFiatCurrencies) {
        ui->comboBox_fiatCurrency->addItem(currency);
        emit updateBalance();
    }

    QStringList fiatCurrencies;
    for (int index = 0; index < ui->comboBox_fiatCurrency->count(); index++) {
        fiatCurrencies << ui->comboBox_fiatCurrency->itemText(index);
    }

    auto preferredFiatCurrency = conf()->get(Config::preferredFiatCurrency).toString();
    if (!preferredFiatCurrency.isEmpty() && fiatCurrencies.contains(preferredFiatCurrency)) {
        ui->comboBox_fiatCurrency->setCurrentText(preferredFiatCurrency);
    }

    connect(ui->comboBox_fiatCurrency, QOverload<int>::of(&QComboBox::currentIndexChanged), [this](int index){
        QString selection = ui->comboBox_fiatCurrency->itemText(index);
        conf()->set(Config::preferredFiatCurrency, selection);
        emit preferredFiatCurrencyChanged(selection);
        emit updateBalance();
    });
}

void Settings::setupNetworkTab() {
    // Node
    if (m_nodes) {
        ui->nodeWidget->setupUI(m_nodes);
        connect(ui->nodeWidget, &NodeWidget::nodeSourceChanged, m_nodes, &Nodes::onNodeSourceChanged);
        connect(ui->nodeWidget, &NodeWidget::connectToNode, m_nodes, QOverload<const FeatherNode&>::of(&Nodes::connectToNode));
    } else {
        m_nodes = new Nodes(this, nullptr);
        ui->nodeWidget->setupUI(m_nodes);
        ui->nodeWidget->setCanConnect(false);
    }

    // Proxy
    connect(ui->proxyWidget, &NetworkProxyWidget::proxySettingsChanged, this, &Settings::onProxySettingsChanged);

    // Biscuit: the user's own Bitcoin / Litecoin / Dogecoin (Electrum) servers.
    auto *coinServers = new QWidget(this);
    auto *coinLayout = new QVBoxLayout(coinServers);
    auto *intro = new QLabel("By default Biscuit uses public Electrum servers. Set your own server "
                             "(Electrs, Fulcrum, ElectrumX, Electrum Personal Server… on Umbrel, Start9 or a node of yours) "
                             "and Biscuit connects only to it: no public server sees your addresses.", coinServers);
    intro->setWordWrap(true);
    coinLayout->addWidget(intro);
    auto *form = new QFormLayout;
    for (auto [key, label, example] : {std::tuple{Config::electrumServerBTC, "Bitcoin server:", "e.g. umbrel.local:50002"},
                                       std::tuple{Config::electrumServerLTC, "Litecoin server:", "e.g. 192.168.1.20:50001"},
                                       std::tuple{Config::electrumServerDOGE, "Dogecoin server:", "e.g. 192.168.1.20:50002"}}) {
        auto *edit = new QLineEdit(conf()->get(key).toString(), coinServers);
        edit->setPlaceholderText(QString("Public servers (%1)").arg(example));
        edit->setClearButtonEnabled(true);
        form->addRow(label, edit);
        const auto configKey = key;
        connect(edit, &QLineEdit::editingFinished, this, [this, edit, configKey] {
            const QString text = edit->text().trimmed();
            QString error;
            if (!text.isEmpty() && !biscuit::coins::ElectrumServer::parse(text, &error)) {
                Utils::showError(this, "Invalid server", error);
                return;
            }
            if (conf()->get(configKey).toString() != text) {
                conf()->set(configKey, text);
                emit coinServersChanged();
            }
        });
    }
    coinLayout->addLayout(form);
    auto *help = new QLabel("Format: host:port (encrypted, TLS). A self-signed certificate is accepted and remembered "
                            "on first connection. Unencrypted (tcp://host:port) only for an .onion address or a "
                            "server on your local network. Leave empty to use the public servers.", coinServers);
    help->setWordWrap(true);
    help->setStyleSheet("color: gray;");
    coinLayout->addWidget(help);
    coinLayout->addStretch();
    ui->tabWidget_network->addTab(coinServers, "Bitcoin, Litecoin && Dogecoin");

    // Biscuit: the user's own Ethereum and Arbitrum nodes, and Blockscout for
    // the history.
    auto *ethServers = new QWidget(this);
    auto *ethLayout = new QVBoxLayout(ethServers);
    auto *ethIntro = new QLabel("By default Biscuit uses public Ethereum and Arbitrum nodes, and Blockscout for the "
                                "history. Set your own node (Geth, Nethermind, Erigon, or Nitro for Arbitrum… on Umbrel, "
                                "Start9 or a machine of yours) and Biscuit reads balances and sends transactions on that "
                                "network only through it.", ethServers);
    ethIntro->setWordWrap(true);
    ethLayout->addWidget(ethIntro);
    auto *ethForm = new QFormLayout;
    for (auto [key, label, placeholder] : {std::tuple{Config::ethereumNode, "Ethereum node:", "Public nodes (e.g. http://umbrel.local:8545)"},
                                           std::tuple{Config::ethereumBlockscout, "Ethereum history:", "eth.blockscout.com (or your own Blockscout)"},
                                           std::tuple{Config::arbitrumNode, "Arbitrum node:", "Public nodes (e.g. http://umbrel.local:8547)"},
                                           std::tuple{Config::arbitrumBlockscout, "Arbitrum history:", "arbitrum.blockscout.com (or your own Blockscout)"}}) {
        auto *edit = new QLineEdit(conf()->get(key).toString(), ethServers);
        edit->setPlaceholderText(placeholder);
        edit->setClearButtonEnabled(true);
        ethForm->addRow(label, edit);
        const auto configKey = key;
        connect(edit, &QLineEdit::editingFinished, this, [this, edit, configKey] {
            const QString text = edit->text().trimmed();
            const QUrl url(text);
            // Encrypted, except for an .onion address or the local network.
            const bool plainOk = url.host().endsWith(".onion") || Utils::isLocalUrl(url);
            if (!text.isEmpty() && (!url.isValid() || url.host().isEmpty()
                                    || !(url.scheme() == "https" || (url.scheme() == "http" && plainOk)))) {
                Utils::showError(this, "Invalid address",
                                 "Use https://… (http:// only for an .onion address or a machine on your local network).");
                return;
            }
            if (conf()->get(configKey).toString() != text) {
                conf()->set(configKey, text);
                emit coinServersChanged();
            }
        });
    }
    ethLayout->addLayout(ethForm);
    auto *ethHelp = new QLabel("Your node's JSON-RPC address, usually port 8545 (8547 for Arbitrum). In Tor mode with "
                               "\"onion services only\", Ethereum and Arbitrum work only with .onion addresses here. "
                               "Leave empty for the public nodes and Blockscout.", ethServers);
    ethHelp->setWordWrap(true);
    ethHelp->setStyleSheet("color: gray;");
    ethLayout->addWidget(ethHelp);
    ethLayout->addStretch();
    ui->tabWidget_network->addTab(ethServers, "Ethereum");

    // Biscuit: the user's own Solana node.
    auto *solServers = new QWidget(this);
    auto *solLayout = new QVBoxLayout(solServers);
    auto *solIntro = new QLabel("By default Biscuit uses public Solana nodes, for the balance, the history and sending. "
                                "Set your own node and Biscuit uses only it.", solServers);
    solIntro->setWordWrap(true);
    solLayout->addWidget(solIntro);
    auto *solForm = new QFormLayout;
    auto *solNode = new QLineEdit(conf()->get(Config::solanaNode).toString(), solServers);
    solNode->setPlaceholderText("Public nodes (e.g. http://umbrel.local:8899)");
    solNode->setClearButtonEnabled(true);
    solForm->addRow("Solana node:", solNode);
    connect(solNode, &QLineEdit::editingFinished, this, [this, solNode] {
        const QString text = solNode->text().trimmed();
        const QUrl url(text);
        // Encrypted, except for an .onion address or the local network.
        const bool plainOk = url.host().endsWith(".onion") || Utils::isLocalUrl(url);
        if (!text.isEmpty() && (!url.isValid() || url.host().isEmpty()
                                || !(url.scheme() == "https" || (url.scheme() == "http" && plainOk)))) {
            Utils::showError(this, "Invalid address",
                             "Use https://… (http:// only for an .onion address or a machine on your local network).");
            return;
        }
        if (conf()->get(Config::solanaNode).toString() != text) {
            conf()->set(Config::solanaNode, text);
            emit coinServersChanged();
        }
    });
    solLayout->addLayout(solForm);
    auto *solHelp = new QLabel("Your node's JSON-RPC address, usually port 8899. In Tor mode with \"onion services "
                               "only\", Solana works only with an .onion address here.", solServers);
    solHelp->setWordWrap(true);
    solHelp->setStyleSheet("color: gray;");
    solLayout->addWidget(solHelp);
    solLayout->addStretch();
    ui->tabWidget_network->addTab(solServers, "Solana");

    // Biscuit: the user's own Tron node (java-tron's HTTP API).
    auto *trxServers = new QWidget(this);
    auto *trxLayout = new QVBoxLayout(trxServers);
    auto *trxIntro = new QLabel("By default Biscuit uses public Tron nodes for the balance and sending. Set your own "
                                "node and Biscuit uses only it. The history still comes from TronGrid's public API: "
                                "a node does not index it.", trxServers);
    trxIntro->setWordWrap(true);
    trxLayout->addWidget(trxIntro);
    auto *trxForm = new QFormLayout;
    auto *trxNode = new QLineEdit(conf()->get(Config::tronNode).toString(), trxServers);
    trxNode->setPlaceholderText("Public nodes (e.g. http://umbrel.local:8090)");
    trxNode->setClearButtonEnabled(true);
    trxForm->addRow("Tron node:", trxNode);
    connect(trxNode, &QLineEdit::editingFinished, this, [this, trxNode] {
        const QString text = trxNode->text().trimmed();
        const QUrl url(text);
        // Encrypted, except for an .onion address or the local network.
        const bool plainOk = url.host().endsWith(".onion") || Utils::isLocalUrl(url);
        if (!text.isEmpty() && (!url.isValid() || url.host().isEmpty()
                                || !(url.scheme() == "https" || (url.scheme() == "http" && plainOk)))) {
            Utils::showError(this, "Invalid address",
                             "Use https://… (http:// only for an .onion address or a machine on your local network).");
            return;
        }
        if (conf()->get(Config::tronNode).toString() != text) {
            conf()->set(Config::tronNode, text);
            emit coinServersChanged();
        }
    });
    trxLayout->addLayout(trxForm);
    auto *trxHelp = new QLabel("Your node's HTTP API address, usually port 8090. Biscuit checks that it is on Tron's "
                               "main network before using it.", trxServers);
    trxHelp->setWordWrap(true);
    trxHelp->setStyleSheet("color: gray;");
    trxLayout->addWidget(trxHelp);
    trxLayout->addStretch();
    ui->tabWidget_network->addTab(trxServers, "Tron");

    // Websocket
    // [Obtain third-party data]
    // Biscuit: Enabled, Tor only (through Tor even outside Tor mode, like
    // Cake Wallet's Fiat API setting) or Disabled.
    enum { DataEnabled, DataTorOnly, DataDisabled };
    const int dataMode = conf()->get(Config::disableWebsocket).toBool() ? DataDisabled
                       : conf()->get(Config::dataTorOnly).toBool() ? DataTorOnly : DataEnabled;
    ui->combo_thirdPartyData->setCurrentIndex(dataMode);
    ui->combo_thirdPartyData->setToolTip("Tor only: fetched through Tor even when Tor mode is off. "
                                         "Disabled: balances are shown in crypto only.");
    connect(ui->combo_thirdPartyData, &QComboBox::currentIndexChanged, [this](int index){
        const bool torBefore = dataThroughTor();
        conf()->set(Config::disableWebsocket, index == DataDisabled);
        conf()->set(Config::dataTorOnly, index == DataTorOnly);
        if (dataThroughTor() != torBefore) {
            emit proxySettingsChanged();   // starts or stops our Tor, reroutes the data
        }
        this->enableWebsocket(index != DataDisabled);
    });

    // Overview
    ui->checkBox_offlineMode->setChecked(conf()->get(Config::offlineMode).toBool());
    connect(ui->checkBox_offlineMode, &QCheckBox::toggled, [this](bool checked){
        conf()->set(Config::offlineMode, checked);
        emit offlineMode(checked);
        this->enableWebsocket(!checked);
    });
}

void Settings::setupStorageTab() {
    // Paths
    ui->lineEdit_defaultWalletDir->setText(conf()->get(Config::walletDirectory).toString());
    ui->lineEdit_configDir->setText(Config::defaultConfigDir().path());
    ui->lineEdit_applicationDir->setText(Utils::applicationPath());

    bool portableMode = Utils::isPortableMode();
    if (portableMode) {
        ui->btn_browseDefaultWalletDir->setDisabled(true);
        ui->btn_browseDefaultWalletDir->setToolTip("Portable Mode enabled");
    }

    connect(ui->btn_browseDefaultWalletDir, &QPushButton::clicked, [this]{
        QString walletDirOld = conf()->get(Config::walletDirectory).toString();
        QString walletDir = QFileDialog::getExistingDirectory(this, "Select wallet directory ", walletDirOld, QFileDialog::ShowDirsOnly);
        if (walletDir.isEmpty())
            return;
        conf()->set(Config::walletDirectory, walletDir);
        ui->lineEdit_defaultWalletDir->setText(walletDir);
    });

    connect(ui->btn_openWalletDir, &QPushButton::clicked, []{
        QDesktopServices::openUrl(QUrl::fromLocalFile(conf()->get(Config::walletDirectory).toString()));
    });

    connect(ui->btn_openConfigDir, &QPushButton::clicked, []{
        QDesktopServices::openUrl(QUrl::fromLocalFile(Config::defaultConfigDir().path()));
    });

    ui->frame_portableMode->setVisible(portableMode);

    // Logging
    // [Write log files to disk]
    ui->checkBox_enableLogging->setChecked(!conf()->get(Config::disableLogging).toBool());
    connect(ui->checkBox_enableLogging, &QCheckBox::toggled, [](bool toggled){
        conf()->set(Config::disableLogging, !toggled);
        WalletManager::instance()->setLogLevel(toggled ? conf()->get(Config::logLevel).toInt() : -1);
    });

    // [Log level]
    ui->comboBox_logLevel->setCurrentIndex(conf()->get(Config::logLevel).toInt());
    connect(ui->comboBox_logLevel, QOverload<int>::of(&QComboBox::currentIndexChanged), [](int index){
       conf()->set(Config::logLevel, index);
       if (!conf()->get(Config::disableLogging).toBool()) {
           WalletManager::instance()->setLogLevel(index);
       }
    });

    // [Write stack trace to disk on crash]
    ui->checkBox_writeStackTraceToDisk->setChecked(conf()->get(Config::writeStackTraceToDisk).toBool());
    connect(ui->checkBox_writeStackTraceToDisk, &QCheckBox::toggled, [](bool toggled){
       conf()->set(Config::writeStackTraceToDisk, toggled);
    });

    // [Open log file]
    connect(ui->btn_openLogFile, &QPushButton::clicked, []{
        QDesktopServices::openUrl(QUrl::fromLocalFile(Config::defaultConfigDir().path() + "/libwallet.log"));
    });

    // Misc
    // [Save recently opened wallet to config file]
    ui->checkBox_writeRecentlyOpened->setChecked(conf()->get(Config::writeRecentlyOpenedWallets).toBool());
    connect(ui->checkBox_writeRecentlyOpened, &QCheckBox::toggled, [](bool toggled){
       conf()->set(Config::writeRecentlyOpenedWallets, toggled);
       if (!toggled) {
           conf()->set(Config::recentlyOpenedWallets, {});
       }
    });
}

void Settings::setupDisplayTab() {
    // [Hide balance]
    ui->checkBox_hideBalance->setChecked(conf()->get(Config::hideBalance).toBool());
    connect(ui->checkBox_hideBalance, &QCheckBox::toggled, [this](bool toggled){
        conf()->set(Config::hideBalance, toggled);
        emit updateBalance();
    });

    // [Hide update notifications]
    ui->checkBox_hideUpdateNotifications->setChecked(conf()->get(Config::hideUpdateNotifications).toBool());
    connect(ui->checkBox_hideUpdateNotifications, &QCheckBox::toggled, [this](bool toggled){
        conf()->set(Config::hideUpdateNotifications, toggled);
        emit hideUpdateNotifications(toggled);
    });

    // [Hide transaction notifications]
    ui->checkBox_hideTransactionNotifications->setChecked(conf()->get(Config::hideNotifications).toBool());
    connect(ui->checkBox_hideTransactionNotifications, &QCheckBox::toggled, [](bool toggled){
        conf()->set(Config::hideNotifications, toggled);
    });

    // [Warn before opening external link]
    ui->checkBox_warnOnExternalLink->setChecked(conf()->get(Config::warnOnExternalLink).toBool());
    connect(ui->checkBox_warnOnExternalLink, &QCheckBox::clicked, this, [this]{
        bool state = ui->checkBox_warnOnExternalLink->isChecked();
        conf()->set(Config::warnOnExternalLink, state);
    });

    // [Lock wallet on inactivity]
    ui->checkBox_lockOnInactivity->setChecked(conf()->get(Config::inactivityLockEnabled).toBool());
    ui->spinBox_lockOnInactivity->setValue(conf()->get(Config::inactivityLockTimeout).toInt());
    connect(ui->checkBox_lockOnInactivity, &QCheckBox::toggled, [](bool toggled){
        conf()->set(Config::inactivityLockEnabled, toggled);
    });
    connect(ui->spinBox_lockOnInactivity, QOverload<int>::of(&QSpinBox::valueChanged), [](int value){
        conf()->set(Config::inactivityLockTimeout, value);
    });

    // [Lock wallet on minimize]
    ui->checkBox_lockOnMinimize->setChecked(conf()->get(Config::lockOnMinimize).toBool());
    connect(ui->checkBox_lockOnMinimize, &QCheckBox::toggled, [](bool toggled){
        conf()->set(Config::lockOnMinimize, toggled);
    });

    // [Show tray icon]
    ui->checkBox_showTrayIcon->setChecked(conf()->get(Config::showTrayIcon).toBool());
    connect(ui->checkBox_showTrayIcon, &QCheckBox::toggled, [this](bool toggled) {
        conf()->set(Config::showTrayIcon, toggled);
        ui->checkBox_minimizeToTray->setEnabled(toggled);
        emit showTrayIcon(toggled);
    });

    // [Hide window to system tray when minimized]
    ui->checkBox_minimizeToTray->setEnabled(ui->checkBox_showTrayIcon->isChecked());
    ui->checkBox_minimizeToTray->setChecked(conf()->get(Config::minimizeToTray).toBool());
    connect(ui->checkBox_minimizeToTray, &QCheckBox::toggled, [this](bool toggled) {
        conf()->set(Config::minimizeToTray, toggled);
    });
}

void Settings::setupMemoryTab() {
    // Nothing here, yet
}

void Settings::setupTransactionsTab() {
    // [Multibroadcast outgoing transactions]
    ui->checkBox_multibroadcast->setChecked(conf()->get(Config::multiBroadcast).toBool());
    connect(ui->checkBox_multibroadcast, &QCheckBox::toggled, [](bool toggled){
        conf()->set(Config::multiBroadcast, toggled);
    });
    connect(ui->btn_multibroadcast, &QPushButton::clicked, [this]{
        Utils::showInfo(this, "Multibroadcasting", "Multibroadcasting relays outgoing transactions to all nodes in your node list. This may improve transaction relay speed and reduces the chance of your transaction failing.");
    });

    // Hide unimplemented settings
    ui->checkBox_alwaysOpenAdvancedTxDialog->hide();
    ui->checkBox_requirePasswordToSpend->hide();

    // [Manual fee-tier selection]
    ui->checkBox_manualFeeTierSelection->setChecked(conf()->get(Config::manualFeeTierSelection).toBool());
    connect(ui->checkBox_manualFeeTierSelection, &QCheckBox::toggled, [this](bool toggled){
        if (toggled) {
            auto result = QMessageBox::question(this, "Privacy warning", "Using a non-automatic fee makes your transactions stick out and harms your privacy.\n\nAre you sure you want to enable manual fee-tier selection?");
            if (result == QMessageBox::No) {
                ui->checkBox_manualFeeTierSelection->setChecked(false);
                return;
            }

        }

        conf()->set(Config::manualFeeTierSelection, toggled);
        emit manualFeeSelectionEnabled(toggled);
    });

    ui->checkBox_subtractFeeFromAmount->setChecked(conf()->get(Config::subtractFeeFromAmount).toBool());
    connect(ui->checkBox_subtractFeeFromAmount, &QCheckBox::toggled, [this](bool toggled){
        conf()->set(Config::subtractFeeFromAmount, toggled);
        emit subtractFeeFromAmountEnabled(toggled);
    });
}

void Settings::setupPluginsTab() {
    connect(ui->pluginWidget, &PluginWidget::pluginConfigured, [this](const QString &id) {
       emit pluginConfigured(id);
    });
}

void Settings::setupMiscTab() {
    // [Block explorer]
    ui->blockExplorerConfigureWidget->setup("Block explorers", Config::blockExplorers, Config::blockExplorer, {"%txid%"});
}

void Settings::onProxySettingsChanged() {
    ui->closeButton->addButton(QDialogButtonBox::Apply);
    connect(ui->closeButton->button(QDialogButtonBox::Apply), &QAbstractButton::clicked, [this](){
        ui->proxyWidget->setProxySettings();
        m_nodes->updateModels();
        emit proxySettingsChanged();
        ui->closeButton->removeButton(ui->closeButton->button(QDialogButtonBox::Apply));
    });
}

void Settings::showNetworkProxyTab() {
    this->setSelection(Settings::Pages::NETWORK);
    ui->tabWidget_network->setCurrentIndex(1);
}

void Settings::setupThemeComboBox() {
#if defined(Q_OS_WIN)
    m_themes.removeOne("Breeze/Dark");
    m_themes.removeOne("Breeze/Light");
#elif defined(Q_OS_MAC)
    m_themes.removeOne("QDarkStyle");
#endif

    ui->comboBox_theme->insertItems(0, m_themes);
}

void Settings::setSelection(int index) {
    ui->selector->setCurrentRow(index);
}

void Settings::enableWebsocket(bool enabled) {
    if (enabled && !conf()->get(Config::offlineMode).toBool() && !conf()->get(Config::disableWebsocket).toBool()) {
        websocketNotifier()->websocketClient->restart();
    } else {
        websocketNotifier()->websocketClient->stop();
    }
    ui->nodeWidget->onWebsocketStatusChanged();
    emit websocketStatusChanged(enabled);
}

Settings::~Settings() = default;