# Steam Account Manager

Native **C++20 / Qt6** desktop application for managing Steam NFA refresh tokens and local Linux Steam accounts (`loginusers.vdf`, `local.vdf`, `config.vdf`, `registry.vdf`).

## Features

- **NFA Vault** — stores refresh tokens in `~/.config/steam-manager/accounts.json` (`0600` permissions), displays SteamID64 and token expiration, supports notes, search, and one-click login.
- **Format Support** — accepts `login----eyJ...` and `login:eyJ...` (auto-normalized to `----`), plus bulk import from text or `.txt` files.
- **Local Steam Accounts** — lists accounts from `loginusers.vdf`, checks whether `local.vdf` `ConnectCache` tokens are decryptable, supports one-click account switching, token extraction to vault, and account removal from local Steam VDF files.
- **Steam Process Control** — live running status, Start/Stop buttons, and optional auto-restart on login/switch.
- **Native Linux Crypto** — implements Steam Linux `ConnectCache` encryption (`SHA-256` key derivation, `AES-256-ECB` IV wrap, `AES-256-CBC` + PKCS#7, `CRC32` index) directly with OpenSSL and zlib.

## Dependencies

- C++20 compiler (`g++` or `clang++`)
- CMake >= 3.16
- Qt6 (`Widgets`, `Gui`, `Core`)
- OpenSSL (`libcrypto`)
- zlib

**Arch Linux:**
```bash
sudo pacman -S cmake qt6-base openssl zlib
```

**Ubuntu / Debian:**
```bash
sudo apt install cmake g++ qt6-base-dev libssl-dev zlib1g-dev
```

## Build & Run

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)

# Run core unit tests
./build/steam_manager_tests

# Launch GUI
./build/steam-manager-qt
```
