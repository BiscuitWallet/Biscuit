<p align="center">
  <img src="src/assets/images/appicons/256x256.png" width="112" height="112" alt="Biscuit, a pixel-art bear holding a Monero coin">
</p>

<h1 align="center">Biscuit Wallet</h1>

<p align="center">
  <em>A private and modern multi-crypto desktop wallet.</em><br><br>
  <a href="https://biscuitwallet.com">Website</a> ·
  <a href="https://biscuitwallet.com/download/">Download</a> ·
  <a href="https://biscuitwallet.com/docs/">Documentation</a> ·
  <a href="https://biscuitwallet.com/journal/">Journal</a> ·
  <a href="https://biscuitwallet.com/features/">Features</a> ·
  <a href="https://biscuitwallet.com/donate/">Donate</a>
</p>

<p align="center">
  <a href="https://github.com/BiscuitWallet/Biscuit/releases/latest"><img src="https://img.shields.io/github/v/release/BiscuitWallet/Biscuit?label=release&color=8b5e34" alt="Latest release"></a>
  <img src="https://img.shields.io/badge/platforms-Windows%20%C2%B7%20macOS%20%C2%B7%20Linux-8b5e34" alt="Windows, macOS and Linux">
  <a href="https://biscuitwallet.com/docs/verify/"><img src="https://img.shields.io/badge/builds-reproducible%20(Guix)-8b5e34" alt="Reproducible builds with Guix"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-BSD--3--Clause-8b5e34" alt="BSD 3-Clause License"></a>
</p>

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="https://biscuitwallet.com/img/gallery/atomic-search-dark.png">
    <img src="https://biscuitwallet.com/img/gallery/atomic-search.png" width="760" alt="Biscuit looking for atomic swap makers over Tor, with offers to swap Bitcoin for Monero">
  </picture>
</p>

Biscuit started as a fork of [Feather Wallet](https://featherwallet.org), which is about as good as a Monero wallet gets on a computer. We added everything we love: more cryptos next to Monero, each one optional, swaps between any two, atomic swaps with no exchange in the middle, Tor for the whole app, and lots of little details. It runs on Windows, macOS and Linux.

## What's inside

- **Monero**, the way Feather does it: subaddresses, coin control, transaction proofs, view-only wallets, Ledger and Trezor, offline signing with QR codes, your own node.
- **Bitcoin, Litecoin and Dogecoin**: light wallets over Electrum servers (public ones or your own), several wallets per coin under one password, coin control, coin freezing, fee bumping (Bitcoin and Litecoin), silent payment sending (Bitcoin), signed messages.
- **Ethereum, USDT and USDC**, on Ethereum and on Arbitrum: the same 12 words as the other coins, fees shown in your currency, speed-up for a slow payment, several wallets and an address book; balances from public Ethereum nodes or your own, history from Blockscout or your own, all of it through Tor if you want.
- **Solana** (SOL): the address Phantom and Solflare show for the same 12 words, public Solana nodes or your own.
- **Tron** (TRX and USDT on Tron): the address TronLink and Trust Wallet show for the same 12 words, the exact network fee for each recipient before you send, public Tron nodes or your own.
- **Safer sends**: look-alike addresses (address poisoning) spotted and shown in red before you send, notifications when a payment arrives or a swap ends, and every amount hidden with one shortcut.
- **Swaps**: any pair of your coins through [Trocador](https://trocador.app) and exchanges Biscuit calls itself, offers from exchanges that ask for no identity checks (for Tron, which none of them offers, also exchanges that rarely ask, marked as such), ranked only by what you receive. In Tor mode, through our onion address.
- **Atomic swaps** (beta): Bitcoin to Monero directly with a market maker, using the [eigenwallet](https://eigenwallet.org) protocol. No exchange holds your coins along the way.
- **Tor**: built in, for every connection, or only for prices and news. On Tails and Whonix, Biscuit uses the system's Tor. In Tor mode, prices, the Journal and updates come from our onion service.
- **No account, no analytics, no crash reports.** Wallet files are encrypted with your password and stay on your computer.

## Download

| System | Files |
|---|---|
| **Windows** 10 and later | installer or portable zip |
| **macOS** 14 and later | Apple Silicon or Intel |
| **Linux** x86_64 | AppImage (also for Tails), `.deb`, `.rpm`, Arch package, `.tar.gz` |

Get them from **[biscuitwallet.com/download](https://biscuitwallet.com/download/)**, with the commands to install from a terminal. Biscuit updates itself after checking the release signature.

Also over Tor: `biscuit6qpejzxfr7us7oibhjasvrozfeno7xonffzzoj4lmw6o3kbyd.onion`

## Verifying a release

Every release is signed with the Biscuit release key:

```
Biscuit Wallet releases
D714 332E 6101 C1DA AC60  E644 202F 1FA3 98DE CEFA
```

Releases are built with [Guix](https://guix.gnu.org) from the published source archive, so anyone can rebuild them and compare. The steps, and the two exceptions (the macOS signature, the atomic swap helper), are in [Verifying your download](https://biscuitwallet.com/docs/verify/).

## Building

See [BUILD.md](BUILD.md) for a development build (CMake, Qt 6) and [RELEASE.md](RELEASE.md) for release builds.

## Contributing

Pull requests are welcome, especially small and focused ones: bug fixes, translations, documentation. We're a small team, so we can't promise when we'll review them, and for anything bigger please write to us first. Bug reports and questions: [biscuitwallet@tutamail.com](mailto:biscuitwallet@tutamail.com). Security issues: see [SECURITY.md](SECURITY.md).

## Security

Please report vulnerabilities privately, as described in [SECURITY.md](SECURITY.md). Nobody from Biscuit will ever ask for your seed, your password or your private keys.

## Support Biscuit

Biscuit is made and looked after with a lot of love. If you've grown fond of it too, [donations](https://biscuitwallet.com/donate/) help us keep going. A star on this repository helps too: it is how other people find Biscuit on GitHub.

## Credits

Biscuit stands on the work of others: [Feather Wallet](https://featherwallet.org), [The Monero Project](https://getmonero.org), [eigenwallet](https://eigenwallet.org) for atomic swaps, [libwally-core](https://github.com/ElementsProject/libwally-core) for Bitcoin, Litecoin, Dogecoin and Ethereum keys, [libsodium](https://libsodium.org) for Solana's, [Blockscout](https://www.blockscout.com) for Ethereum history, [Trocador](https://trocador.app) for exchange swaps, and [Tor](https://www.torproject.org).

## License

Biscuit is free software under the BSD 3-Clause License inherited from Feather Wallet and Monero, see [LICENSE](LICENSE). Its atomic swap helper, biscuit-swapd, is under GPL-3.0; its source is published with every release.

Contact: [biscuitwallet@tutamail.com](mailto:biscuitwallet@tutamail.com)
