// SPDX-License-Identifier: BSD-3-Clause
// SPDX-FileCopyrightText: The Biscuit developers

#include "TronWallet.h"

#include <algorithm>
#include <limits>
#include <memory>

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QRandomGenerator>
#include <QUrl>

#include "core/WalletFile.h"
#include "utils/Networking.h"
#include "utils/TorManager.h"
#include "utils/config.h"

namespace biscuit::coins {

using namespace tron;

namespace {
    constexpr int refreshIntervalMs = 30 * 1000;
    // TronGrid's history allows few requests without a key: every 4th refresh.
    constexpr int historyEvery = 4;
    constexpr int historyLimit = 50;
    // A first balance that failed is asked again after 3 s, 6 s, 12 s…
    constexpr int nodeRetryMs = 3 * 1000;
    // TronGrid answers nothing for 5 s after too many requests: its history
    // is asked again a little later, a few times, not at the next turn.
    constexpr int historyRetryMs = 7 * 1000;
    constexpr int historyRetries = 4;
    // A node that does not answer: the next one (Tor is slower).
    int timeoutMs() { return conf()->get(Config::proxy).toInt() == Config::Proxy::Tor ? 40 * 1000 : 12 * 1000; }
    void abortLate(QNetworkReply *reply) { QTimer::singleShot(timeoutMs(), reply, &QNetworkReply::abort); }
    // A transaction is refused by the network after its expiration; past it
    // (and a margin for the last blocks), a send not seen never will be.
    constexpr qint64 expirationMs = 120 * 1000;
    constexpr qint64 expiredMarginMs = 60 * 1000;
    // A USDT send, with the contract's surcharge (measured on 2026-12-10): to
    // an address that holds USDT, and to one that holds none.
    constexpr qint64 usdtEnergyToHolder = 64285;
    constexpr qint64 usdtEnergyToEmpty = 130285;
    constexpr qint64 typicalTrxBytes = 267;
    constexpr qint64 typicalUsdtBytes = 345;

    QByteArray historyKey(const HistoryEntry &e) { return e.txid + e.asset.toLatin1(); }

    QJsonObject toJson(const HistoryEntry &e) {
        return {{"txid", QString::fromLatin1(e.txid.toHex())}, {"asset", e.asset}, {"in", e.incoming},
                {"amount", eth::formatAmount(e.amount, 0)}, {"fee", QString::number(e.fee)},
                {"party", addressText(e.counterparty)},
                {"time", e.time.isValid() ? e.time.toString(Qt::ISODate) : QString()},
                {"block", QString::number(e.block)}, {"failed", e.failed}};
    }

    std::optional<HistoryEntry> fromJson(const QJsonObject &o) {
        HistoryEntry e;
        bool ok1 = false, ok2 = false;
        e.txid = QByteArray::fromHex(o.value("txid").toString().toLatin1());
        e.asset = o.value("asset").toString();
        e.incoming = o.value("in").toBool();
        const auto amount = eth::parseAmount(o.value("amount").toString(), 0);
        e.fee = o.value("fee").toString().toLongLong(&ok1);
        e.block = o.value("block").toString().toULongLong(&ok2);
        const auto party = parseAddress(o.value("party").toString());
        e.time = QDateTime::fromString(o.value("time").toString(), Qt::ISODate);
        e.failed = o.value("failed").toBool();
        if (!amount || !ok1 || !ok2 || !party || e.txid.size() != 32 || (e.asset != "TRX" && e.asset != usdt().symbol)) {
            return std::nullopt;
        }
        e.amount = *amount;
        e.counterparty = *party;
        return e;
    }

    QString money(u128 amount, const QString &asset) {
        return QString("%1 %2").arg(eth::formatAmount(amount, TronWallet::decimals(asset)), asset);
    }
}

TronWallet::TronWallet(Account account, const QJsonObject &cache, QObject *parent)
    : QObject(parent)
    , m_account(std::move(account))
{
    m_address = m_account.address(0);
    m_node = int(QRandomGenerator::global()->bounded(quint32(defaultNodes().size())));
    bool ok = false;
    const qint64 balance = cache.value("balance").toString().toLongLong(&ok);
    if (ok && balance >= 0) m_balance = balance;
    if (const auto usdt = eth::parseAmount(cache.value("usdt").toString(), 0)) m_usdt = *usdt;
    m_exists = cache.value("exists").toBool();
    m_controlled = cache.value("controlled").toBool(true);
    for (const QJsonValue &v : cache.value("history").toArray()) {
        if (const auto e = fromJson(v.toObject())) m_history.insert(historyKey(*e), *e);
    }
    for (const QJsonValue &v : cache.value("sent").toArray()) {
        const QJsonObject o = v.toObject();
        const auto e = fromJson(o.value("entry").toObject());
        const qint64 expiration = o.value("expiration").toString().toLongLong(&ok);
        if (e && ok) m_sent.insert(historyKey(*e), {*e, expiration});
    }

    m_timer.setInterval(refreshIntervalMs);
    connect(&m_timer, &QTimer::timeout, this, &TronWallet::refresh);
    // Tor mode: start as soon as Tor is connected.
    connect(torManager(), &TorManager::connectionStateChanged, this, [this](bool connected) {
        if (connected && m_running) refresh();
    });
}

int TronWallet::decimals(const QString &asset) {
    return asset == usdt().symbol ? usdt().decimals : trxDecimals;
}

u128 TronWallet::balance(const QString &asset) const {
    return asset == usdt().symbol ? m_usdt : u128(m_balance);
}

QString TronWallet::nodeName() const {
    const QStringList list = nodes();
    return list.isEmpty() ? QString() : QUrl(list.at(m_node % list.size())).host();
}

QList<HistoryEntry> TronWallet::history() const {
    QList<HistoryEntry> list = m_history.values();
    for (const Sent &s : m_sent) {
        if (!m_history.contains(historyKey(s.entry))) list << s.entry;
    }
    std::sort(list.begin(), list.end(), [](const HistoryEntry &a, const HistoryEntry &b) {
        const qint64 ta = a.time.isValid() ? a.time.toMSecsSinceEpoch() : std::numeric_limits<qint64>::max();
        const qint64 tb = b.time.isValid() ? b.time.toMSecsSinceEpoch() : std::numeric_limits<qint64>::max();
        return ta != tb ? ta > tb : a.txid < b.txid;
    });
    return list;
}

std::optional<qint64> TronWallet::estimatedFee(const QString &asset) const {
    if (!m_resources || !m_params) {
        return std::nullopt;
    }
    if (asset == usdt().symbol) {
        return usdtFees()->toEmpty;
    }
    return trxTransferFee(typicalTrxBytes, true, *m_resources, *m_params);
}

std::optional<TronWallet::UsdtFees> TronWallet::usdtFees() const {
    if (!m_resources || !m_params) {
        return std::nullopt;
    }
    return UsdtFees{tokenTransferFee(typicalUsdtBytes, usdtEnergyToHolder, *m_resources, *m_params),
                    tokenTransferFee(typicalUsdtBytes, usdtEnergyToEmpty, *m_resources, *m_params)};
}

void TronWallet::priceSend(const QString &asset, const QString &address) {
    const auto recipient = parseAddress(address);
    if (!recipient || *recipient == m_address || tokenByContract(*recipient) || m_status != Status::Synchronized) {
        return;
    }
    const QByteArray to = *recipient;
    const QByteArray key = asset.toLatin1() + to;
    if (m_pricing.contains(key)) {
        return;
    }
    if (asset == "TRX") {
        if (m_recipients.contains(to)) return;
        m_pricing.insert(key);
        post("/wallet/getaccount", {{"address", tron::addressText(to)}, {"visible", true}}, [this, key, to](auto reply, auto) {
            m_pricing.remove(key);
            if (const auto theirs = reply ? parseAccount(*reply) : std::nullopt) {
                m_recipients.insert(to, theirs->exists);
                emit updated();
            }
        });
        return;
    }
    // The node runs a transfer of the smallest amount; without any USDT here
    // it would fail, and tell nothing.
    if (asset != usdt().symbol || m_usdt == 0 || m_energyTo.contains(to)) {
        return;
    }
    m_pricing.insert(key);
    const QString parameter = QString::fromLatin1(trc20TransferData(to, 1).mid(4).toHex());
    post("/wallet/triggerconstantcontract",
         {{"owner_address", addressText()}, {"contract_address", tron::addressText(usdt().contract)},
          {"function_selector", "transfer(address,uint256)"}, {"parameter", parameter}, {"visible", true}},
         [this, key, to](auto reply, auto) {
        m_pricing.remove(key);
        const auto result = reply ? parseConstantResult(*reply) : std::nullopt;
        if (result && result->energyUsed > 0) {
            m_energyTo.insert(to, result->energyUsed);
            emit updated();
        }
    });
}

std::optional<qint64> TronWallet::feeTo(const QString &asset, const QString &address) const {
    const auto recipient = parseAddress(address);
    if (!recipient || !m_resources || !m_params) {
        return std::nullopt;
    }
    if (asset == "TRX") {
        const auto it = m_recipients.constFind(*recipient);
        return it == m_recipients.constEnd() ? std::nullopt
               : std::optional<qint64>(trxTransferFee(typicalTrxBytes, *it, *m_resources, *m_params));
    }
    const auto it = m_energyTo.constFind(*recipient);
    return it == m_energyTo.constEnd() ? std::nullopt
           : std::optional<qint64>(tokenTransferFee(typicalUsdtBytes, *it, *m_resources, *m_params));
}

void TronWallet::setCustomNode(const QString &url) {
    if (url.trimmed() != m_customNode) {
        m_customNode = url.trimmed();
        m_node = 0;
        if (m_running) refresh();
    }
}

QStringList TronWallet::nodes() const {
    return m_customNode.isEmpty() ? defaultNodes() : QStringList{m_customNode};
}

bool TronWallet::networkAllowed() const {
    if (conf()->get(Config::offlineMode).toBool()) {
        return false;
    }
    if (conf()->get(Config::proxy).toInt() != Config::Proxy::Tor) {
        return true;
    }
    // Tor mode: wait for Tor. "Onion services only": no built-in node is one.
    const bool onionOnly = conf()->get(Config::torOnlyAllowOnion).toBool();
    return torManager()->torConnected && (!onionOnly || QUrl(m_customNode).host().endsWith(".onion"));
}

void TronWallet::setStatus(Status status) {
    if (status != m_status) {
        m_status = status;
        emit statusChanged(status);
    }
}

void TronWallet::start() {
    if (m_running) {
        return;
    }
    m_running = true;
    m_refreshes = 0;
    m_timer.start();
    refresh();
}

void TronWallet::stop() {
    m_running = false;
    m_timer.stop();
    ++m_generation;
    setStatus(Status::Disconnected);
}

void TronWallet::refresh() {
    if (!m_running || !networkAllowed()) {
        return;
    }
    if (m_status == Status::Disconnected) {
        setStatus(Status::Connecting);
    }
    ++m_generation;
    refreshNode();
    if (m_refreshes++ % historyEvery == 0) {
        m_historyRetries = 0;
        refreshHistory();
    }
    if (!m_sent.isEmpty()) {
        checkSent();
    }
}

// ------------------------------------------------------------------ network

void TronWallet::post(const QString &path, const QJsonObject &body, Done done, int attempt) {
    const QStringList list = nodes();
    if (list.isEmpty() || !networkAllowed()) {
        done(std::nullopt, "Tron is offline");
        return;
    }
    const int node = m_node % list.size();
    const QString base = list.at(node);
    auto send = [this, path, body, done, attempt, list, node, base] {
        QNetworkReply *reply = Networking(this).postJson(this, base + path, body);
        if (!reply) {
            done(std::nullopt, "Tron is offline");
            return;
        }
        abortLate(reply);
        connect(reply, &QNetworkReply::finished, this, [this, reply, path, body, done, attempt, list, node] {
            reply->deleteLater();
            const QJsonDocument doc = QJsonDocument::fromJson(reply->readAll());
            if (reply->error() != QNetworkReply::NoError || !doc.isObject()) {
                // This node is down, limits us or blocks us: the next one, once round.
                if (m_node % list.size() == node) {
                    m_node = (node + 1) % list.size();
                }
                if (attempt + 1 < list.size()) {
                    post(path, body, done, attempt + 1);
                } else {
                    done(std::nullopt, "No Tron node answered. Check your connection.");
                }
                return;
            }
            done(doc.object(), {});
        });
    };
    // Each node once per session: its block 0 must be Tron's, never another chain's.
    checkNode(base, [this, send, path, body, done, attempt, list, node](bool ok) {
        if (ok) {
            send();
            return;
        }
        if (m_node % list.size() == node) {
            m_node = (node + 1) % list.size();
        }
        if (attempt + 1 < list.size()) {
            post(path, body, done, attempt + 1);
        } else {
            done(std::nullopt, "No Tron node answered. Check your connection.");
        }
    });
}

void TronWallet::checkNode(const QString &base, std::function<void(bool)> done) {
    if (m_checkedNodes.contains(base)) {
        done(true);
        return;
    }
    // One request for everyone who waits: the first refresh asks four
    // questions at once, and nodes limit bursts.
    m_nodeChecks[base].append(std::move(done));
    if (m_nodeChecks[base].size() > 1) {
        return;
    }
    const auto finish = [this, base](bool ok) {
        if (ok) m_checkedNodes.insert(base);
        const auto waiting = m_nodeChecks.take(base);
        for (const auto &each : waiting) each(ok);
    };
    QNetworkReply *reply = Networking(this).postJson(this, base + "/wallet/getblockbynum", QJsonObject{{"num", 0}});
    if (!reply) {
        finish(false);
        return;
    }
    abortLate(reply);
    connect(reply, &QNetworkReply::finished, this, [reply, finish] {
        reply->deleteLater();
        const auto genesis = parseBlock(QJsonDocument::fromJson(reply->readAll()).object());
        finish(genesis && QString::fromLatin1(genesis->id.toHex()) == mainnetGenesisBlockId);
    });
}

void TronWallet::getHistory(const QString &url, Done done) {
    if (!networkAllowed()) {
        done(std::nullopt, "Tron is offline");
        return;
    }
    QNetworkReply *reply = Networking(this).getJson(this, url);
    if (!reply) {
        done(std::nullopt, "Tron is offline");
        return;
    }
    abortLate(reply);
    connect(reply, &QNetworkReply::finished, this, [reply, done] {
        reply->deleteLater();
        const QJsonDocument doc = QJsonDocument::fromJson(reply->readAll());
        if (reply->error() != QNetworkReply::NoError || !doc.isObject()) {
            done(std::nullopt, reply->errorString());   // 429: asked again at the next turn
            return;
        }
        done(doc.object(), {});
    });
}

void TronWallet::refreshNode() {
    // Balances, resources and prices, applied together once every answer is in.
    struct Pending {
        int remaining = 4;
        std::optional<AccountInfo> account;
        std::optional<Resources> resources;
        std::optional<ChainParameters> params;
        std::optional<u128> usdt;
    };
    auto state = std::make_shared<Pending>();
    const quint64 generation = m_generation;
    auto finish = [this, state, generation] {
        if (--state->remaining > 0 || generation != m_generation) {
            return;
        }
        if (!state->account || !state->resources || !state->params || !state->usdt) {
            if (m_status != Status::Synchronized) {
                // No balance yet: again soon, not at the next turn.
                setStatus(Status::Connecting);
                const int delay = nodeRetryMs << std::min(m_nodeRetries++, 3);
                QTimer::singleShot(delay, this, [this, generation] {
                    if (m_running && networkAllowed() && generation == m_generation) {
                        ++m_generation;
                        refreshNode();
                    }
                });
            }
            return;
        }
        m_nodeRetries = 0;
        const bool changed = m_balance != state->account->balance || m_usdt != *state->usdt
                             || m_exists != state->account->exists || m_controlled != state->account->controlledBy(m_address);
        m_balance = state->account->balance;
        m_exists = state->account->exists;
        m_controlled = state->account->controlledBy(m_address);
        m_usdt = *state->usdt;
        m_resources = state->resources;
        m_params = state->params;
        setStatus(Status::Synchronized);
        emit updated();
        if (changed) emit cacheChanged();
    };
    const QJsonObject self{{"address", addressText()}, {"visible", true}};
    post("/wallet/getaccount", self, [state, finish](auto reply, auto) {
        state->account = reply ? parseAccount(*reply) : std::nullopt;
        finish();
    });
    post("/wallet/getaccountresource", self, [state, finish](auto reply, auto) {
        state->resources = reply ? parseResources(*reply) : std::nullopt;
        finish();
    });
    post("/wallet/getchainparameters", {}, [state, finish](auto reply, auto) {
        state->params = reply ? parseChainParameters(*reply) : std::nullopt;
        finish();
    });
    // balanceOf(self), run by the node without a transaction.
    const QString parameter = QString::fromLatin1(QByteArray(12, '\0').toHex() + m_address.mid(1).toHex());
    post("/wallet/triggerconstantcontract",
         {{"owner_address", addressText()}, {"contract_address", tron::addressText(usdt().contract)},
          {"function_selector", "balanceOf(address)"}, {"parameter", parameter}, {"visible", true}},
         [state, finish](auto reply, auto) {
        const auto result = reply ? parseConstantResult(*reply) : std::nullopt;
        state->usdt = result ? eth::parseUint256(result->result) : std::nullopt;
        finish();
    });
}

void TronWallet::refreshHistory() {
    if (m_fetching) {
        return;
    }
    // USDT first, then TRX with the fees of every send. The latest 50 of
    // each: older ones are on Tronscan.
    m_fetching = true;
    const QString base = QString("%1/v1/accounts/%2/transactions").arg(historyApi, addressText());
    const QString tokens = QString("%1/trc20?limit=%2&contract_address=%3").arg(base).arg(historyLimit).arg(tron::addressText(usdt().contract));
    getHistory(tokens, [this, base](auto reply, auto) {
        const auto transfers = reply ? parseTokenTransfers(*reply, m_address) : std::nullopt;
        if (!transfers) {
            m_fetching = false;
            retryHistory();
            return;
        }
        // A pause between the two: TronGrid counts requests per second.
        QTimer::singleShot(1500, this, [this, base, transfers] {
            getHistory(QString("%1?limit=%2").arg(base).arg(historyLimit), [this, transfers](auto reply, auto) {
                m_fetching = false;
                const auto page = reply ? parseTransactions(*reply, m_address) : std::nullopt;
                if (!page) {
                    retryHistory();
                    return;
                }
                bool changed = false;
                QList<HistoryEntry> all = *transfers;
                all << page->transfers;
                for (HistoryEntry e : all) {
                    if (!e.incoming && page->fees.contains(e.txid)) e.fee = page->fees.value(e.txid);
                    const QByteArray key = historyKey(e);
                    const auto known = m_history.constFind(key);
                    // TronGrid's token list gives no fee: keep the one we know.
                    if (known != m_history.constEnd() && e.fee == 0) e.fee = known->fee;
                    if (known == m_history.constEnd() || known->fee != e.fee || known->failed != e.failed || known->time != e.time) {
                        m_history.insert(key, e);
                        changed = true;
                    }
                    changed = m_sent.remove(key) > 0 || changed;
                }
                if (changed) {
                    emit updated();
                    emit cacheChanged();
                }
            });
        });
    });
}

void TronWallet::retryHistory() {
    if (m_historyRetries >= historyRetries) {
        return;   // at the next turn
    }
    ++m_historyRetries;
    // Not all wallets at the same instant.
    const int delay = historyRetryMs + QRandomGenerator::global()->bounded(3000);
    QTimer::singleShot(delay, this, [this] {
        if (m_running && networkAllowed()) refreshHistory();
    });
}

void TronWallet::checkSent() {
    // Each send not listed yet: in a block (and how it went), or expired.
    for (auto it = m_sent.cbegin(); it != m_sent.cend(); ++it) {
        const QByteArray key = it.key();
        const Sent sent = it.value();
        post("/wallet/gettransactioninfobyid", {{"value", QString::fromLatin1(sent.entry.txid.toHex())}},
             [this, key, sent](auto reply, auto) {
            const auto info = reply ? parseTransactionInfo(*reply, sent.entry.txid) : std::nullopt;
            if (!info || !m_sent.contains(key)) {
                return;
            }
            HistoryEntry e = sent.entry;
            if (info->found) {
                e.block = info->block;
                e.time = info->time;
                e.fee = info->fee;
                e.failed = info->failed;
            } else if (QDateTime::currentMSecsSinceEpoch() > sent.expiration + expiredMarginMs) {
                e.failed = true;   // never in a block: nothing left the wallet
            } else {
                return;
            }
            m_sent.remove(key);
            m_history.insert(key, e);
            emit updated();
            emit cacheChanged();
        });
    }
}

// --------------------------------------------------------------------- send

void TronWallet::planSend(const QString &asset, const QString &address, const QString &amountText,
                          std::function<void(std::optional<Plan>, const QString &)> done) {
    if (m_status != Status::Synchronized || !m_resources || !m_params) {
        done(std::nullopt, "Wait until Tron is synchronized, then try again.");
        return;
    }
    if (!m_controlled) {
        done(std::nullopt, "This Tron account is controlled by other keys: its permissions were changed, so this seed "
                           "can no longer send from it. If someone gave you these words, it is a known scam: the funds "
                           "on it cannot be moved with them.");
        return;
    }
    if (asset != "TRX" && asset != usdt().symbol) {
        done(std::nullopt, QString("Biscuit does not send %1 on Tron.").arg(asset));
        return;
    }
    QString error;
    const auto recipient = parseAddress(address, &error);
    if (!recipient) {
        done(std::nullopt, error);
        return;
    }
    if (*recipient == m_address) {
        done(std::nullopt, "This is the address of this wallet.");
        return;
    }
    if (tokenByContract(*recipient)) {
        done(std::nullopt, "This is the address of the USDT contract, not of a person: anything sent there is lost.");
        return;
    }
    const bool all = amountText.trimmed().compare("all", Qt::CaseInsensitive) == 0;
    const auto amount = all ? std::optional<u128>(0) : eth::parseAmount(amountText.trimmed(), decimals(asset));
    if (!amount || (!all && *amount == 0)) {
        done(std::nullopt, QString("Enter an amount in %1, with at most %2 decimals.").arg(asset).arg(decimals(asset)));
        return;
    }

    Plan plan;
    plan.asset = asset;
    plan.recipient = *recipient;
    plan.amount = *amount;
    plan.tx.owner = m_address;
    // A recent block: the transaction is valid on this chain, for 2 minutes.
    post("/wallet/getnowblock", {}, [this, plan, all, done](auto reply, const QString &err) mutable {
        const auto block = reply ? parseBlock(*reply) : std::nullopt;
        if (!block) {
            done(std::nullopt, err.isEmpty() ? QString("The Tron node gave no recent block.") : err);
            return;
        }
        plan.tx.setReferenceBlock(block->id);
        plan.tx.timestamp = block->timestamp;
        plan.tx.expiration = block->timestamp + expirationMs;
        if (plan.asset == "TRX") {
            // Whether the recipient exists: opening an address costs 1 TRX more.
            post("/wallet/getaccount", {{"address", tron::addressText(plan.recipient)}, {"visible", true}},
                 [this, plan, all, done](auto reply, const QString &err) mutable {
                const auto theirs = reply ? parseAccount(*reply) : std::nullopt;
                if (!theirs) {
                    done(std::nullopt, err.isEmpty() ? QString("The Tron node did not answer.") : err);
                    return;
                }
                plan.newRecipient = !theirs->exists;
                finishPlan(plan, all, done);
            });
            return;
        }
        finishPlan(plan, all, done);
    });
}

void TronWallet::finishPlan(Plan plan, bool all, std::function<void(std::optional<Plan>, const QString &)> done) {
    const QString trxBalance = money(u128(m_balance), "TRX");
    if (plan.asset == "TRX") {
        plan.tx.type = ContractType::Transfer;
        plan.tx.to = plan.recipient;
        // Priced at the largest amount it can be: its encoding is then at
        // least as long as the real one, so the fee is never short.
        plan.tx.amount = std::max<qint64>(1, m_balance);
        plan.fee = trxTransferFee(bandwidthOf(plan.tx), !plan.newRecipient, *m_resources, *m_params);
        if (all) {
            if (m_balance <= plan.fee) {
                done(std::nullopt, QString("Not enough TRX to pay the network fee (%1).").arg(money(u128(plan.fee), "TRX")));
                return;
            }
            plan.amount = u128(m_balance - plan.fee);
        } else if (plan.amount > u128(m_balance) || u128(m_balance) - plan.amount < u128(plan.fee)) {
            done(std::nullopt, QString("Not enough TRX: %1, plus %2 burned for the network. This wallet has %3.")
                               .arg(money(plan.amount, "TRX"), money(u128(plan.fee), "TRX"), trxBalance));
            return;
        }
        plan.tx.amount = qint64(plan.amount);
        done(plan, {});
        return;
    }

    // USDT: the node runs the transfer to tell its energy.
    if (all) plan.amount = m_usdt;
    if (plan.amount == 0 || plan.amount > m_usdt) {
        done(std::nullopt, QString("Not enough USDT: this wallet has %1.").arg(money(m_usdt, "USDT")));
        return;
    }
    plan.tx.type = ContractType::TriggerSmartContract;
    plan.tx.to = usdt().contract;
    plan.tx.data = trc20TransferData(plan.recipient, plan.amount);
    const QString parameter = QString::fromLatin1(plan.tx.data.mid(4).toHex());
    post("/wallet/triggerconstantcontract",
         {{"owner_address", addressText()}, {"contract_address", tron::addressText(usdt().contract)},
          {"function_selector", "transfer(address,uint256)"}, {"parameter", parameter}, {"visible", true}},
         [this, plan, trxBalance, done](auto reply, const QString &err) mutable {
        const auto result = reply ? parseConstantResult(*reply) : std::nullopt;
        if (!result || result->energyUsed <= 0) {
            done(std::nullopt, err.isEmpty() ? QString("The Tron node could not price this USDT send.") : err);
            return;
        }
        m_energyTo.insert(plan.recipient, result->energyUsed);
        plan.tx.feeLimit = feeLimitFor(result->energyUsed, *m_params);
        plan.feeLimit = plan.tx.feeLimit;
        plan.fee = tokenTransferFee(bandwidthOf(plan.tx), result->energyUsed, *m_resources, *m_params);
        if (plan.fee >= maximumFeeLimit) {
            done(std::nullopt, "Sending USDT on Tron would cost more than 100 TRX right now. Try again later.");
            return;
        }
        if (u128(m_balance) < u128(plan.fee)) {
            done(std::nullopt, QString("Sending USDT on Tron burns about %1 for the network, paid in TRX. This wallet has %2: "
                                       "receive some TRX on this address first.").arg(money(u128(plan.fee), "TRX"), trxBalance));
            return;
        }
        done(plan, {});
    });
}

void TronWallet::broadcast(const Plan &plan, std::function<void(const QString &, const QString &)> done) {
    QByteArray key = m_account.privateKey(0);
    QString error;
    const auto signedTx = sign(plan.tx, key, &error);
    walletfile::wipe(key);
    if (!signedTx) {
        done({}, error);
        return;
    }
    // The final check: the signed bytes, read back, say exactly what the user
    // confirmed, from this wallet.
    const auto check = decode(*signedTx);
    bool matches = check && check->tx == plan.tx && check->from == m_address;
    if (matches && plan.asset == "TRX") {
        matches = check->tx.type == ContractType::Transfer && check->tx.to == plan.recipient && u128(check->tx.amount) == plan.amount;
    } else if (matches) {
        const auto transfer = decodeTrc20Transfer(check->tx.data);
        matches = check->tx.type == ContractType::TriggerSmartContract && check->tx.to == usdt().contract && check->tx.amount == 0
                  && transfer && transfer->first == plan.recipient && transfer->second == plan.amount
                  && check->tx.feeLimit == plan.feeLimit && plan.feeLimit <= maximumFeeLimit;
    }
    if (!matches) {
        done({}, "The signed transaction does not match what you confirmed. Nothing was sent.");
        return;
    }

    // To every node at once: the first that accepts it is enough.
    const QByteArray txid = check->txid;
    const QString hex = QString::fromLatin1(signedTx->toHex());
    const QStringList list = nodes();
    struct Pending {
        int remaining = 0;
        bool answered = false;
        QString firstError;
    };
    auto state = std::make_shared<Pending>();
    state->remaining = int(list.size());
    Sent sent;
    sent.entry.txid = txid;
    sent.entry.asset = plan.asset;
    sent.entry.amount = plan.amount;
    sent.entry.fee = plan.fee;
    sent.entry.counterparty = plan.recipient;
    sent.expiration = plan.tx.expiration;
    for (const QString &url : list) {
        QNetworkReply *reply = Networking(this).postJson(this, url + "/wallet/broadcasthex", QJsonObject{{"transaction", hex}});
        if (!reply) {
            --state->remaining;
            continue;
        }
        connect(reply, &QNetworkReply::finished, this, [this, reply, state, txid, sent, done] {
            reply->deleteLater();
            const Broadcast result = parseBroadcast(QJsonDocument::fromJson(reply->readAll()).object(), txid);
            if (result.accepted && !state->answered) {
                state->answered = true;
                m_sent.insert(historyKey(sent.entry), sent);
                emit updated();
                emit cacheChanged();
                done(QString::fromLatin1(txid.toHex()), {});
                QTimer::singleShot(5000, this, &TronWallet::refresh);
            } else if (!result.accepted && state->firstError.isEmpty()) {
                state->firstError = result.error.isEmpty() ? reply->errorString() : result.error;
            }
            if (--state->remaining == 0 && !state->answered) {
                done({}, state->firstError.isEmpty() ? QString("No Tron node answered.") : state->firstError);
            }
        });
    }
    if (state->remaining == 0) {
        done({}, "Tron is offline");
    }
}

QJsonObject TronWallet::cache() const {
    QJsonArray history, sent;
    for (const HistoryEntry &e : m_history) history.append(toJson(e));
    for (const Sent &s : m_sent) sent.append(QJsonObject{{"entry", toJson(s.entry)}, {"expiration", QString::number(s.expiration)}});
    return {{"balance", QString::number(m_balance)}, {"usdt", eth::formatAmount(m_usdt, 0)}, {"exists", m_exists},
            {"controlled", m_controlled}, {"history", history}, {"sent", sent}};
}

}
