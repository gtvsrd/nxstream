<p align="center"><img src="assets/logo/NXStream-logo-256.png" width="160" alt="NXStream logo"></p>

<h1 align="center">NXStream</h1>

<p align="center">
<img src="https://img.shields.io/badge/platform-Nintendo%20Switch%20%7C%20Linux-e60012" alt="Platform">
<img src="https://img.shields.io/badge/language-C-blue" alt="Language">
<img src="https://img.shields.io/badge/license-GPL--3.0-green" alt="License">
<img src="https://img.shields.io/badge/version-0.17.0-2bd46a" alt="Version">
<img src="https://img.shields.io/badge/status-beta-orange" alt="Status">
</p>

**Xbox Remote Play and Xbox Cloud Gaming client for Nintendo Switch (homebrew) and [Linux](#linux).** Play your own Xbox Series X|S or Xbox One on your Switch over your home network, or play Game Pass games straight from Microsoft's cloud: 720p at 60 fps, hardware video decoding, sound and full controller support.

Built from scratch with a focus on reliability: it reconnects by itself after the Switch sleeps, keeps streaming when you press HOME, and doesn't drop under heavy input.

<p align="center">
<img src="docs/telas/10_nuvem.png" width="49%" alt="Cloud games grid">
<img src="docs/telas/9_estatisticas.png" width="49%" alt="Statistics while streaming">
</p>

## Features

Four tabs at the top of every screen, switched with **L** and **R**: **Consoles**, **Cloud**, **Settings** and **Profile** (*Consoles*, *Nuvem*, *Configurações* and *Perfil* in the app, which is in Brazilian Portuguese). The app opens on the last games tab you used.

### Remote Play (your console)

- **Video:** 1280×720 at 60 fps, H.264 decoded by the Switch's hardware decoder (NVDEC) and drawn by the GPU
- **Audio:** console sound (Opus), kept in sync with the stream
- **Controller:** all buttons and sticks, sent at a fixed rate so bursts of input never flood the connection; Xbox (guide) button through a shortcut
- **Rumble:** the game's vibration is played on the Switch's HD rumble (Joy-Cons, handheld or Pro Controller), on your console and in the cloud
- **Settings** (a tab, or *Configurações* in the in-game menu): rumble strength, A/B and X/Y by position or by name, stick deadzone for drifting Joy-Cons, and 1080p on the TV when docked
- **Profile** tab: your gamer picture, gamertag and gamerscore, cloud access and server region, your recently played cloud games (press A to play) and sign-out
- **Automatic reconnection:** after sleep or a network drop, a new session is opened and the stream comes back by itself (usually 8–13 s, mostly the console waking up). If the internet itself goes down, the app waits for it to come back (up to 10 minutes) and reconnects on its own
- **HOME keeps running:** the stream stays connected while you are on the HOME menu
- **Long sessions:** the Xbox Live access token is renewed in the background before it expires (every 4 h)
- **Simple interface** in Brazilian Portuguese, with the Switch's own font: animated connection screen, console list with your gamertag and profile picture, in-game menu and a statistics card with a live bitrate graph
- **Sign-in once:** Microsoft account login by code (on your phone or in the Switch's browser), saved on the SD card
- **Automatic connection** when your account has a single console; wakes a console in standby without turning on the TV
- **Console turned off:** instead of an error, a waiting screen; the app connects by itself as soon as you turn the Xbox on with its power button

### Cloud gaming (xCloud)

- **Game Pass catalog:** every cloud game available to your account, with box art, a "recently played" row and search with the Switch keyboard
- **720p stream** from Microsoft's servers, with its own packet reordering and loss recovery tuned for the Switch's Wi-Fi (about a quarter of the packets arrive out of order over the internet; zero decoding errors in tests)
- **Queue:** when the servers are busy, shows how long you've waited and the estimated time; you can give up at any moment with L/R or B
- **Fast start:** the game list and covers are cached on the SD card, so the Cloud tab shows up instantly and refreshes in the background

### Everywhere

- **Interrupt anything:** L/R works on every screen after sign-in (loading, queue, connecting, errors) and jumps to the other tab, closing whatever session was being opened
## Screenshots

| | | |
|---|---|---|
| ![Sign-in](docs/telas/3_codigo.png) | ![Console list](docs/telas/6_lista.png) | ![Connecting](docs/telas/1_status.png) |
| Sign-in by code | Console list with your gamertag | Connecting (animated logo, session state) |
| ![Cloud games](docs/telas/10_nuvem.png) | ![Cloud queue](docs/telas/12_fila_nuvem.png) | ![Xbox turned off](docs/telas/11_ligue_o_xbox.png) |
| Cloud games: recent row and cover grid | Waiting in the cloud queue | Waiting for the Xbox to be turned on |
| ![Settings](docs/telas/14_configuracoes.png) | ![Profile](docs/telas/16_perfil.png) | ![Settings in game](docs/telas/15_configuracoes_jogo.png) |
| Settings tab | Profile tab | Settings from the in-game menu |
| ![Reconnecting](docs/telas/2_reconectando.png) | ![In-game menu](docs/telas/8_menu_video.png) | ![Statistics](docs/telas/9_estatisticas.png) |
| Automatic reconnection | In-game menu (hold + and −) | Statistics card with a 60 s bitrate graph |

Rendered from the app's own UI code on a PC (`make -C tests/ui`); on the Switch the system font is used. More in [docs/TELAS.md](docs/TELAS.md).

## Requirements

- A Switch running custom firmware (Atmosphère) with the Homebrew Menu
- A Microsoft account

**For Remote Play (Consoles tab):**
- Your Xbox and Switch on the **same network**
- **Remote features** enabled on the Xbox: *Settings › Devices & connections › Remote features › Enable remote features*, with the power mode set to *Sleep* if you want to wake it from standby

**For cloud gaming (Cloud tab):**
- An internet connection (a good 5 GHz Wi-Fi helps a lot)
- **Xbox Game Pass Ultimate** for the full catalog; without it, only free-to-play games are offered

## Installation

1. Download the latest build: open the **Actions** tab, pick the most recent successful run and download the **`NXStream-nro`** artifact (a `.zip` with `NXStream.nro`).
2. Copy `NXStream.nro` to `/switch/NXStream/` on your SD card. To update, just replace the file: your login is kept.
3. Launch it in **title mode**: hold **R** while opening any game and choose NXStream from the Homebrew Menu. Applet mode (from the Album) is not supported.

## Usage

1. On first launch, sign in: go to `microsoft.com/link` on your phone or computer and enter the code shown, or press **A** to open the page in the Switch's browser.
2. **Consoles tab:** pick your console (or wait: with a single console it connects by itself). **Cloud tab:** pick a game.
3. Play.

| Outside the game | Action |
|---|---|
| **L** / **R** | Previous / next tab (on any screen) |
| **B** | Cancel / go back |
| **+** | Quit |

| Cloud tab | Action |
|---|---|
| **A** | Play the selected game |
| **X** | Game details |
| **Y** | Search (Switch keyboard); **B** clears the search |
| **−** | Refresh the game list |

| While streaming | Action |
|---|---|
| Hold **+** and **−** for 1 s | Menu: back to game, Xbox button, statistics card, disconnect, quit |
| Hold **+** and tap **−** | Xbox (guide) button |
| Tap **+** | Xbox Menu button |
| **HOME** | Leave the app; the stream keeps running in the background |

On the console list, **−** opens a WebRTC diagnostic and **X** signs out.

## Roadmap

| Phase | Scope | Status |
|---|---|---|
| 0 | Build pipeline and diagnostics | ✅ Done |
| 1 | Microsoft account sign-in and console list | ✅ Done |
| 2 | Streaming session, WebRTC connection, hardware decoding, video on screen | ✅ Done |
| 3 | Controller and audio | ✅ Done |
| 4 | Reconnection (sleep, network loss, token renewal) and HOME without pausing | 🧪 Testing in daily use |
| 5 | Rumble, settings (quality, deadzone, button mapping), polish | 🚧 Rumble done; settings in testing |

**Cloud gaming (xCloud)** — details in [docs/XCLOUD.md](docs/XCLOUD.md)

| Phase | Scope | Status |
|---|---|---|
| X0 | Cloud access and game list | ✅ Done |
| X1 | Starting a cloud session (queue, server, connection) | ✅ Done |
| X2 | Stream quality over the internet (reordering, loss recovery) | ✅ Done |
| X3 | Cloud tab with covers, recent games and search | ✅ Done |
| X4 | Reconnecting to the same cloud game after a drop | 🧪 Testing (after ~7 min of sleep the session is already gone; short drops still to test) |
| X5 | Region, catalog language, quality settings, polish | — |

## Documentation (Portuguese)

- [Project plan](docs/PLANO.md): goals, decisions, phases, current status
- [Architecture](docs/ARQUITETURA.md): modules, threads, session state machine, libraries
- [Protocol](docs/PROTOCOLO.md): how Xbox Remote Play works (auth, API, WebRTC) and what was learned from real logs
- [Development](docs/DESENVOLVIMENTO.md): building, testing on the Switch, logs, crash reports, test results per version
- [Screens](docs/TELAS.md): every screen of the app
- [xCloud](docs/XCLOUD.md): cloud gaming roadmap, how it works and test results
- [Logo](assets/logo/README.md): logo files and colors

## Troubleshooting

- **Logs:** `/switch/NXStream/NXStream.log` on the SD card (the previous run is kept as `NXStream.anterior.log`). It never contains tokens, so it's safe to share.
- **Crashes:** Atmosphère writes a report to `/atmosphere/crash_reports/`. Download the `NXStream-elf-para-crash-reports` artifact from the **same** build and run `sh scripts/traduzir-crash.sh NXStream.elf <report>.log` to get function names and lines.

## Building locally

Requires [devkitPro](https://devkitpro.org/wiki/Getting_Started) with `switch-dev` and the Switch portlibs (curl, FFmpeg, Opus). The official builds are made by GitHub Actions (`.github/workflows`).

```sh
sh scripts/compilar-deps.sh   # once: builds mbedTLS 3 + libdatachannel into deps/prefix
make                          # produces NXStream.nro
make -C tests                 # parser and RTP assembler tests on the PC
make -C tests/ui              # renders the interface screens to images on the PC
```

## Linux

The same app also runs on Linux PCs: consoles, cloud games, settings, profile, in-game menu, statistics and automatic reconnection all come from the same code as the Switch version. It asks the console for its best quality (1080p at 60 fps on a Series X), with sound, controller and rumble.

**Arch Linux and CachyOS** (builds and installs a package, with an entry in the applications menu):

```sh
git clone https://github.com/gtvsrd/nxstream.git
cd nxstream/empacotamento/arch
makepkg -si
```

**Other distributions** need SDL3, FFmpeg, Opus, libcurl, OpenSSL, Noto Sans and the usual build tools (gcc, make, python3, autoconf, automake, libtool, pkg-config):

```sh
sh scripts/compilar-deps-linux.sh             # once: builds libdatachannel into deps/linux
make -f Makefile.linux                        # produces ./nxstream-linux
sudo make -f Makefile.linux instalar          # optional: /usr/local/bin/nxstream and the menu entry
make -f Makefile.linux testar                 # optional: the whole app against a simulated console
```

| | Controller | Keyboard |
|---|---|---|
| Choose / back | A / B | Enter / Esc |
| Switch tabs | LB / RB | Q / E, or Tab |
| Refresh | View | F5 |
| Close the app | Menu | F10 |
| In-game menu | hold View + Menu for 1 s | Esc |
| Statistics | in the in-game menu | F3 |
| Full screen | in Settings | F11 |

- **Controller:** while its window has focus, NXStream takes the controller for itself, so Steam and the desktop do not react to it. Playing with the keyboard is not supported.
- **Video decoding:** *Automática* uses the CPU on PCs with 8 threads or more, where it adds slightly less delay, and the graphics card (NVDEC, VA-API or Vulkan) on smaller ones. You can choose either in Settings.
- **Slow network:** pick 720p in Settings, or run `nxstream --720p` for one session. `--tela-cheia` starts in full screen.
- **Bluetooth headphones** add their own sound delay (often 150 ms or more), and on some PCs they disturb the Wi-Fi.
- Sign-in, settings and log are kept in `~/.local/share/nxstream`.

## Built with

[libnx](https://github.com/switchbrew/libnx) · [libdatachannel](https://github.com/paullouisageneau/libdatachannel) (WebRTC, ported to the Switch) · [mbedTLS](https://github.com/Mbed-TLS/mbedtls) · [FFmpeg](https://ffmpeg.org/) with NVDEC · [deko3d](https://github.com/devkitPro/deko3d) · [libopus](https://opus-codec.org/) · [libcurl](https://curl.se/) · [cJSON](https://github.com/DaveGamble/cJSON) · [stb_truetype and stb_image](https://github.com/nothings/stb)

## License

[GPL-3.0](LICENSE). Derivative works must remain free and open source.

## Disclaimer

NXStream is unofficial homebrew software and is **not affiliated with, endorsed by, or supported by Microsoft Corporation or Nintendo Co., Ltd.** Xbox is a trademark of Microsoft Corporation. Nintendo Switch is a trademark of Nintendo Co., Ltd. These names are used for identification purposes only.

This software is provided "as is", without warranty of any kind. Use at your own risk.
