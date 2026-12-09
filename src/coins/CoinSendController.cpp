// SPDX-License-Identifier: BSD-3-Clause
// SPDX-FileCopyrightText: The Biscuit developers

#include "CoinSendController.h"

#include <algorithm>
#include <cmath>

#include <QApplication>
#include <QInputDialog>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QUrl>
#include <QUrlQuery>

#include "Addresses.h"
#include "Amount.h"
#include "CoinSetupDialog.h"
#include "CoinVault.h"
#include "CoinWallet.h"
#include "libwalletqt/Wallet.h"
#include "utils/AppData.h"
#include "utils/Utils.h"
#include "utils/config.h"

namespace biscuit::coins {

QString fiatAmount(const QString &ticker, const QString &amount) {
    const QString fiat = conf()->get(Config::preferredFiatCurrency).toString();
    if (!appData()->prices.canConvert(ticker, fiat)) {
        return {};
    }
    const double value = appData()->prices.convert(ticker, fiat, amount.toDouble());
    // Below a cent, say so rather than "€0.00".
    return value > 0 && value < 0.01 ? QString("less than %1").arg(Utils::amountToCurrencyString(0.01, fiat))
                                     : Utils::amountToCurrencyString(value, fiat);
}

QString fiatValue(const QString &ticker, const QString &amount) {
    const QString value = fiatAmount(ticker, amount);
    return value.isEmpty() ? QString() : QString(" ≈ %1").arg(value);
}

QString shortAmount(const QString &amount) {
    const double value = amount.toDouble();
    if (value <= 0) {
        return "0";
    }
    const int decimals = std::clamp(int(std::ceil(-std::log10(value))) + 1, 2, 18);
    return QString::number(value, 'f', decimals);
}

std::optional<CoinDestination> detectCoinDestination(const QString &text) {
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty() || trimmed.contains('\n')) {
        return std::nullopt;
    }

    // Ethereum: 0x… (with a correct checksum if mixed case).
    if (eth::parseAddress(trimmed)) {
        return CoinDestination{&ethereum(), trimmed, {}};
    }
    // Tron: T… (base58check, version byte 0x41: never a Bitcoin-like address).
    if (tron::parseAddress(trimmed)) {
        return CoinDestination{&tronCoin(), trimmed, {}};
    }
    // Solana Pay: solana:<address>?amount=<decimal>. A token request
    // ("spl-token") is not for SOL: not taken.
    if (trimmed.startsWith("solana:", Qt::CaseInsensitive)) {
        const QUrl url(trimmed);
        const QUrlQuery query(url);
        if (!sol::parseAddress(url.path()) || query.hasQueryItem("spl-token")) {
            return std::nullopt;
        }
        const QString amount = query.queryItemValue("amount");
        return CoinDestination{&solana(), url.path(), sol::parseAmount(amount) ? amount : QString()};
    }
    for (const CoinParams *params : electrumCoins()) {
        // BIP21 URI: bitcoin:<address>?amount=<decimal> (litecoin:, dogecoin:)
        const QString scheme = params->name.toLower() + ':';
        if (trimmed.startsWith(scheme, Qt::CaseInsensitive)) {
            const QUrl url(trimmed);
            const QString address = url.path();
            if (isValidAddress(address, *params)) {
                const QString amount = QUrlQuery(url).queryItemValue("amount");
                return CoinDestination{params, address, biscuit::swap::amount::isValid(amount) ? amount : QString()};
            }
            return std::nullopt;
        }
        if (isValidSendDestination(trimmed, *params)) {
            return CoinDestination{params, trimmed, {}};
        }
    }
    // Solana: 32 bytes in base58, after Bitcoin's legacy addresses (25 bytes).
    if (sol::parseAddress(trimmed)) {
        return CoinDestination{&solana(), trimmed, {}};
    }
    return std::nullopt;
}

QList<KnownAddress> knownAddresses(const CoinVault *vault, const CoinParams &params) {
    QList<KnownAddress> list;
    if (!vault || !vault->isUnlocked()) {
        return list;
    }
    for (const CoinVault::Contact &c : vault->contacts(params)) {
        list.append({c.address, QString("your contact \"%1\"").arg(c.name)});
    }
    QSet<QString> seen;
    auto paid = [&list, &seen](const QString &address, const QDateTime &time) {
        if (address.isEmpty() || seen.contains(address.toLower())) {
            return;
        }
        seen.insert(address.toLower());
        list.append({address, time.isValid() ? QString("an address you paid on %1").arg(time.toLocalTime().toString("yyyy-MM-dd"))
                                             : QString("an address you just paid")});
    };
    for (const auto &entry : vault->wallets(params)) {
        if (entry.eth) {
            for (const eth::Network *network : eth::networks()) {
                for (const eth::HistoryEntry &e : entry.on(*network)->history()) {
                    if (!e.incoming && !e.failed && e.counterparty.size() == 20) paid(eth::checksumAddress(e.counterparty), e.time);
                }
            }
        } else if (entry.sol) {
            for (const sol::HistoryEntry &e : entry.sol->history()) {
                if (!e.incoming && !e.failed && !e.counterparty.isEmpty()) paid(sol::addressText(e.counterparty), e.time);
            }
        } else if (entry.trx) {
            for (const tron::HistoryEntry &e : entry.trx->history()) {
                if (!e.incoming && !e.failed && !e.counterparty.isEmpty()) paid(tron::addressText(e.counterparty), e.time);
            }
        }
    }
    return list;
}

QList<FeeLevel> feeLevels(const CoinParams &params) {
    const double blockMinutes = params == litecoin() ? 2.5 : params == dogecoin() ? 1.0 : 10.0;
    auto duration = [blockMinutes](int blocks) {
        const int minutes = int(blocks * blockMinutes + 0.5);
        return minutes < 60 ? QString("~%1 min").arg(minutes)
                            : minutes == 60 ? QString("~1 hour") : QString("~%1 hours").arg(minutes / 60);
    };
    return {
        {QString("Fast (%1)").arg(duration(2)), 2},
        {QString("Normal (%1)").arg(duration(6)), 6},
        {QString("Slow (%1)").arg(duration(24)), 24},
    };
}

QString feeRateText(const CoinParams &params, double rate) {
    if (params.legacy) {
        return QString("%1 %2/kB").arg(rate * 1000.0 / 1e8, 0, 'f', 2).arg(params.ticker);
    }
    return QString("%1 sat/vB").arg(rate, 0, 'f', 1);
}

CoinSendController::CoinSendController(Wallet *wallet, QObject *parent)
    : QObject(parent)
    , m_wallet(wallet)
    , m_vault(CoinVault::forWallet(wallet))
{
}

std::optional<double> CoinSendController::feeRate(const CoinParams &params, int targetBlocks) const {
    CoinWallet *coin = m_vault && m_vault->isUnlocked() ? m_vault->wallet(params) : nullptr;
    if (!coin) {
        return std::nullopt;
    }
    return coin->feeRate(targetBlocks);
}

bool CoinSendController::ensureReady(QWidget *parent, const CoinParams &params) {
    if (!m_vault) {
        return false;
    }
    if (m_vault->hasCoin(params)) {
        return true;
    }
    addCoinToWallet(m_vault, params, parent);
    return false;   // the user sends again once the wallet is synchronized
}

void CoinSendController::send(QWidget *parent, const CoinParams &params, const QString &address,
                              const QString &amountText, int targetBlocks) {
    if (!isValidSendDestination(address, params)) {
        Utils::showError(parent, "Invalid address", QString("This is not a valid %1 address.").arg(params.name));
        return;
    }
    const bool sendAll = amountText.trimmed() == QLatin1String("all");
    quint64 amount = 0;
    if (!sendAll) {
        QString text = amountText.trimmed();
        text.replace(',', '.');
        const auto parsed = biscuit::swap::amount::toAtomic(text, params.decimals);
        if (!parsed || *parsed == 0) {
            Utils::showError(parent, "Invalid amount", QString("Enter an amount in %1, with at most 8 decimals.").arg(params.ticker));
            return;
        }
        amount = *parsed;
    }
    if (!ensureReady(parent, params)) {
        return;
    }

    CoinWallet *coin = m_vault->wallet(params);
    if (coin->status() != CoinWallet::Status::Synchronized) {
        Utils::showError(parent, "Not synchronized", QString("Wait until %1 is synchronized, then try again.").arg(params.name));
        return;
    }

    const double rate = coin->feeRate(targetBlocks);
    QString error;
    const QStringList onlyCoins = m_vault->coinSelection(params);
    const auto plan = coin->planSend(address, amount, rate, sendAll, &error, onlyCoins);
    if (!plan) {
        Utils::showError(parent, "Unable to send", error);
        return;
    }

    auto format = [&params](quint64 sats) {
        return QString("%1 %2").arg(biscuit::swap::amount::fromAtomic(sats, params.decimals), params.ticker);
    };

    // Explicit confirmation: nothing is signed or sent before this.
    QMessageBox box(parent);
    box.setWindowTitle(QString("Send %1").arg(params.name));
    box.setIcon(QMessageBox::Question);
    box.setText(QString("Send %1?").arg(format(plan->amount)));
    // With several wallets of this coin, say which one pays.
    const QString from = m_vault->wallets(params).size() > 1
                         ? QString("From: %1 wallet \"%2\"\n").arg(params.ticker, m_vault->selectedName(params)) : QString();
    // A silent payment goes to a one-time address only the recipient can find.
    const QString to = plan->silentPaymentAddress.isEmpty() ? address
        : QString("%1\n(silent payment: a new address only the recipient can recognize, %2)")
              .arg(address, segwitAddress(plan->outputs.at(plan->changeOutput == 0 ? 1 : 0).scriptPubKey, params));
    const QString coinsLine = onlyCoins.isEmpty() ? QString()
        : QString("Coins: %1 selected in the Coins tab\n").arg(plan->inputs.size());
    // More in fees than sent (dust): said first, nothing is blocked.
    const QString dustLine = plan->fee > plan->amount
        ? QString("You pay more in network fees (%1) than you send (%2).\n\n").arg(format(plan->fee), format(plan->amount))
        : QString();
    if (!dustLine.isEmpty()) {
        box.setIcon(QMessageBox::Warning);
    }
    box.setInformativeText(dustLine + coinsLine + QString("%1To: %2\nNetwork fee: %3 (%4)\nTotal: %5")
                           .arg(from, to, format(plan->fee), feeRateText(params, rate),
                                format(plan->amount + plan->fee)));
    box.setStandardButtons(QMessageBox::Yes | QMessageBox::Cancel);
    box.setDefaultButton(QMessageBox::Cancel);
    if (box.exec() != QMessageBox::Yes) {
        return;
    }

    QPointer<QWidget> guard(parent);
    const CoinParams *sentParams = &params;
    coin->broadcast(*plan, [this, guard, sentParams](const QString &txid, const QString &error) {
        if (!error.isEmpty()) {
            Utils::showError(guard, "Transaction not sent", error);
            return;
        }
        m_vault->setCoinSelection(*sentParams, {});   // those coins are spent
        Utils::showInfo(guard, "Transaction sent", QString("Transaction ID: %1").arg(txid));
        emit sent(txid);
    });
}

std::optional<QPair<QString, QString>> CoinSendController::ethereumFee(const QString &asset) const {
    const EthWallet *eth = m_vault && m_vault->isUnlocked() ? m_vault->evmWallet(asset) : nullptr;
    const auto fees = eth ? eth->fees() : std::nullopt;
    if (!fees) {
        return std::nullopt;
    }
    // On Ethereum, a plain transfer uses 21000 gas; a USDT or USDC transfer
    // about 65000. Arbitrum adds its L1 data cost to both.
    const eth::u128 gas = eth::findAsset(asset)->symbol == "ETH" ? eth->transferGasLimit() : eth->tokenGasLimit();
    return qMakePair(eth::formatAmount(gas * (fees->baseFee + fees->priorityFee), eth::etherDecimals),
                     eth::formatAmount(gas * fees->maxFeePerGas, eth::etherDecimals));
}

std::optional<double> CoinSendController::ethereumGwei(const QString &asset) const {
    const EthWallet *eth = m_vault && m_vault->isUnlocked() ? m_vault->evmWallet(asset) : nullptr;
    const auto fees = eth ? eth->fees() : std::nullopt;
    if (!fees) {
        return std::nullopt;
    }
    return double(fees->baseFee + fees->priorityFee) / 1e9;
}

void CoinSendController::speedUpEthereum(QWidget *parent, EthWallet *eth, const QByteArray &hash) {
    if (!eth) {
        return;
    }
    QPointer<QWidget> guard(parent);
    QPointer<EthWallet> wallet(eth);
    const auto oldFee = eth->pendingMaxFee(hash);
    QApplication::setOverrideCursor(Qt::WaitCursor);
    eth->planSpeedUp(hash, [guard, wallet, oldFee](std::optional<EthWallet::Plan> plan, const QString &error) {
        QApplication::restoreOverrideCursor();
        if (!guard || !wallet) {
            return;
        }
        if (!plan) {
            Utils::showError(guard, "Unable to speed up", error);
            return;
        }
        const QString newFee = eth::formatAmount(plan->maxFee, eth::etherDecimals);
        const QString was = oldFee ? eth::formatAmount(*oldFee, eth::etherDecimals) : QString();
        QMessageBox box(guard);
        box.setWindowTitle("Speed up");
        box.setIcon(QMessageBox::Question);
        box.setText(QString("Send %1 %2 again with a higher fee?")
                    .arg(eth::formatAmount(plan->amount, wallet->decimals(plan->asset)), plan->asset));
        box.setTextInteractionFlags(Qt::TextSelectableByMouse);
        QString details = QString("To: %1\nNetwork fee: at most %2 ETH%3, usually less")
                          .arg(eth::checksumAddress(plan->recipient), newFee, fiatValue("ETH", newFee));
        if (!was.isEmpty()) {
            details += QString("\nWas: at most %1 ETH%2").arg(was, fiatValue("ETH", was));
        }
        details += "\n\nThe same payment replaces the waiting one: only one of the two can ever go through.";
        box.setInformativeText(details);
        box.setStandardButtons(QMessageBox::Yes | QMessageBox::Cancel);
        box.setDefaultButton(QMessageBox::Cancel);
        if (box.exec() != QMessageBox::Yes || !wallet) {
            return;
        }
        wallet->broadcast(*plan, [guard](const QString &newHash, const QString &error) {
            if (!error.isEmpty()) {
                Utils::showError(guard, "Not sped up", error);
                return;
            }
            Utils::showInfo(guard, "Sped up", QString("New transaction hash: %1").arg(newHash));
        });
    });
}

void CoinSendController::sendEthereum(QWidget *parent, const QString &asset, const QString &address,
                                      const QString &amountText) {
    if (!ensureReady(parent, ethereum())) {
        return;
    }
    // "USDT.ARB": USDT, from the wallet on Arbitrum.
    const eth::Asset *info = eth::findAsset(asset);
    EthWallet *eth = m_vault->evmWallet(asset);
    if (!info || !eth) {
        Utils::showError(parent, "Unable to send", QString("Unknown asset: %1").arg(asset));
        return;
    }
    if (eth->status() != EthWallet::Status::Synchronized) {
        Utils::showError(parent, "Not synchronized", QString("Wait until %1 is synchronized, then try again.").arg(info->network->name));
        return;
    }
    QString text = amountText.trimmed();
    text.replace(',', '.');

    // The nonce and the gas come from the node: a moment.
    QPointer<QWidget> guard(parent);
    QPointer<EthWallet> wallet(eth);
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const bool arbitrum = info->network == &eth::arbitrumOne();
    eth->planSend(info->symbol, address, text, [this, guard, wallet, arbitrum](std::optional<EthWallet::Plan> plan, const QString &error) {
        QApplication::restoreOverrideCursor();
        if (!guard || !wallet) {
            return;
        }
        if (!plan) {
            Utils::showError(guard, "Unable to send", error);
            return;
        }
        const int decimals = wallet->decimals(plan->asset);
        const QString amountValue = eth::formatAmount(plan->amount, decimals);
        const QString amount = QString("%1 %2").arg(amountValue, plan->asset);
        const QString maxFeeValue = eth::formatAmount(plan->maxFee, eth::etherDecimals);
        const QString maxFee = QString("%1 ETH%2").arg(maxFeeValue, fiatValue("ETH", maxFeeValue));

        // Explicit confirmation: nothing is signed or sent before this.
        QMessageBox box(guard);
        box.setWindowTitle(QString("Send %1").arg(plan->asset));
        box.setIcon(QMessageBox::Question);
        box.setText(QString("Send %1?").arg(amount + fiatValue(plan->asset, amountValue)));
        // Everything can be selected and copied (e.g. into the converter).
        box.setTextInteractionFlags(Qt::TextSelectableByMouse);
        const auto entries = m_vault->wallets(ethereum());
        QString details = entries.size() > 1
                          ? QString("From: Ethereum wallet \"%1\"\n").arg(m_vault->selectedName(ethereum())) : QString();
        details += QString("To: %1\n").arg(eth::checksumAddress(plan->recipient));
        details += arbitrum ? QString("Network: Arbitrum One\n")
                   : plan->asset == "ETH" ? QString("Network: Ethereum\n") : QString("Network: Ethereum (ERC-20)\n");
        details += QString("Network fee: at most %1, usually less").arg(maxFee);
        if (const auto fees = wallet->fees()) {
            const double gwei = double(fees->baseFee + fees->priorityFee) / 1e9;
            details += QString(" (%1 gwei%2)").arg(QString::number(gwei, 'f', gwei < 10 ? 2 : 1),
                                                   gwei >= 6 ? QString(", very busy right now") : QString());
        }
        if (plan->asset == "ETH") {
            const QString total = eth::formatAmount(plan->amount + plan->maxFee, eth::etherDecimals);
            details += QString("\nTotal: at most %1 ETH%2").arg(total, fiatValue("ETH", total));
        }
        // More in fees than sent (dust): said first, nothing is blocked.
        const auto fees = wallet->fees();
        const eth::u128 probable = fees ? eth::u128(plan->tx.gasLimit)
                                          * std::min(plan->tx.maxFeePerGas, fees->baseFee + plan->tx.maxPriorityFeePerGas)
                                        : plan->maxFee;
        const QString probableText = eth::formatAmount(probable, eth::etherDecimals);
        bool feeAboveAmount = false;
        if (plan->asset == "ETH") {
            feeAboveAmount = probable > plan->amount;
        } else {
            const QString fiat = conf()->get(Config::preferredFiatCurrency).toString();
            if (appData()->prices.canConvert("ETH", fiat) && appData()->prices.canConvert(plan->asset, fiat)) {
                feeAboveAmount = appData()->prices.convert("ETH", fiat, probableText.toDouble())
                                 > appData()->prices.convert(plan->asset, fiat, amountValue.toDouble());
            }
        }
        if (feeAboveAmount) {
            box.setIcon(QMessageBox::Warning);
            details = QString("You pay more in network fees than you send: about %1 ETH%2 to move %3%4.\n\n")
                      .arg(shortAmount(probableText), fiatValue("ETH", probableText), amount, fiatValue(plan->asset, amountValue))
                      + details;
        }
        box.setInformativeText(details);
        box.setStandardButtons(QMessageBox::Yes | QMessageBox::Cancel);
        box.setDefaultButton(QMessageBox::Cancel);
        if (box.exec() != QMessageBox::Yes || !wallet) {
            return;
        }
        wallet->broadcast(*plan, [this, guard](const QString &hash, const QString &error) {
            if (!error.isEmpty()) {
                Utils::showError(guard, "Transaction not sent", error);
                return;
            }
            Utils::showInfo(guard, "Transaction sent", QString("Transaction hash: %1").arg(hash));
            emit sent(hash);
        });
    });
}

void CoinSendController::sendSolana(QWidget *parent, const QString &address, const QString &amountText) {
    if (!ensureReady(parent, solana())) {
        return;
    }
    SolWallet *sol = m_vault->solana();
    if (!sol || sol->status() != SolWallet::Status::Synchronized) {
        Utils::showError(parent, "Not synchronized", "Wait until Solana is synchronized, then try again.");
        return;
    }
    QString text = amountText.trimmed();
    text.replace(',', '.');

    // A recent block and the recipient's balance come from the node: a moment.
    QPointer<QWidget> guard(parent);
    QPointer<SolWallet> wallet(sol);
    QApplication::setOverrideCursor(Qt::WaitCursor);
    sol->planSend(address, text, [this, guard, wallet](std::optional<SolWallet::Plan> plan, const QString &error) {
        QApplication::restoreOverrideCursor();
        if (!guard || !wallet) {
            return;
        }
        if (!plan) {
            Utils::showError(guard, "Unable to send", error);
            return;
        }
        const QString amountValue = sol::formatAmount(plan->amount);
        const QString feeValue = sol::formatAmount(plan->fee);

        // Explicit confirmation: nothing is signed or sent before this.
        QMessageBox box(guard);
        box.setWindowTitle("Send SOL");
        box.setIcon(QMessageBox::Question);
        box.setText(QString("Send %1 SOL?").arg(amountValue + fiatValue("SOL", amountValue)));
        box.setTextInteractionFlags(Qt::TextSelectableByMouse);
        QString details = m_vault->wallets(solana()).size() > 1
                          ? QString("From: Solana wallet \"%1\"\n").arg(m_vault->selectedName(solana())) : QString();
        details += QString("To: %1\n").arg(sol::addressText(plan->recipient));
        details += "Network: Solana\n";
        details += QString("Network fee: %1 SOL%2\n").arg(feeValue, fiatValue("SOL", feeValue));
        const QString total = sol::formatAmount(plan->amount + plan->fee);
        details += QString("Total: %1 SOL%2").arg(total, fiatValue("SOL", total));
        if (plan->emptyRecipient) {
            // No checksum in Solana addresses: a typo is another valid address.
            box.setIcon(QMessageBox::Warning);
            details = QString("This address holds no SOL: it was never used, or was emptied. Solana addresses have "
                              "no checksum, so a typo is not detected: check it character by character.\n\n") + details;
        }
        box.setInformativeText(details);
        box.setStandardButtons(QMessageBox::Yes | QMessageBox::Cancel);
        box.setDefaultButton(QMessageBox::Cancel);
        if (box.exec() != QMessageBox::Yes || !wallet) {
            return;
        }
        wallet->broadcast(*plan, [this, guard](const QString &signature, const QString &error) {
            if (!error.isEmpty()) {
                Utils::showError(guard, "Transaction not sent", error);
                return;
            }
            Utils::showInfo(guard, "Transaction sent", QString("Transaction ID: %1").arg(signature));
            emit sent(signature);
        });
    });
}

void CoinSendController::sendTron(QWidget *parent, const QString &asset, const QString &address, const QString &amountText) {
    if (!ensureReady(parent, tronCoin())) {
        return;
    }
    TronWallet *trx = m_vault->tronWallet();
    if (!trx || trx->status() != TronWallet::Status::Synchronized) {
        Utils::showError(parent, "Not synchronized", "Wait until Tron is synchronized, then try again.");
        return;
    }
    QString text = amountText.trimmed();
    text.replace(',', '.');

    QPointer<QWidget> guard(parent);
    QPointer<TronWallet> wallet(trx);
    QApplication::setOverrideCursor(Qt::WaitCursor);
    trx->planSend(asset, address, text, [this, guard, wallet](std::optional<TronWallet::Plan> plan, const QString &error) {
        QApplication::restoreOverrideCursor();
        if (!guard || !wallet) {
            return;
        }
        if (!plan) {
            Utils::showError(guard, "Unable to send", error);
            return;
        }
        const bool token = plan->asset != "TRX";
        const QString amountValue = eth::formatAmount(plan->amount, TronWallet::decimals(plan->asset));
        const QString feeValue = eth::formatAmount(plan->fee, tron::trxDecimals);

        // Explicit confirmation: nothing is signed or sent before this.
        QMessageBox box(guard);
        box.setWindowTitle(QString("Send %1").arg(token ? "USDT on Tron" : "TRX"));
        box.setIcon(QMessageBox::Question);
        box.setText(QString("Send %1 %2?").arg(amountValue + fiatValue(plan->asset, amountValue), plan->asset));
        box.setTextInteractionFlags(Qt::TextSelectableByMouse);
        QString details = m_vault->wallets(tronCoin()).size() > 1
                          ? QString("From: Tron wallet \"%1\"\n").arg(m_vault->selectedName(tronCoin())) : QString();
        details += QString("To: %1\n").arg(tron::addressText(plan->recipient));
        details += token ? "Network: Tron (TRC-20)\n" : "Network: Tron\n";
        details += QString("Network fee: %1 TRX%2 burned\n").arg(feeValue, fiatValue("TRX", feeValue));
        if (token) {
            const QString limit = eth::formatAmount(plan->feeLimit, tron::trxDecimals);
            details += QString("At most: %1 TRX if the token contract asks for more energy\n").arg(limit);
        } else {
            const QString total = eth::formatAmount(plan->amount + tron::u128(plan->fee), tron::trxDecimals);
            details += QString("Total: %1 TRX%2\n").arg(total, fiatValue("TRX", total));
        }
        if (plan->newRecipient) {
            box.setIcon(QMessageBox::Warning);
            details = QString(token ? "This address was never used on Tron. Check it before sending: USDT sent to a wrong "
                                      "address cannot be recovered.\n\n"
                                    : "This address was never used on Tron: the first TRX sent to it opens it, which "
                                      "costs 1 TRX more (included in the fee).\n\n") + details;
        }
        box.setInformativeText(details.trimmed());
        box.setStandardButtons(QMessageBox::Yes | QMessageBox::Cancel);
        box.setDefaultButton(QMessageBox::Cancel);
        if (box.exec() != QMessageBox::Yes || !wallet) {
            return;
        }
        wallet->broadcast(*plan, [this, guard](const QString &txid, const QString &error) {
            if (!error.isEmpty()) {
                Utils::showError(guard, "Transaction not sent", error);
                return;
            }
            Utils::showInfo(guard, "Transaction sent", QString("Transaction ID: %1").arg(txid));
            emit sent(txid);
        });
    });
}

void CoinSendController::consolidate(QWidget *parent, const CoinParams &params, const QStringList &selected) {
    if (!ensureReady(parent, params)) {
        return;
    }
    CoinWallet *coin = m_vault->wallet(params);
    if (coin->status() != CoinWallet::Status::Synchronized) {
        Utils::showError(parent, "Not synchronized", QString("Wait until %1 is synchronized, then try again.").arg(params.name));
        return;
    }
    auto format = [&params](quint64 sats) {
        return QString("%1 %2").arg(biscuit::swap::amount::fromAtomic(sats, params.decimals), params.ticker);
    };
    // The slow fee: consolidating is never urgent, and it is the point.
    const double rate = coin->feeRate(24);
    QStringList keys;
    int dust = 0;
    quint64 dustValue = 0;
    for (const auto &c : coin->coins()) {
        const QString key = CoinWallet::coinKey(c.utxo);
        const bool chosen = selected.size() >= 2 ? selected.contains(key) : !coin->isFrozen(c.utxo);
        if (!chosen) {
            continue;
        }
        if (isDust(params, c.utxo.value, rate)) {   // would cost more than it brings
            ++dust;
            dustValue += c.utxo.value;
            continue;
        }
        keys << key;
    }
    if (keys.size() < 2) {
        Utils::showInfo(parent, "Nothing to consolidate",
                        dust > 0 ? QString("Fewer than two coins are worth combining at the current fee: %1 of them would cost "
                                           "more to move than they hold. Try again when fees are lower.").arg(dust)
                                 : QString("This wallet has fewer than two coins to combine."));
        return;
    }
    QString error;
    const auto plan = coin->planSend(coin->receiveAddress(), 0, rate, true, &error, keys);
    if (!plan) {
        Utils::showError(parent, "Unable to consolidate", error);
        return;
    }

    QMessageBox box(parent);
    box.setWindowTitle(QString("Consolidate %1").arg(params.name));
    box.setIcon(QMessageBox::Question);
    box.setText(QString("Combine %1 coins into one?").arg(plan->inputs.size()));
    box.setTextInteractionFlags(Qt::TextSelectableByMouse);
    QString details = QString("They go to a new address of your %1 wallet \"%2\". You keep %3; the network fee is %4 "
                              "(%5, the slow speed).")
                      .arg(params.ticker, m_vault->selectedName(params), format(plan->amount), format(plan->fee),
                           feeRateText(params, rate));
    if (dust > 0) {
        details += QString("\n\n%1 coin(s) worth less than their fee (%2 in all) are left out.").arg(dust).arg(format(dustValue));
    }
    details += "\n\nCombining coins shows on the blockchain that their addresses belong to the same person. "
               "Only combine coins whose link you don't mind.";
    box.setInformativeText(details);
    box.setStandardButtons(QMessageBox::Yes | QMessageBox::Cancel);
    box.setDefaultButton(QMessageBox::Cancel);
    if (box.exec() != QMessageBox::Yes) {
        return;
    }
    // The controller may be gone when the answer comes (a temporary, from the
    // Coins tab): only the widget and the vault are used, guarded.
    QPointer<QWidget> guard(parent);
    QPointer<CoinVault> vault(m_vault);
    const CoinParams *sentParams = &params;
    coin->broadcast(*plan, [guard, vault, sentParams](const QString &txid, const QString &error) {
        if (!error.isEmpty()) {
            Utils::showError(guard, "Not consolidated", error);
            return;
        }
        if (vault) vault->setCoinSelection(*sentParams, {});
        Utils::showInfo(guard, "Coins combined", QString("Transaction ID: %1").arg(txid));
    });
}

void CoinSendController::bumpFee(QWidget *parent, const CoinParams &params, CoinWallet *coin, const QString &txid) {
    if (!coin || !ensureReady(parent, params)) {
        return;
    }
    if (coin->status() != CoinWallet::Status::Synchronized) {
        Utils::showError(parent, "Not synchronized", QString("Wait until %1 is synchronized, then try again.").arg(params.name));
        return;
    }
    auto format = [&params](quint64 sats) {
        return QString("%1 %2").arg(biscuit::swap::amount::fromAtomic(sats, params.decimals), params.ticker);
    };
    const double current = coin->transactionFeeRate(txid);
    const double fast = coin->feeRate(2);
    const double minimum = std::ceil(current + 1.0);
    bool ok = false;
    const double rate = QInputDialog::getDouble(parent, "Speed up the transaction",
            QString("Current fee: %1 sat/vB. Fast confirmation now: about %2 sat/vB.\n\nNew fee rate (sat/vB):")
                .arg(current, 0, 'f', 1).arg(fast, 0, 'f', 1),
            std::max(minimum, std::ceil(fast)), minimum, 10000.0, 1, &ok);
    if (!ok) {
        return;
    }
    QString error;
    const auto plan = coin->planBump(txid, rate, &error);
    if (!plan) {
        Utils::showError(parent, "Unable to speed up", error);
        return;
    }

    QMessageBox box(parent);
    box.setWindowTitle("Speed up the transaction");
    box.setIcon(QMessageBox::Question);
    box.setText("Replace the transaction with a higher fee?");
    const auto oldFee = coin->transactionFee(txid);
    QString details = QString("Network fee: %1 → %2 (%3 sat/vB)\nThe payment itself does not change.")
                          .arg(oldFee ? format(*oldFee) : QString("?"), format(plan->fee))
                          .arg(double(plan->fee) / std::max(1, plan->estimatedVsize), 0, 'f', 1);
    if (plan->changeOutput < 0) {
        details += "\nThe change is used up by the fee.";
    }
    box.setInformativeText(details);
    box.setStandardButtons(QMessageBox::Yes | QMessageBox::Cancel);
    box.setDefaultButton(QMessageBox::Cancel);
    if (box.exec() != QMessageBox::Yes) {
        return;
    }
    // The answer comes later; this controller may be gone by then.
    QPointer<QWidget> guard(parent);
    QPointer<CoinSendController> self(this);
    coin->broadcast(*plan, [self, guard](const QString &newTxid, const QString &error) {
        if (!error.isEmpty()) {
            Utils::showError(guard, "Transaction not replaced", error);
            return;
        }
        Utils::showInfo(guard, "Transaction replaced", QString("New transaction ID: %1").arg(newTxid));
        if (self) emit self->sent(newTxid);
    });
}

}
