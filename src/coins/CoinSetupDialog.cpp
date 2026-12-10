// SPDX-License-Identifier: BSD-3-Clause
// SPDX-FileCopyrightText: The Biscuit developers

#include "CoinSetupDialog.h"

#include <algorithm>

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRandomGenerator>
#include <QStackedWidget>
#include <QVBoxLayout>
#include <QtMath>

#include "Bip39.h"
#include "CoinParams.h"
#include "CoinSendController.h"
#include "CoinVault.h"
#include "utils/Utils.h"

namespace biscuit::coins {

namespace {
    QString numberedWords(const QString &mnemonic) {
        const QStringList words = mnemonic.split(' ');
        QStringList rows;
        const int perRow = 4;
        for (int i = 0; i < words.size(); i += perRow) {
            QStringList row;
            for (int j = i; j < std::min<int>(i + perRow, words.size()); ++j) {
                row << QString("%1. %2").arg(j + 1, 2).arg(words.at(j), -10);
            }
            rows << row.join("   ");
        }
        return rows.join('\n');
    }
}

QPlainTextEdit *seedWordsView(const QString &mnemonic, QWidget *parent) {
    const QString words = numberedWords(mnemonic);
    auto *view = new QPlainTextEdit(words, parent);
    view->setReadOnly(true);
    // The fixed-width font (Menlo on macOS), and never wrapped: the view is
    // as wide as the longest row, so every row keeps its 4 words.
    view->setFont(Utils::getMonospaceFont());
    view->setLineWrapMode(QPlainTextEdit::NoWrap);
    view->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    int widest = 0;
    for (const QString &row : words.split('\n')) {
        widest = std::max(widest, view->fontMetrics().horizontalAdvance(row));
    }
    const int margins = 2 * (view->frameWidth() + qCeil(view->document()->documentMargin())) + 4;
    view->setMinimumWidth(widest + margins);
    view->setMaximumHeight(view->fontMetrics().lineSpacing() * 7);
    return view;
}

QList<int> randomWordIndexes(int wordCount, int count) {
    QList<int> indexes;
    while (indexes.size() < count) {
        const int i = QRandomGenerator::global()->bounded(wordCount);
        if (!indexes.contains(i)) indexes << i;
    }
    std::sort(indexes.begin(), indexes.end());
    return indexes;
}

CoinSetupDialog::CoinSetupDialog(CoinVault *vault, Mode mode, const CoinParams &addTo, QWidget *parent)
    : CoinSetupDialog(vault, mode, parent, {&addTo}, &addTo)
{
}

CoinSetupDialog::CoinSetupDialog(CoinVault *vault, Mode mode, QWidget *parent, const QList<const CoinParams *> &coins,
                                 const CoinParams *addTo)
    : QDialog(parent)
    , m_vault(vault)
    , m_mode(mode)
    , m_coins(coins)
    , m_addTo(addTo)
{
    if (m_addTo) {
        setWindowTitle(mode == Mode::Create ? QString("New %1 wallet").arg(m_addTo->name)
                                            : QString("Add a %1 wallet").arg(m_addTo->name));
    } else {
        setWindowTitle(mode == Mode::Create ? QString("New %1 seed").arg(coinsText()) : QString("Restore %1").arg(coinsText()));
    }
    auto *layout = new QVBoxLayout(this);
    m_pages = new QStackedWidget(this);
    layout->addWidget(m_pages);

    m_error = new QLabel(this);
    m_error->setStyleSheet("color: #c0392b;");
    m_error->setWordWrap(true);
    layout->addWidget(m_error);

    auto *buttons = new QDialogButtonBox(this);
    buttons->addButton(QDialogButtonBox::Cancel);
    m_btnNext = buttons->addButton("Next", QDialogButtonBox::AcceptRole);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_btnNext, &QPushButton::clicked, this, &CoinSetupDialog::next);

    if (mode == Mode::Create) {
        m_mnemonic = bip39::generateMnemonic(12);
        m_checkIndexes = randomWordIndexes(12, 3);
        m_pages->addWidget(pageShowWords());
        m_pages->addWidget(pageVerifyWords());
    } else {
        m_pages->addWidget(pageRestore());
    }
    if (!m_addTo) {
        m_pages->addWidget(pagePassword());   // an added wallet uses the open vault
    } else if (m_pages->count() == 1) {
        m_btnNext->setText("Add");
    }
    resize(560, sizeHint().height());
}

CoinSetupDialog::~CoinSetupDialog() {
    m_mnemonic.fill(QChar(' '));
    m_mnemonic.clear();
}

QWidget *CoinSetupDialog::pageShowWords() {
    auto *page = new QWidget(this);
    auto *l = new QVBoxLayout(page);
    auto *intro = new QLabel(QString("Write these 12 words on paper, in order, and keep them offline. They are the only "
                                     "way to recover your %1 if this computer is lost. Anyone who has "
                                     "them can take your coins.").arg(coinsText()), page);
    intro->setWordWrap(true);
    l->addWidget(intro);
    if (m_addTo) addNameField(page, l);
    l->addWidget(seedWordsView(m_mnemonic, page));
    QString noteText = m_addTo ? QString("This seed is separate from your other seeds: back it up too.")
                               : QString("This seed is separate from your Monero seed: back up both.");
    QList<const CoinParams *> later;
    for (const CoinParams *params : walletCoins()) {
        if (!m_addTo && !m_coins.contains(params)) later << params;
    }
    if (!later.isEmpty()) {
        noteText += QString(" If you add %1 later, it will use these same words.").arg(coinNames(later));
    }
    auto *note = new QLabel(noteText, page);
    note->setWordWrap(true);
    l->addWidget(note);
    m_checkWritten = new QCheckBox("I have written down these 12 words", page);
    l->addWidget(m_checkWritten);
    return page;
}

QWidget *CoinSetupDialog::pageVerifyWords() {
    auto *page = new QWidget(this);
    auto *l = new QVBoxLayout(page);
    auto *intro = new QLabel("To make sure your backup is correct, type these words from your paper.", page);
    intro->setWordWrap(true);
    l->addWidget(intro);
    auto *form = new QFormLayout;
    for (int index : m_checkIndexes) {
        auto *line = new QLineEdit(page);
        line->setMaximumWidth(200);
        form->addRow(QString("Word %1").arg(index + 1), line);
        m_checkLines << line;
    }
    l->addLayout(form);
    l->addStretch();
    return page;
}

QWidget *CoinSetupDialog::pageRestore() {
    auto *page = new QWidget(this);
    auto *l = new QVBoxLayout(page);
    auto *intro = new QLabel("Enter your 12 or 24 words (BIP39). Seeds from Electrum-format, Monero or other "
                             "non-BIP39 wallets are not supported.", page);
    intro->setWordWrap(true);
    l->addWidget(intro);
    if (m_addTo) {
        auto *note = new QLabel(m_addTo->ethereum
            ? QString("The first address of this seed (m/44'/60'/0'/0/0), as in MetaMask and most Ethereum wallets.")
            : m_addTo->solana
            ? QString("The first address of this seed (m/44'/501'/0'/0'), as in Phantom, Solflare and most Solana wallets.")
            : m_addTo->tron
            ? QString("The first address of this seed (m/44'/195'/0'/0/0), as in TronLink, Trust Wallet and most Tron wallets.")
            : m_addTo->legacy
            ? QString("The addresses of this seed on m/44'/3'/0' (D…), as in Cake Wallet, Trezor and most Dogecoin wallets.")
            : QString("Biscuit uses native SegWit addresses (%1, BIP84), like most recent wallets. "
                      "Coins on older address types of this seed are not shown.")
                  .arg(*m_addTo == coins::bitcoin() ? "bc1q…" : "ltc1q…"), page);
        note->setWordWrap(true);
        note->setStyleSheet("color: gray;");
        l->addWidget(note);
        addNameField(page, l);
    }
    m_restorePage = page;
    m_restoreWords = new QPlainTextEdit(page);
    m_restoreWords->setPlaceholderText("word1 word2 word3 …");
    m_restoreWords->setMaximumHeight(m_restoreWords->fontMetrics().lineSpacing() * 5);
    l->addWidget(m_restoreWords);
    auto *form = new QFormLayout;
    m_passphrase = new QLineEdit(page);
    m_passphrase->setPlaceholderText("Only if you used one (\"25th word\")");
    form->addRow("Passphrase", m_passphrase);
    l->addLayout(form);
    l->addStretch();
    return page;
}

void CoinSetupDialog::addNameField(QWidget *page, QVBoxLayout *layout) {
    auto *form = new QFormLayout;
    m_name = new QLineEdit(m_vault->nextName(*m_addTo), page);
    m_name->setMaximumWidth(260);
    form->addRow("Name", m_name);
    layout->addLayout(form);
}

QString CoinSetupDialog::coinsText() const {
    return m_addTo ? m_addTo->name : coinNames(m_coins);
}

QWidget *CoinSetupDialog::pagePassword() {
    auto *page = new QWidget(this);
    auto *l = new QVBoxLayout(page);
    auto *intro = new QLabel(QString("Enter the password of this wallet. Your %1 seed is encrypted with it.").arg(coinsText()), page);
    intro->setWordWrap(true);
    l->addWidget(intro);
    auto *form = new QFormLayout;
    m_password = new QLineEdit(page);
    m_password->setEchoMode(QLineEdit::Password);
    m_password->setMaximumWidth(320);
    form->addRow("Password", m_password);
    l->addLayout(form);
    l->addStretch();
    return page;
}

void CoinSetupDialog::next() {
    m_error->clear();
    QWidget *current = m_pages->currentWidget();
    const bool lastPage = m_pages->currentIndex() == m_pages->count() - 1;

    if (m_mode == Mode::Create && m_pages->currentIndex() == 0) {
        if (!m_checkWritten->isChecked()) {
            m_error->setText("Write down the 12 words first.");
            return;
        }
    } else if (m_mode == Mode::Create && m_pages->currentIndex() == 1) {
        const QStringList words = m_mnemonic.split(' ');
        for (int i = 0; i < m_checkIndexes.size(); ++i) {
            if (m_checkLines.at(i)->text().trimmed().toLower() != words.at(m_checkIndexes.at(i))) {
                m_error->setText(QString("Word %1 does not match. Check your paper backup.").arg(m_checkIndexes.at(i) + 1));
                return;
            }
        }
    } else if (m_mode == Mode::Restore && current == m_restorePage) {
        const QString words = m_restoreWords->toPlainText();
        if (!bip39::isValidMnemonic(words)) {
            m_error->setText("These words are not a valid BIP39 seed (check spelling, order and the number of words).");
            return;
        }
        m_mnemonic = bip39::normalizeMnemonic(words);
    }

    if (lastPage) {
        finish();
        return;
    }
    m_pages->setCurrentIndex(m_pages->currentIndex() + 1);
    if (m_pages->currentIndex() == m_pages->count() - 1) {
        if (m_addTo) {
            m_btnNext->setText("Add");
        } else {
            m_btnNext->setText(m_mode == Mode::Create ? "Create" : "Restore");
            m_password->setFocus();
        }
    }
}

void CoinSetupDialog::finish() {
    m_btnNext->setEnabled(false);
    m_error->setText("Encrypting…");
    QCoreApplication::processEvents();

    QString error;
    const QString passphrase = m_passphrase ? m_passphrase->text() : QString();
    bool ok = false;
    if (m_addTo) {
        ok = m_vault->addWallet(*m_addTo, m_name->text(), m_mnemonic, passphrase, &error);
    } else {
        ok = m_vault->setUp(m_mnemonic, passphrase, m_password->text(), m_coins, &error);
        m_password->clear();
    }
    m_btnNext->setEnabled(true);
    if (!ok) {
        m_error->setText(error);
        return;
    }
    accept();
}

bool addCoinToWallet(CoinVault *vault, const CoinParams &params, QWidget *parent) {
    if (!vault) {
        return false;
    }
    if (!vault->exists()) {
        QMessageBox box(parent);
        box.setWindowTitle(QString("Add %1").arg(params.name));
        box.setIcon(QMessageBox::Information);
        box.setText(QString("Add %1 to this wallet?").arg(params.name));
        box.setInformativeText(QString("%1 uses its own 12 words (BIP39), separate from your Monero seed and compatible "
                                       "with other %1 wallets. Create a new seed, or restore one you already have.")
                               .arg(params.name));
        auto *create = box.addButton("Create new seed", QMessageBox::AcceptRole);
        auto *restore = box.addButton("Restore from seed", QMessageBox::AcceptRole);
        box.addButton(QMessageBox::Cancel);
        box.exec();
        if (box.clickedButton() != create && box.clickedButton() != restore) {
            return false;
        }
        CoinSetupDialog(vault, box.clickedButton() == create ? CoinSetupDialog::Mode::Create : CoinSetupDialog::Mode::Restore,
                        QList<const CoinParams *>{&params}, parent).exec();
        return vault->hasCoin(params);
    }
    if (!vault->isUnlocked()) {
        bool ok = false;
        const QString password = QInputDialog::getText(parent, params.name, "Password of this wallet:",
                                                       QLineEdit::Password, {}, &ok);
        if (!ok) {
            return false;
        }
        QString error;
        if (!vault->unlock(password, &error)) {
            QMessageBox::warning(parent, params.name, error);
            return false;
        }
    }
    if (vault->hasCoin(params)) {
        return true;
    }
    QMessageBox box(parent);
    box.setWindowTitle(QString("Add %1").arg(params.name));
    box.setIcon(QMessageBox::Question);
    box.setText(QString("Add %1 to this wallet?").arg(params.name));
    const QString mainCoins = vault->mainSeedCoinsText();
    box.setInformativeText((mainCoins.isEmpty()
        ? QString("It uses the 12 words written down when the first coin was added to this wallet.")
        : QString("It uses the same 12 words as your %1, so your paper backup already covers it.").arg(mainCoins))
        + QString("\n\nOr give %1 its own 12 words: a new seed to write down, or one you already have.").arg(params.name));
    auto *add = box.addButton(QString("Add %1").arg(params.name), QMessageBox::AcceptRole);
    // To check the paper backup before relying on it (asks the password).
    auto *show = box.addButton("Show the 12 words…", QMessageBox::ActionRole);
    auto *own = box.addButton("Use other words…", QMessageBox::ActionRole);
    box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(add);
    for (box.exec(); box.clickedButton() == show; box.exec()) {
        showCoinSeed(vault, parent);
    }
    if (box.clickedButton() == own) {
        // Its own seed: an extra wallet of the coin, the only one it has.
        QMessageBox choice(parent);
        choice.setWindowTitle(QString("Add %1").arg(params.name));
        choice.setIcon(QMessageBox::Question);
        choice.setText(QString("Which 12 words for %1?").arg(params.name));
        choice.setInformativeText("A new seed has its own paper backup, separate from the other coins of this "
                                  "wallet. Or restore the words of a wallet you already have.");
        auto *create = choice.addButton("Create new seed", QMessageBox::AcceptRole);
        auto *restore = choice.addButton("Restore from seed", QMessageBox::AcceptRole);
        choice.addButton(QMessageBox::Cancel);
        choice.exec();
        if (choice.clickedButton() != create && choice.clickedButton() != restore) {
            return false;
        }
        CoinSetupDialog(vault, choice.clickedButton() == create ? CoinSetupDialog::Mode::Create : CoinSetupDialog::Mode::Restore,
                        params, parent).exec();
        return vault->hasCoin(params);
    }
    if (box.clickedButton() != add) {
        return false;
    }
    QString error;
    if (!vault->addCoin(params, &error)) {
        QMessageBox::warning(parent, QString("Add %1").arg(params.name), error);
        return false;
    }
    return true;
}

QString assetLabel(const QString &ticker) {
    const CoinParams *params = coinOfTicker(ticker);
    if (!params) {
        return ticker;
    }
    if (params->ticker == ticker) {
        return params->name;
    }
    const AssetInfo *asset = assetInfo(ticker);
    return asset ? QString("%1 (on %2)").arg(asset->symbol, asset->network) : ticker;
}

namespace {
    // Asks the password if the file is locked: which assets it holds is
    // encrypted too. False if cancelled or wrong.
    bool unlockForAsset(CoinVault *vault, const QString &title, QWidget *parent) {
        if (!vault->exists() || vault->isUnlocked()) {
            return true;
        }
        bool ok = false;
        const QString password = QInputDialog::getText(parent, title, "Password of this wallet:", QLineEdit::Password, {}, &ok);
        if (!ok) {
            return false;
        }
        QString error;
        if (!vault->unlock(password, &error)) {
            QMessageBox::warning(parent, title, error);
            return false;
        }
        return true;
    }

    // What a USDT send costs on Tron (2026): in money when the price is known.
    QString tronUsdtFeeText() {
        const QString low = fiatAmount("TRX", "6.5"), high = fiatAmount("TRX", "13");
        return low.isEmpty() || high.isEmpty()
               ? QString("about 7 TRX, or 13 TRX if the recipient has no USDT yet")
               : QString("about %1 (6.5 TRX), or %2 (13 TRX) if the recipient has no USDT yet").arg(low, high);
    }

    // A network offered for an asset: its name, the name exchanges give it,
    // and what choosing it means.
    struct NetworkChoice {
        QString name;
        QString fee;
        QString details;
    };
    NetworkChoice networkChoice(const AssetInfo &asset) {
        if (asset.coin->tron) {
            return {"Tron (TRC-20)", QString("Sending costs %1.").arg(tronUsdtFeeText()),
                    "Accepted almost everywhere. Fees are paid in TRX, from your Tron wallet (T… address)."};
        }
        if (asset.network == eth::arbitrumOne().name) {
            return {"Arbitrum One", "Sending costs less than a cent.",
                    asset.symbol == "ETH" ? QString("Pays the fees of USDT and USDC on Arbitrum. Same address as Ethereum (0x…).")
                                          : QString("Not every exchange or shop accepts it. Fees are paid in ETH on Arbitrum, "
                                                    "from your Ethereum wallet (0x… address).")};
        }
        return {"Ethereum (ERC-20)", "Sending usually costs a few cents, more when the network is busy.",
                "Accepted almost everywhere. Fees are paid in ETH, from your Ethereum wallet (0x… address)."};
    }
}

bool addAssetGroupToWallet(CoinVault *vault, const QString &symbol, QWidget *parent) {
    if (!vault) {
        return false;
    }
    if (symbol == ethereum().ticker || !eth::assetSymbols().contains(symbol)) {
        return addAssetToWallet(vault, symbol, parent);
    }
    if (!unlockForAsset(vault, symbol, parent)) {
        return false;
    }
    // The networks not shown yet: the user ticks the one the sender uses.
    QList<const AssetInfo *> missing;
    for (const AssetInfo *asset : assetsOfTab(symbol)) {
        if (vault->assetState(asset->id) != CoinVault::CoinState::Ready) missing << asset;
    }
    if (missing.isEmpty()) {
        return true;
    }
    QDialog dialog(parent);
    dialog.setWindowTitle(QString("Add %1").arg(symbol));
    dialog.setMinimumWidth(480);
    auto *layout = new QVBoxLayout(&dialog);
    auto *title = new QLabel(QString("Add %1 to this wallet?").arg(symbol), &dialog);
    title->setWordWrap(true);
    layout->addWidget(title);
    auto *intro = new QLabel(QString("%1 exists on several networks. Tick the one you will receive it on: when "
                                     "withdrawing from an exchange, choose that same network. You can add another "
                                     "network later, in the %1 tab.").arg(symbol), &dialog);
    intro->setWordWrap(true);
    layout->addWidget(intro);
    QList<QPair<QCheckBox *, QString>> checks;
    for (const AssetInfo *asset : missing) {
        const NetworkChoice choice = networkChoice(*asset);
        auto *check = new QCheckBox(choice.name, &dialog);
        QFont bold = check->font();
        bold.setBold(true);
        check->setFont(bold);
        layout->addSpacing(6);
        layout->addWidget(check);
        // Under the name, in line with it.
        auto *about = new QLabel(choice.fee + "\n" + choice.details, &dialog);
        about->setWordWrap(true);
        about->setIndent(0);
        about->setContentsMargins(18, 0, 0, 0);
        layout->addWidget(about);
        checks.append({check, asset->id});
    }
    auto *note = new QLabel(QString("%1 sent on a network not added here does not show in Biscuit.").arg(symbol), &dialog);
    note->setWordWrap(true);
    note->setStyleSheet("color: gray;");
    layout->addSpacing(6);
    layout->addWidget(note);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &dialog);
    auto *add = buttons->addButton(QString("Add %1").arg(symbol), QDialogButtonBox::AcceptRole);
    add->setEnabled(false);   // a network must be chosen, never guessed
    for (const auto &[check, id] : checks) {
        QObject::connect(check, &QCheckBox::toggled, &dialog, [add, checks] {
            add->setEnabled(std::any_of(checks.begin(), checks.end(), [](const auto &c) { return c.first->isChecked(); }));
        });
    }
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    if (dialog.exec() != QDialog::Accepted) {
        return false;
    }
    QStringList ids;
    for (const auto &[check, id] : checks) {
        if (check->isChecked()) ids << id;
    }
    // The wallets that hold the networks chosen: Ethereum's, Tron's.
    for (const CoinParams *coin : {&ethereum(), &tronCoin()}) {
        const bool needed = std::any_of(ids.begin(), ids.end(), [coin](const QString &id) {
            const AssetInfo *a = assetInfo(id);
            return a && a->coin == coin;
        });
        if (needed && !vault->hasCoin(*coin) && !addCoinToWallet(vault, *coin, parent)) {
            return false;
        }
    }
    QString error;
    if (!vault->setAssetsEnabled(ids, true, &error)) {
        QMessageBox::warning(parent, QString("Add %1").arg(symbol), error);
        return false;
    }
    return true;
}

bool confirmRemoveAssets(CoinVault *vault, const QStringList &assetIds, QWidget *parent) {
    if (!vault || assetIds.isEmpty()) {
        return false;
    }
    const AssetInfo *first = assetInfo(assetIds.first());
    if (!first) {
        return false;
    }
    // One network ("USDT (Arbitrum)"), or the asset on all of them ("USDT").
    const QString name = assetIds.size() == 1 ? assetDisplayName(assetIds.first()) : first->symbol;
    QStringList held;
    bool onTron = false, onEthereum = false;
    for (const QString &id : assetIds) {
        const AssetInfo *asset = assetInfo(id);
        if (!asset) continue;
        (asset->coin->tron ? onTron : onEthereum) = true;
        const eth::u128 amount = vault->assetBalance(id);
        if (amount > 0) held << QString("%1 %2").arg(eth::formatAmount(amount, asset->decimals), assetDisplayName(id));
    }
    const QString wallets = onTron && onEthereum ? QString("Ethereum and Tron wallets")
                            : onTron ? QString("Tron wallets") : QString("Ethereum wallets");
    QString text = QString("%1 is no longer shown in this wallet. The %2 stay, and so does any %1 on "
                           "their addresses: add it again to see it.").arg(name, wallets);
    const bool arbitrumEth = std::any_of(assetIds.begin(), assetIds.end(), [](const QString &id) {
        const eth::Asset *a = eth::findAsset(id);
        return a && a->network == &eth::arbitrumOne() && a->symbol == "ETH";
    });
    if (arbitrumEth) {
        text += " USDT and USDC on Arbitrum, whose fees it pays, are no longer shown either.";
    }
    if (!held.isEmpty()) {
        text = QString("Your %1 hold %2. ").arg(wallets, held.join(", ")) + text;
    }
    QMessageBox box(parent);
    box.setWindowTitle(QString("Remove %1").arg(name));
    box.setIcon(QMessageBox::Question);
    box.setText(QString("Remove %1 from Biscuit?").arg(name));
    box.setInformativeText(text);
    box.setStandardButtons(QMessageBox::Yes | QMessageBox::Cancel);
    box.setDefaultButton(QMessageBox::Cancel);
    if (box.exec() != QMessageBox::Yes) {
        return false;
    }
    QString error;
    if (!vault->setAssetsEnabled(assetIds, false, &error)) {
        Utils::showError(parent, QString("Unable to remove %1").arg(name), error);
        return false;
    }
    return true;
}

bool addAssetToWallet(CoinVault *vault, const QString &ticker, QWidget *parent) {
    const CoinParams *params = coinOfTicker(ticker);
    if (!vault || !params) {
        return false;
    }
    if (params->ticker == ticker) {
        return addCoinToWallet(vault, *params, parent);
    }
    // A token: open the wallet first if it is locked, to know what is in it.
    if (!unlockForAsset(vault, ticker, parent)) {
        return false;
    }
    if (vault->assetState(ticker) == CoinVault::CoinState::Ready) {
        return true;
    }
    if (ticker == tronUsdtId) {
        // USDT on Tron: said in full too, with what it costs to send.
        const bool withTron = !vault->hasCoin(tronCoin());
        QMessageBox box(parent);
        box.setWindowTitle("Add USDT (Tron)");
        box.setIcon(QMessageBox::Information);
        box.setText(withTron ? QString("Add USDT on Tron? It uses your Tron wallet, which is added with it.")
                             : QString("Add USDT on Tron to this wallet?"));
        box.setInformativeText(QString(
            "USDT here is USDT on the Tron network (TRC-20), on the same address as your Tron wallet (T…).\n\n"
            "Network fees are paid in TRX, not in USDT: a send costs %1. This address "
            "needs some TRX before it can send USDT. Receiving costs nothing.\n\n"
            "Only receive USDT sent on the Tron network: when withdrawing from an exchange, choose TRC-20.").arg(tronUsdtFeeText()));
        auto *add = box.addButton("Add USDT (Tron)", QMessageBox::AcceptRole);
        box.addButton(QMessageBox::Cancel);
        box.setDefaultButton(add);
        box.exec();
        if (box.clickedButton() != add) {
            return false;
        }
        if (withTron && !addCoinToWallet(vault, tronCoin(), parent)) {
            return false;
        }
        QString error;
        if (!vault->setTokenEnabled(ticker, true, &error)) {
            QMessageBox::warning(parent, "Add USDT (Tron)", error);
            return false;
        }
        return true;
    }
    // What a token or Arbitrum means, before it is added: always said.
    const eth::Asset *asset = eth::findAsset(ticker);
    const bool arbitrum = asset && asset->network == &eth::arbitrumOne();
    const QString name = eth::assetName(ticker);
    const QString symbol = asset ? asset->symbol : ticker;
    const bool withEthereum = !vault->hasCoin(ethereum());
    QMessageBox box(parent);
    box.setWindowTitle(QString("Add %1").arg(name));
    box.setIcon(QMessageBox::Information);
    box.setText(withEthereum ? QString("Add %1? It uses your Ethereum wallet, which is added with it.").arg(name)
                             : QString("Add %1 to this wallet?").arg(name));
    if (!arbitrum) {
        box.setInformativeText(QString(
            "%1 here is %1 on the Ethereum network (ERC-20), on the same address as your Ethereum wallet.\n\n"
            "Network fees are paid in ETH, not in %1: to send %1, this address needs a little ETH. A send usually "
            "costs a few cents (more when the network is busy), so a few dollars of ETH cover many sends.\n\n"
            "Only receive %1 sent on the Ethereum network: when withdrawing from an exchange, choose ERC-20. "
            "%1 sent on another network does not show here.")
            .arg(ticker));
    } else if (symbol == "ETH") {
        box.setInformativeText(
            "Arbitrum is a network built on Ethereum, where sends cost a fraction of a cent. ETH on Arbitrum is "
            "on the same address as your Ethereum wallet, with its own balance: it pays the network fees of USDT "
            "and USDC on Arbitrum.\n\n"
            "Only receive ETH sent on Arbitrum One: when withdrawing from an exchange, choose that network. "
            "ETH sent on Ethereum shows in your Ethereum balance instead.");
    } else {
        box.setInformativeText(QString(
            "Arbitrum is a network built on Ethereum, where sends cost a fraction of a cent. %1 on Arbitrum is "
            "on the same address as your Ethereum wallet, with its own balance.\n\n"
            "Network fees are paid in ETH on Arbitrum, which is added with it: to send %1, this address needs a "
            "little ETH on Arbitrum. One dollar of it covers many sends.\n\n"
            "Only receive %1 sent on Arbitrum One: when withdrawing from an exchange, choose that network. "
            "%1 sent on another network does not show here.").arg(symbol));
    }
    auto *add = box.addButton(QString("Add %1").arg(name), QMessageBox::AcceptRole);
    box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(add);
    box.exec();
    if (box.clickedButton() != add) {
        return false;
    }
    if (withEthereum && !addCoinToWallet(vault, ethereum(), parent)) {
        return false;
    }
    QString error;
    if (!vault->setTokenEnabled(ticker, true, &error)) {
        QMessageBox::warning(parent, QString("Add %1").arg(name), error);
        return false;
    }
    return true;
}

void showCoinSeed(CoinVault *vault, QWidget *parent, const QString &id) {
    // Which seed: the main one (Bitcoin and Litecoin), or an added wallet (one coin).
    const CoinParams *coin = nullptr;
    QString name;
    if (!id.isEmpty()) {
        for (const CoinParams *params : walletCoins()) {
            for (const auto &entry : vault->wallets(*params)) {
                if (entry.id == id && !entry.mainSeed) {
                    coin = params;
                    name = entry.name;
                }
            }
        }
    }

    bool ok = false;
    const QString password = QInputDialog::getText(parent, "Show seed", "Password of this wallet:",
                                                   QLineEdit::Password, {}, &ok);
    if (!ok) {
        return;
    }
    QString error;
    auto seed = vault->revealMnemonic(password, &error, coin ? id : QString());
    if (!seed) {
        QMessageBox::warning(parent, "Show seed", error);
        return;
    }

    QDialog dialog(parent);
    // No coin left on the main seed (only added wallets): still shown, as the shared seed.
    const QString mainCoins = vault->mainSeedCoinsText().isEmpty() ? QString("coins") : vault->mainSeedCoinsText();
    dialog.setWindowTitle(coin ? QString("Seed of \"%1\"").arg(name)
                               : vault->mainSeedCoinsText().isEmpty() ? QString("Shared seed") : QString("%1 seed").arg(mainCoins));
    auto *l = new QVBoxLayout(&dialog);
    auto *intro = new QLabel(coin ? QString("Never share these words. Anyone who has them can take the %1 in \"%2\".").arg(coin->name, name)
                                  : QString("Never share these words. Anyone who has them can take your %1.").arg(mainCoins), &dialog);
    intro->setWordWrap(true);
    l->addWidget(intro);
    l->addWidget(seedWordsView(seed->first, &dialog));
    if (!seed->second.isEmpty()) {
        l->addWidget(new QLabel("This seed also uses a passphrase.", &dialog));
    }
    QStringList pathText{"BIP39"};
    for (const CoinParams *params : coin ? QList<const CoinParams *>{coin} : vault->mainSeedCoins()) {
        // Bitcoin and Litecoin: native SegWit (BIP84). Ethereum: as MetaMask.
        pathText << (params->ethereum ? QString("Ethereum m/44'/60'/0'/0/0")
                     : params->solana ? QString("Solana m/44'/501'/0'/0'")
                     : params->tron   ? QString("Tron m/44'/195'/0'/0/0")
                                      : QString("%1 m/84'/%2'/0' (BIP84)").arg(params->name).arg(params->bip44CoinType));
    }
    auto *paths = new QLabel(pathText.join(" · "), &dialog);
    paths->setStyleSheet("color: gray;");
    l->addWidget(paths);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    l->addWidget(buttons);
    dialog.resize(560, dialog.sizeHint().height());
    dialog.exec();
    seed->first.fill(QChar(' '));
}


void addCoinSeedActions(QMenu *menu, CoinVault *vault, QWidget *parent) {
    const QString mainCoins = vault->mainSeedCoinsText();
    menu->addAction(mainCoins.isEmpty() ? QString("Shared seed (no coin uses it now)…") : QString("%1 seed…").arg(mainCoins),
                    parent, [vault, parent] { showCoinSeed(vault, parent); });
    for (const CoinParams *params : walletCoins()) {
        for (const auto &entry : vault->wallets(*params)) {
            if (entry.mainSeed) {
                continue;
            }
            const QString id = entry.id;
            menu->addAction(QString("%1 seed (%2)…").arg(entry.name, params->name), parent,
                            [vault, parent, id] { showCoinSeed(vault, parent, id); });
        }
    }
}

}
