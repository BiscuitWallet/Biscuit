// SPDX-License-Identifier: BSD-3-Clause
// SPDX-FileCopyrightText: The Biscuit developers

#ifndef BISCUIT_COINVAULT_H
#define BISCUIT_COINVAULT_H

#include <functional>
#include <memory>
#include <optional>

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QTimer>

#include "CoinWallet.h"
#include "EthWallet.h"
#include "Assets.h"
#include "SolWallet.h"
#include "TronWallet.h"
#include "WalletFile.h"

class Wallet;

namespace biscuit::coins {

// Coins a wallet can hold besides Monero, in the order they are shown.
const QList<const CoinParams *> &walletCoins();
// "Bitcoin", "Bitcoin and Litecoin"…
QString coinNames(const QList<const CoinParams *> &coins);
// The coin of a ticker: "BTC" -> Bitcoin; "USDT", "USDC" and the assets on
// Arbitrum ("ETH.ARB", "USDT.ARB"…) -> Ethereum, whose wallets hold them;
// "USDT.TRX" -> Tron. nullptr for Monero or anything else.
const CoinParams *coinOfTicker(const QString &ticker);

// The BTC/LTC side of a Monero wallet: a companion file "<wallet>.btcltc"
// next to the Monero wallet, encrypted with the same password.
//
// It holds the main BTC/LTC seed, with a wallet for each coin the user added
// to it (Bitcoin, Litecoin or both: none is required, Monero works alone),
// and any other Bitcoin or Litecoin wallet the user added from its own seed.
// One wallet per coin is selected: Receive, Send, History and Swap use it.
//
// The seed words are never kept in memory: only the derived keys are. They
// are shown again only after the password is typed again (revealMnemonic).
class CoinVault : public QObject {
    Q_OBJECT

public:
    // One vault per open Monero wallet, destroyed with it.
    static CoinVault *forWallet(Wallet *wallet);

    QString path() const;
    bool exists() const;
    bool isUnlocked() const { return m_session.has_value(); }

    // Creates the file from a new or restored BIP39 seed, with a wallet for
    // each of `coins` (at least one). `password` must be the Monero wallet
    // password (checked).
    bool setUp(const QString &mnemonic, const QString &passphrase, const QString &password,
               const QList<const CoinParams *> &coins, QString *error);
    bool unlock(const QString &password, QString *error);
    void lock();

    // True if `password` opens the file (or there is no file).
    bool checkPassword(const QString &password) const;
    // Re-encrypts the file with a new password (new salt and key). Call after
    // the Monero wallet password was changed.
    bool changePassword(const QString &oldPassword, const QString &newPassword, QString *error);

    // Seed and optional passphrase, read from the file with the password: the
    // main seed, or with `id` the seed of a wallet added with addWallet.
    std::optional<QPair<QString, QString>> revealMnemonic(const QString &password, QString *error,
                                                          const QString &id = {}) const;
    // BIP39 seed (64 bytes) of one wallet, read from the file (vault
    // unlocked). For the atomic swap helper, which spends from that wallet.
    // The caller wipes it (walletfile::wipe) once handed over.
    std::optional<QByteArray> bip39Seed(const QString &id, QString *error) const;

    // Whether a coin is in this wallet. While the file is locked, which coins
    // it holds is not known (the list is encrypted too).
    enum class CoinState { NotAdded, Locked, Ready };
    CoinState coinState(const CoinParams &params) const;
    bool hasCoin(const CoinParams &params) const { return coinState(params) == CoinState::Ready; }
    // Adds a coin on the main seed (vault unlocked): same words, so the
    // user's paper backup already covers it.
    bool addCoin(const CoinParams &params, QString *error);
    // The same for any ticker of the coin buttons: BTC, LTC, ETH, and the
    // other Ethereum assets (eth::allAssets: USDT, USDC, ETH.ARB, USDT.ARB…),
    // which are added one by one on top of Ethereum.
    CoinState assetState(const QString &ticker) const;
    // Shows an Ethereum asset in this wallet (vault unlocked, Ethereum
    // added), or hides it. Its coins stay on the address either way. A token
    // on Arbitrum brings ETH on Arbitrum, which pays its fees; hiding ETH on
    // Arbitrum hides them too. Arbitrum is only contacted while shown.
    bool setTokenEnabled(const QString &symbol, bool enabled, QString *error);
    QStringList enabledTokens() const { return m_tokens; }
    // A tab of the coin pickers: a coin ticker, or an Ethereum asset on all
    // its networks ("ETH", "USDT", "USDC"): Ready when it is on at least one.
    CoinState tabState(const QString &ticker) const;
    // The networks of an asset shown in this wallet ("USDT" -> "USDT",
    // "USDT.ARB"), in eth::networks() order.
    QStringList enabledAssets(const QString &symbol) const;
    // Shows or hides an asset on every network at once ("USDT": USDT and
    // USDT.ARB), the way setTokenEnabled does for one of them.
    bool setAssetsEnabled(const QStringList &assetIds, bool enabled, QString *error);

    // Coins on the main seed, e.g. "Bitcoin and Litecoin" (every coin while locked).
    QString mainSeedCoinsText() const;
    QList<const CoinParams *> mainSeedCoins() const;

    struct Entry {
        QString id;          // "main-BTC", "main-LTC", "main-ETH" or a random id
        QString name;        // shown on the wallet buttons
        bool mainSeed = false;
        const CoinParams *params = nullptr;
        CoinWallet *wallet = nullptr;   // Bitcoin or Litecoin
        EthWallet *eth = nullptr;       // Ethereum
        EthWallet *arb = nullptr;       // the same keys on Arbitrum
        SolWallet *sol = nullptr;       // Solana
        TronWallet *trx = nullptr;      // Tron
        // Its wallet on `network` (Ethereum entries only).
        EthWallet *on(const eth::Network &network) const { return &network == &eth::mainnet() ? eth : arb; }
        // First address: tells two wallets of the same seed apart.
        QString firstAddress() const;
    };

    // Selected wallet of each coin (nullptr while locked).
    CoinWallet *bitcoin() const { return wallet(coins::bitcoin()); }
    CoinWallet *litecoin() const { return wallet(coins::litecoin()); }
    // The selected Ethereum wallet (nullptr while locked or not added).
    EthWallet *ethereum() const;
    // The selected Solana wallet (nullptr while locked or not added).
    SolWallet *solana() const;
    // The selected Tron wallet (nullptr while locked or not added).
    TronWallet *tronWallet() const;
    // An asset of the tabs ("USDT.ARB", "USDT.TRX"…): in the selected wallet
    // of its coin, or in all of them together.
    eth::u128 selectedAssetBalance(const QString &assetId) const;
    eth::u128 assetBalance(const QString &assetId) const;   // also "TRX"
    // The selected Ethereum wallet on the network of an asset ("USDT.ARB":
    // Arbitrum). nullptr while locked, not added, or an unknown asset.
    EthWallet *evmWallet(const QString &assetId) const;
    // An asset ("ETH", "USDT.ARB"…), all the Ethereum wallets together.
    eth::u128 ethereumBalance(const QString &assetId) const;
    // An Arbitrum asset is shown: the Arbitrum wallets run.
    bool arbitrumEnabled() const;
    CoinWallet *wallet(const CoinParams &params) const;
    QString selectedId(const CoinParams &params) const;
    QString selectedName(const CoinParams &params) const;
    void select(const CoinParams &params, const QString &id);

    // Every wallet of a coin, main seed first, then in the order added.
    QList<Entry> wallets(const CoinParams &params) const;
    // Every Bitcoin and Litecoin wallet (Ethereum: wallets(ethereum())).
    QList<CoinWallet *> allWallets() const;
    // Suggested name for the next wallet of a coin, e.g. "Litecoin 2".
    QString nextName(const CoinParams &params) const;

    // Adds a Bitcoin, Litecoin or Ethereum wallet from its own BIP39 seed
    // (vault unlocked), and selects it. The seed is stored in the encrypted file.
    bool addWallet(const CoinParams &params, const QString &name, const QString &mnemonic,
                   const QString &passphrase, QString *error);
    // Removes a wallet. An added one: its seed is erased from the file (the
    // user needs their own backup to add it again). The main one of a coin:
    // that coin leaves the main seed, which stays for the other coins. The
    // last wallet of all: the file is deleted, as if nothing was ever added.
    bool removeWallet(const QString &id, QString *error);
    // Removes every wallet of a coin, as removeWallet() one by one. Nothing
    // is removed if one of them is in use (an atomic swap).
    bool removeCoin(const CoinParams &params, QString *error);
    // Renames a wallet, the main one included (its name is kept per coin).
    // Names are unique per coin.
    bool renameWallet(const QString &id, const QString &name, QString *error);

    // Address book for Bitcoin and Litecoin (Monero keeps Feather's), stored
    // in the encrypted file. Needs the vault unlocked.
    struct Contact {
        QString name;
        QString address;
    };
    QList<Contact> contacts(const CoinParams &params) const { return m_contacts.value(params.ticker); }
    bool setContacts(const CoinParams &params, const QList<Contact> &contacts, QString *error);

    // Coin control: the coins chosen in the Coins tab for the next send of
    // a coin (keys from CoinWallet::coinKey), for its selected wallet.
    // Cleared when another wallet is selected or the send is done.
    void setCoinSelection(const CoinParams &params, const QStringList &coinKeys);
    QStringList coinSelection(const CoinParams &params) const;

    // Applies the current proxy settings (Tor) to the Electrum connections.
    void applyNetworkSettings();

signals:
    void unlocked();
    void locked();
    void walletsChanged();    // added, removed or selection changed
    void walletUpdated();     // balance, history or height of any wallet
    void coinSelectionChanged();
    void contactsChanged();

private:
    explicit CoinVault(Wallet *wallet);
    bool load(const QByteArray &content, QString *error);
    bool addEntry(const QString &id, const QString &name, bool mainSeed, const CoinParams &params,
                  const QByteArray &seed, const QJsonObject &cache, QString *error);
    // Reads the file, lets `change` edit it, writes it back (vault unlocked).
    bool rewrite(const std::function<void(QJsonObject &)> &change, QString *error);
    void clearWallets();
    void scheduleSave();
    void save();

    QPointer<Wallet> m_wallet;
    std::optional<walletfile::Session> m_session;
    QList<Entry> m_entries;
    QStringList m_mainCoins;              // tickers on the main seed
    QStringList m_tokens;                 // Ethereum assets shown: "USDT", "ETH.ARB"…
    QHash<QString, QString> m_selected;   // ticker -> entry id
    struct CoinSelection { QString walletId; QStringList coinKeys; };
    QHash<QString, CoinSelection> m_coinSelection;   // ticker -> chosen coins
    QHash<QString, QList<Contact>> m_contacts;       // ticker -> address book
    QString m_created;
    QTimer m_saveTimer;
};

}

#endif // BISCUIT_COINVAULT_H
