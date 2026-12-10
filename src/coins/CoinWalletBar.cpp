// SPDX-License-Identifier: BSD-3-Clause
// SPDX-FileCopyrightText: The Biscuit developers

#include "utils/Privacy.h"
#include "CoinWalletBar.h"

#include <QButtonGroup>
#include <QHBoxLayout>
#include <QLabel>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>

#include "Amount.h"
#include "CoinParams.h"
#include "CoinSetupDialog.h"
#include "CoinVault.h"
#include "CoinWallet.h"
#include "utils/Utils.h"

namespace biscuit::coins {

CoinWalletBar::CoinWalletBar(CoinVault *vault, const CoinParams &params, QWidget *parent)
    : QWidget(parent)
    , m_vault(vault)
    , m_params(params)
    , m_layout(new QHBoxLayout(this))
    , m_group(new QButtonGroup(this))
{
    m_layout->setContentsMargins(0, 0, 0, 0);
    m_layout->setSpacing(6);
    for (auto signal : {&CoinVault::unlocked, &CoinVault::locked, &CoinVault::walletsChanged}) {
        connect(m_vault, signal, this, &CoinWalletBar::rebuild);
    }
    connect(m_vault, &CoinVault::walletUpdated, this, &CoinWalletBar::updateBalances);
    privacy::onChange(this, [this] { updateBalances(); });
    rebuild();
}

QString CoinWalletBar::format(quint64 amount) const {
    return QString("%1 %2").arg(privacy::amount(swap::amount::fromAtomic(amount, m_params.decimals)), m_params.ticker);
}

namespace {
    // `wallet`: the one on the asset's network ("USDT.ARB": Arbitrum).
    QString ethereumText(const EthWallet *wallet, const QString &assetId) {
        const eth::Asset *asset = eth::findAsset(assetId);
        if (!wallet || !asset) {
            return {};
        }
        return QString("%1 %2").arg(privacy::amount(eth::formatAmount(wallet->balance(asset->symbol), asset->decimals)), eth::assetName(assetId));
    }

    QString solanaText(const SolWallet *sol) {
        return QString("%1 SOL").arg(privacy::amount(sol::formatAmount(sol->balance())));
    }

    const EthWallet *walletOf(const CoinVault::Entry &entry, const QString &assetId) {
        const eth::Asset *asset = eth::findAsset(assetId);
        return asset && entry.eth ? entry.on(*asset->network) : nullptr;
    }

    QString tronText(const TronWallet *trx) {
        return QString("%1 TRX").arg(privacy::amount(eth::formatAmount(trx->balance(), tron::trxDecimals)));
    }

    // An asset of the tabs in `entry` if its coin holds it, otherwise in the
    // selected wallet of the coin that does (USDT on Tron next to Ethereum's).
    eth::u128 amountIn(CoinVault *vault, const CoinVault::Entry &entry, const QString &id) {
        const AssetInfo *asset = assetInfo(id);
        if (!asset) {
            return 0;
        }
        if (asset->coin->tron) {
            const TronWallet *w = entry.trx ? entry.trx : vault->tronWallet();
            return w ? w->balance(asset->symbol) : 0;
        }
        const EthWallet *w = entry.eth ? walletOf(entry, id) : vault->evmWallet(id);
        return w ? w->balance(asset->symbol) : 0;
    }

    bool synchronizing(CoinVault *vault, const CoinVault::Entry &entry, const QString &id) {
        const AssetInfo *asset = assetInfo(id);
        if (asset && asset->coin->tron) {
            const TronWallet *w = entry.trx ? entry.trx : vault->tronWallet();
            return w && w->status() != TronWallet::Status::Synchronized;
        }
        const EthWallet *w = entry.eth ? walletOf(entry, id) : vault->evmWallet(id);
        return w && w->status() != EthWallet::Status::Synchronized;
    }

    // An asset on the networks shown ("USDT": USDT, USDT.ARB, USDT.TRX), in
    // one wallet: the total, then each network when there are several.
    QString groupText(CoinVault *vault, const CoinVault::Entry &entry, const QString &symbol, bool detail) {
        const QStringList ids = vault->enabledAssets(symbol);
        eth::u128 total = 0;
        int decimals = 0;
        QStringList parts;
        for (const QString &id : ids) {
            const AssetInfo *asset = assetInfo(id);
            const eth::u128 amount = amountIn(vault, entry, id);
            total += amount;
            decimals = asset->decimals;
            parts << QString("%1 on %2").arg(privacy::amount(eth::formatAmount(amount, asset->decimals)), asset->network);
        }
        QString text = QString("%1 %2").arg(privacy::amount(eth::formatAmount(total, decimals)), symbol);
        if (detail && ids.size() > 1) {
            text += QString(" (%1)").arg(parts.join(" · "));
        }
        return text;
    }

    // An Ethereum wallet: the asset of the tab ("ETH", "USDT", "USDT.ARB"…).
    QString entryText(const CoinVault::Entry &entry, const CoinParams &params, const QString &asset = "ETH") {
        return entry.eth ? ethereumText(walletOf(entry, asset), asset)
               : entry.sol ? solanaText(entry.sol)
               : entry.trx ? tronText(entry.trx)
                           : QString("%1 %2").arg(privacy::amount(swap::amount::fromAtomic(entry.wallet->balance().total(), params.decimals)), params.ticker);
    }

    // What a wallet holds, every asset there is some of; empty: nothing.
    QStringList holdings(const CoinVault::Entry &entry, const CoinParams &params) {
        QStringList held;
        if (entry.eth) {
            for (const eth::Asset &asset : eth::allAssets()) {
                const EthWallet *wallet = entry.on(*asset.network);
                if (wallet->balance(asset.symbol) > 0) held << ethereumText(wallet, asset.id);
            }
        } else if (entry.sol) {
            if (entry.sol->balance() > 0) held << solanaText(entry.sol);
        } else if (entry.trx) {
            for (const QString asset : {"TRX", "USDT"}) {
                if (entry.trx->balance(asset) > 0) {
                    held << QString("%1 %2").arg(privacy::amount(eth::formatAmount(entry.trx->balance(asset), TronWallet::decimals(asset))), asset);
                }
            }
        } else if (entry.wallet && entry.wallet->balance().total() > 0) {
            held << entryText(entry, params);
        }
        return held;
    }
}

// On the right, the selected wallet's balance in detail (pending incoming
// coins, synchronization); each button gives its balance as a tooltip.
void CoinWalletBar::updateBalances() {
    if (!m_vault || !m_vault->isUnlocked() || !m_balance) {
        return;
    }
    const auto entries = m_vault->wallets(m_params);
    for (QAbstractButton *b : m_group->buttons()) {
        const int i = m_group->id(b);
        if (i >= 0 && i < entries.size()) {
            // The name only: the selected wallet's balance is on the right.
            b->setToolTip(!m_groupSymbol.isEmpty() && (entries.at(i).eth || entries.at(i).trx)
                          ? groupText(m_vault, entries.at(i), m_groupSymbol, true) : entryText(entries.at(i), m_params, m_asset));
        }
    }
    if ((m_params.ethereum || m_params.tron) && !m_groupSymbol.isEmpty()) {
        QString text;
        bool syncing = false;
        const QString selected = m_vault->selectedId(m_params);
        for (const auto &entry : entries) {
            if (entry.id != selected || !(entry.eth || entry.trx)) continue;
            text = QString("Balance: <b>%1</b>").arg(groupText(m_vault, entry, m_groupSymbol, false));
            const QString all = groupText(m_vault, entry, m_groupSymbol, true);
            const QString total = groupText(m_vault, entry, m_groupSymbol, false);
            if (all != total) text += all.mid(total.size());   // " (3 on Ethereum · 2 on Arbitrum)"
            for (const QString &id : m_vault->enabledAssets(m_groupSymbol)) {
                syncing = syncing || synchronizing(m_vault, entry, id);
            }
        }
        if (syncing) {
            text += " · <span style=\"color: gray;\">Synchronizing…</span>";
        }
        m_balance->setText(text);
        return;
    }
    if (m_params.ethereum) {
        const EthWallet *eth = m_vault->evmWallet(m_asset);
        QString text = eth ? QString("Balance: <b>%1</b>").arg(ethereumText(eth, m_asset)) : QString();
        if (eth && eth->status() != EthWallet::Status::Synchronized) {
            text += " · <span style=\"color: gray;\">Synchronizing…</span>";
        }
        m_balance->setText(text);
        return;
    }
    if (m_params.tron) {
        const TronWallet *trx = m_vault->tronWallet();
        QString text;
        if (trx && m_asset == tronUsdtId) {
            // USDT, and the TRX that pays its fees.
            text = QString("Balance: <b>%1 USDT</b> · %2").arg(privacy::amount(eth::formatAmount(trx->balance("USDT"), TronWallet::decimals("USDT"))),
                                                              tronText(trx));
        } else if (trx) {
            text = QString("Balance: <b>%1</b>").arg(tronText(trx));
        }
        if (trx && !trx->controlled()) {
            text += " · <span style=\"color: #c0392b;\">controlled by other keys</span>";
        }
        if (trx && trx->status() != TronWallet::Status::Synchronized) {
            text += " · <span style=\"color: gray;\">Synchronizing…</span>";
        }
        m_balance->setText(text);
        return;
    }
    if (m_params.solana) {
        const SolWallet *sol = m_vault->solana();
        QString text = sol ? QString("Balance: <b>%1</b>").arg(solanaText(sol)) : QString();
        if (sol && sol->status() != SolWallet::Status::Synchronized) {
            text += " · <span style=\"color: gray;\">Synchronizing…</span>";
        }
        m_balance->setText(text);
        return;
    }
    CoinWallet *selected = m_vault->wallet(m_params);
    if (!selected) {
        m_balance->clear();
        return;
    }
    const auto balance = selected->balance();
    QString text = QString("Balance: <b>%1</b>").arg(format(balance.total()));
    if (balance.unconfirmed > 0) {
        text += QString(" (%1 unconfirmed)").arg(format(balance.unconfirmed));
    }
    if (selected->status() != CoinWallet::Status::Synchronized) {
        text += " · <span style=\"color: gray;\">Synchronizing…</span>";
    }
    m_balance->setText(text);
}

void CoinWalletBar::setTitle(const QString &title) {
    m_title = title;
    rebuild();
}

void CoinWalletBar::setAddVisible(bool visible) {
    m_addVisible = visible;
    rebuild();
}

void CoinWalletBar::setAsset(const QString &asset) {
    if (!m_groupSymbol.isEmpty()) {
        m_groupSymbol.clear();
        m_asset = asset;
        rebuild();
    } else if (asset != m_asset) {
        m_asset = asset;
        updateBalances();
    }
}

void CoinWalletBar::setAssetGroup(const QString &symbol) {
    if (symbol != m_groupSymbol) {
        m_groupSymbol = symbol;
        m_asset = symbol;
        rebuild();   // the remove action depends on it
    }
}

void CoinWalletBar::setActive(bool active) {
    m_active = active;
    setVisible(active && m_vault && m_vault->isUnlocked());
}

void CoinWalletBar::rebuild() {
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
    const bool unlocked = m_vault && m_vault->isUnlocked();
    setVisible(unlocked && m_active);
    if (!unlocked) {
        return;
    }

    if (!m_title.isEmpty()) {
        m_layout->addWidget(new QLabel(m_title, this));
    }
    const auto entries = m_vault->wallets(m_params);
    const QString selected = m_vault->selectedId(m_params);
    for (int i = 0; i < entries.size(); ++i) {
        const auto &entry = entries.at(i);
        auto *button = new QPushButton(entry.name, this);
        button->setCheckable(true);
        button->setChecked(entry.id == selected);
        button->setAutoDefault(false);
        button->setToolTip(!m_groupSymbol.isEmpty() && (entry.eth || entry.trx) ? groupText(m_vault, entry, m_groupSymbol, true)
                                                                                : entryText(entry, m_params, m_asset));
        m_group->addButton(button, i);
        m_layout->addWidget(button);
        const QString id = entry.id;
        connect(button, &QPushButton::clicked, this, [this, id] { m_vault->select(m_params, id); });
        // Right click: its seed, and removing the wallets the user added.
        button->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(button, &QWidget::customContextMenuRequested, this,
                [this, button, id, name = entry.name, mainSeed = entry.mainSeed](const QPoint &pos) {
            QMenu menu(this);
            // Its address, to pay it from another wallet without going to Receive.
            menu.addAction("Copy address", [this, id] {
                for (const auto &e : m_vault->wallets(m_params)) {
                    if (e.id != id) continue;
                    const QString address = e.eth ? e.eth->addressText() : e.sol ? e.sol->addressText()
                                            : e.trx ? e.trx->addressText() : e.wallet->receiveAddress();
                    if (!address.isEmpty()) Utils::copyToClipboard(address);
                }
            });
            menu.addSeparator();
            menu.addAction("Rename…", [this, id, name] { rename(id, name); });
            menu.addAction("Show seed…", [this, id, mainSeed] { showCoinSeed(m_vault, this, mainSeed ? QString() : id); });
            if ((m_params.ethereum || m_params.tron) && !m_groupSymbol.isEmpty() && m_groupSymbol != "ETH") {
                // A token tab: hides it on every network, the Ethereum wallet stays.
                menu.addAction(QString("Remove %1 from Biscuit…").arg(m_groupSymbol), [this] {
                    confirmRemoveAssets(m_vault, m_vault->enabledAssets(m_groupSymbol), this);
                });
            } else if (m_params.ethereum && m_groupSymbol.isEmpty() && m_asset != "ETH") {
                // One asset on one network: hides it, the Ethereum wallet stays.
                menu.addAction(QString("Remove %1 from Biscuit…").arg(eth::assetName(m_asset)), [this] {
                    confirmRemoveAssets(m_vault, {m_asset}, this);
                });
            } else {
                menu.addAction(QString("Remove \"%1\"…").arg(name), [this, id, name, mainSeed] { confirmRemove(id, name, mainSeed); });
            }
            menu.exec(button->mapToGlobal(pos));
        });
    }

    if (m_addVisible) {
        auto *add = new QPushButton("Add wallet", this);
        add->setAutoDefault(false);
        add->setToolTip(QString("Add another %1 wallet").arg(m_params.name));
        auto *menu = new QMenu(add);
        menu->addAction("Restore from seed (12 or 24 words)…", this, [this] {
            CoinSetupDialog(m_vault, CoinSetupDialog::Mode::Restore, m_params, this).exec();
        });
        menu->addAction("Create a new seed…", this, [this] {
            CoinSetupDialog(m_vault, CoinSetupDialog::Mode::Create, m_params, this).exec();
        });
        add->setMenu(menu);
        m_layout->addSpacing(12);
        m_layout->addWidget(add);
    }
    m_layout->addStretch();
    m_balance = new QLabel(this);
    m_balance->setTextFormat(Qt::RichText);
    // On two lines in a narrow window, rather than keeping the window wide.
    m_balance->setWordWrap(true);
    m_balance->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_layout->addWidget(m_balance);
    updateBalances();
}

void CoinWalletBar::rename(const QString &id, const QString &name) {
    bool ok = false;
    const QString newName = QInputDialog::getText(this, QString("Rename %1 wallet").arg(m_params.name), "New name:",
                                                  QLineEdit::Normal, name, &ok);
    if (!ok || newName.simplified() == name) {
        return;
    }
    QString error;
    if (!m_vault->renameWallet(id, newName, &error)) {
        QMessageBox::warning(this, QString("Rename %1 wallet").arg(m_params.name), error);
    }
}

void CoinWalletBar::confirmRemove(const QString &id, const QString &name, bool mainSeed) {
    // What is in it, and what removing it does to the words.
    bool holdsCoins = false;
    QString balance;
    int walletCount = 0;
    for (const CoinParams *params : walletCoins()) {
        for (const auto &entry : m_vault->wallets(*params)) {
            ++walletCount;
            if (entry.id == id) {
                const QStringList held = holdings(entry, *params);
                holdsCoins = !held.isEmpty();
                balance = held.join(", ");
            }
        }
    }
    QList<const CoinParams *> sharing;
    for (const CoinParams *params : m_vault->mainSeedCoins()) {
        if (!(*params == m_params)) sharing << params;
    }

    QString text;
    if (walletCount == 1) {
        text = "Only Monero is left after this: the file holding these words is erased from this computer. "
               "Keep your paper backup of the 12 words to add the coins again.";
        // The address book of these coins lives in that file too.
        int contacts = 0;
        for (const CoinParams *params : walletCoins()) contacts += int(m_vault->contacts(*params).size());
        if (contacts > 0) {
            text += QString(" Your %1 contact(s) for these coins are erased with it.").arg(contacts);
        }
    } else if (mainSeed && !sharing.isEmpty()) {
        text = QString("%1 leaves this wallet. Its 12 words stay, because %2 %3 them: %1 can be added again "
                       "at any time, with the same words.")
               .arg(m_params.name, coinNames(sharing), sharing.size() > 1 ? "use" : "uses");
    } else if (mainSeed) {
        text = QString("%1 leaves this wallet. Keep your paper backup of its 12 words to add it again.").arg(m_params.name);
    } else {
        text = "Its seed is erased from this computer. You need your own backup of its words to add it again.";
    }
    if (holdsCoins) {
        text = QString("This wallet holds %1. The coins stay on the blockchain, but only the 12 words "
                       "can bring them back.\n\n").arg(balance) + text;
    }

    QMessageBox box(this);
    box.setWindowTitle(QString("Remove %1 wallet").arg(m_params.name));
    box.setIcon(QMessageBox::Warning);
    box.setText(QString("Remove the %1 wallet \"%2\" from Biscuit?").arg(m_params.name, name));
    box.setInformativeText(text);
    box.setStandardButtons(QMessageBox::Yes | QMessageBox::Cancel);
    box.setDefaultButton(QMessageBox::Cancel);
    if (box.exec() != QMessageBox::Yes) {
        return;
    }
    QString error;
    if (!m_vault->removeWallet(id, &error)) {
        Utils::showError(this, "Unable to remove the wallet", error);
    }
}

bool confirmRemoveCoin(CoinVault *vault, const CoinParams &params, QWidget *parent) {
    const auto entries = vault ? vault->wallets(params) : QList<CoinVault::Entry>();
    if (entries.isEmpty()) {
        return false;
    }
    int others = 0;   // wallets of other coins, left after this
    for (const CoinParams *each : walletCoins()) {
        if (!(*each == params)) others += int(vault->wallets(*each).size());
    }
    bool holdsCoins = false, ownSeeds = false, mainSeed = false;
    QStringList lines;
    for (const auto &entry : entries) {
        const QStringList held = holdings(entry, params);
        holdsCoins = holdsCoins || !held.isEmpty();
        ownSeeds = ownSeeds || !entry.mainSeed;
        mainSeed = mainSeed || entry.mainSeed;
        lines << QString("• %1: %2").arg(entry.name, held.isEmpty() ? QString("empty") : held.join(", "));
    }
    QList<const CoinParams *> sharing;
    for (const CoinParams *each : vault->mainSeedCoins()) {
        if (!(*each == params)) sharing << each;
    }

    QStringList what;
    if (others == 0) {
        what << "Only Monero is left after this: the file holding these words is erased from this computer.";
        int contacts = 0;
        for (const CoinParams *each : walletCoins()) contacts += int(vault->contacts(*each).size());
        if (contacts > 0) what << QString("Your %1 contact(s) for these coins are erased with it.").arg(contacts);
    }
    if (mainSeed && others > 0 && !sharing.isEmpty()) {
        what << QString("The 12 words of this wallet stay, because %1 %2 them: %3 can be added again at any time.")
                .arg(coinNames(sharing), sharing.size() > 1 ? "use" : "uses", params.name);
    } else if (mainSeed) {
        what << "Keep your paper backup of this wallet's 12 words to add it again.";
    }
    if (ownSeeds) {
        what << "The wallets added from their own seed are erased from this computer: you need your own backup of "
                "their words to add them again.";
    }
    if (params.ethereum) {
        what << "ETH, USDT and USDC on Ethereum and Arbitrum are no longer shown.";
    } else if (params.tron) {
        what << "USDT on Tron is no longer shown.";
    }
    QString text = lines.join("\n") + "\n\n" + what.join(" ");
    if (holdsCoins) {
        text += "\n\nSome of them hold coins. The coins stay on the blockchain, but only their words can bring them back.";
    }

    const int count = int(entries.size());
    QMessageBox box(parent);
    box.setWindowTitle(QString("Remove %1").arg(params.name));
    box.setIcon(QMessageBox::Warning);
    box.setText(count > 1 ? QString("Remove all %1 %2 wallets from Biscuit?").arg(count).arg(params.name)
                          : QString("Remove %1 from Biscuit?").arg(params.name));
    box.setInformativeText(text);
    auto *remove = box.addButton(count > 1 ? QString("Remove %1 wallets").arg(count) : QString("Remove"),
                                 QMessageBox::DestructiveRole);
    box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(QMessageBox::Cancel);
    box.exec();
    if (box.clickedButton() != remove) {
        return false;
    }
    QString error;
    if (!vault->removeCoin(params, &error)) {
        Utils::showError(parent, QString("Unable to remove %1").arg(params.name), error);
        return false;
    }
    return true;
}

}
