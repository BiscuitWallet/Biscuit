// SPDX-License-Identifier: BSD-3-Clause
// SPDX-FileCopyrightText: The Biscuit developers

#ifndef BISCUIT_COINSENDCONTROLLER_H
#define BISCUIT_COINSENDCONTROLLER_H

#include <optional>

#include <QObject>
#include <QPointer>
#include <QString>

#include "AddressCheck.h"
#include "CoinParams.h"

class QWidget;
class Wallet;

namespace biscuit::coins {

class CoinWallet;
class EthWallet;

class CoinVault;

// A destination typed or pasted in the Send tab, if it is Bitcoin, Litecoin
// or Ethereum: a plain address or a BIP21 URI ("bitcoin:<address>?amount=0.01").
struct CoinDestination {
    const CoinParams *params = nullptr;
    QString address;
    QString amount;   // from the URI, empty if none
};
std::optional<CoinDestination> detectCoinDestination(const QString &text);

// The addresses of `params` the user trusts, to spot a look-alike: its
// contacts, and (Ethereum, Solana, Tron) the addresses paid before, newest
// first. Bitcoin-like history does not keep where coins went: contacts only.
QList<KnownAddress> knownAddresses(const CoinVault *vault, const CoinParams &params);

// "€0.05": an amount of a coin in the preferred currency ("less than €0.01"
// below a cent), empty while prices are unknown.
QString fiatAmount(const QString &ticker, const QString &amount);
// The same as " ≈ €0.05", to follow an amount. For fees with many decimals,
// which say little alone.
QString fiatValue(const QString &ticker, const QString &amount);
// "0.00083582512052" -> "0.00084": two significant digits, to be read at a glance.
QString shortAmount(const QString &amount);

struct FeeLevel {
    QString label;
    int targetBlocks;
};
// Labels follow the coin's block time (Bitcoin 10 min, Litecoin 2.5 min,
// Dogecoin 1 min).
QList<FeeLevel> feeLevels(const CoinParams &params);
// A fee rate as people read it: "4.0 sat/vB", or for Dogecoin "0.51 DOGE/kB"
// (Dogecoin Core's unit; `rate` is in koinu/B).
QString feeRateText(const CoinParams &params, double rate);

// Sends Bitcoin/Litecoin from the unified Send tab: checks the setup,
// plans the transaction, asks for explicit confirmation, broadcasts.
class CoinSendController : public QObject {
    Q_OBJECT

public:
    CoinSendController(Wallet *wallet, QObject *parent = nullptr);

    // Current fee rate for a target, if the coin wallet is available.
    std::optional<double> feeRate(const CoinParams &params, int targetBlocks) const;

    // `amountText` is a decimal amount or "all".
    void send(QWidget *parent, const CoinParams &params, const QString &address, const QString &amountText,
              int targetBlocks);

    // Ethereum: an asset ("ETH", "USDT", "USDC.ARB"…) from the selected
    // Ethereum wallet, on the asset's network. Asks the node for the nonce
    // and gas, shows everything, sends once confirmed.
    void sendEthereum(QWidget *parent, const QString &asset, const QString &address, const QString &amountText);
    // Solana: SOL from the selected Solana wallet. Asks the node for a recent
    // block and the recipient's balance, shows everything, sends once confirmed.
    void sendSolana(QWidget *parent, const QString &address, const QString &amountText);
    // Tron: TRX or USDT ("TRX", "USDT") from the selected Tron wallet. Asks the
    // node for a recent block, the recipient and the energy, shows the TRX
    // burned, sends once confirmed.
    void sendTron(QWidget *parent, const QString &asset, const QString &address, const QString &amountText);
    // Network fee of a typical send of `asset` now, in ETH: about / at most.
    std::optional<QPair<QString, QString>> ethereumFee(const QString &asset) const;
    // Gas price now (base fee + tip) on the network of `asset`, in gwei.
    std::optional<double> ethereumGwei(const QString &asset) const;
    // Speed up a pending Ethereum send of `eth`: shows the higher fee, sends
    // the replacement once confirmed.
    void speedUpEthereum(QWidget *parent, EthWallet *eth, const QByteArray &hash);

    // Combines coins of the selected Bitcoin/Litecoin wallet into one, sent to
    // a new address of that wallet at the slow fee: `selected` (two or more),
    // or every coin that isn't frozen. Coins worth less than their fee are
    // left out. Shows the cost and the privacy trade-off before sending.
    void consolidate(QWidget *parent, const CoinParams &params, const QStringList &selected);

    // Replace-by-fee: asks for a higher fee rate, shows the new fee, and
    // replaces the unconfirmed transaction after confirmation.
    void bumpFee(QWidget *parent, const CoinParams &params, CoinWallet *coin, const QString &txid);

    // True if this coin is in the wallet and unlocked. Otherwise offers to
    // add it or asks the password, and returns false: the coin may be ready
    // afterwards (check CoinVault::hasCoin), but not synchronized yet.
    // Also used by Swap to receive into this wallet.
    bool ensureReady(QWidget *parent, const CoinParams &params);

signals:
    void sent(const QString &txid);

private:

    QPointer<Wallet> m_wallet;
    QPointer<CoinVault> m_vault;
};

}

#endif // BISCUIT_COINSENDCONTROLLER_H
