<div align="center">

<img src="docs/images/cover-en.png" width="880" alt="How much space are duplicates taking? Twintune, app for Mac, Windows and Linux">

# 🎧 Twintune

**Finds duplicate and similar songs by comparing their audio.**
**Trova i brani duplicati e simili confrontandone l'audio.**

[Website](https://angeloruggieri.github.io/twintune/) · [English](#english) · [Italiano](#italiano)

[![Latest release](https://img.shields.io/github/v/release/angeloruggieri/twintune?sort=semver&label=release)](https://github.com/angeloruggieri/twintune/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/angeloruggieri/twintune/total?label=downloads)](https://github.com/angeloruggieri/twintune/releases)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue)](LICENSE)
![macOS](https://img.shields.io/badge/macOS-14%2B%20Apple%20Silicon-302e31?logo=apple)
![Windows and Linux](https://img.shields.io/badge/Windows%20%7C%20Linux-x64-lightgrey)

[![Build](https://github.com/angeloruggieri/twintune/actions/workflows/build.yml/badge.svg)](https://github.com/angeloruggieri/twintune/actions/workflows/build.yml)

<img src="docs/images/list-en-dark.png" width="880" alt="Twintune: a song with its copies, the similarity of each one and the comparison with the reference">

</div>

## English

**Contents:** [Features](#features) · [Install](#install) · [Getting started](#getting-started) · [How similarity is measured](#how-similarity-is-measured) · [Quality report](#quality-report) · [Command line](#command-line) · [Build](#build-from-source) · [License](#license)

### Features

| | |
|---|---|
| **Search by audio** | Finds the same recording in another format, bitrate or volume, with a different start, or up to 10% faster or slower. Also finds covers and live versions. |
| **One list** | Each reference song with all its similar songs, the closest first. Results appear while the analysis runs. |
| **Mark Duplicates** | Marks the lower-quality copies by criteria you put in order: quality, tags, format, bitrate, folder, date. |
| **Listening** | Space switches between two copies at the same point of the song, with matched volume. |
| **Quality report** | Rating, real bandwidth, clipping, clicks, and files made from a lossy source. |
| **Trash and history** | Marked files go to the Trash or to a folder. The history window puts them back. |
| **Folder groups** | Compare new downloads with your library without comparing the library with itself. |
| **Cache** | Songs already analysed are not analysed again. About 9 KB per song. |
| **Extras** | Tag editor, spectrograms, CSV export, English and Italian; Touch Bar on macOS. |

### Install

| System | Package |
|---|---|
| macOS 14 or newer, Apple Silicon | `…-macos-arm64.dmg`: open it and drag Twintune to Applications |
| | `…-macos-arm64-portable.zip`, no installation; includes the command line version |
| Windows 10 or newer, x64 | `twintune-app-…-windows-x64-setup.exe`: the app |
| | `twintune-cli-…-windows-x64-setup.exe` or `twintune-cli-…-windows-x64-portable.zip`: command line version |
| Linux, x86-64 | `twintune-app-…-linux-amd64.deb` or `twintune-app-…-linux-x86_64.AppImage`: the app |
| | `twintune-cli-…-linux-amd64.deb` or `twintune-cli-…-linux-x86_64-portable.tar.gz`: command line version |

Get them from the [releases page](https://github.com/angeloruggieri/twintune/releases/latest). The packages are not
signed, so the system blocks them the first time:

- **macOS, disk image**: open Twintune from Applications, close the warning, then choose **System Settings → Privacy & Security → Open Anyway**.
- **macOS, portable**: unzip, move the `Twintune` folder where you want to keep it, then run this in Terminal from inside the folder:

  ```bash
  xattr -dr com.apple.quarantine .
  ```

- **Linux, AppImage**: make the file executable (`chmod +x`), then open it.
- **Windows**: in the SmartScreen warning choose **More info → Run anyway**.

Releases include SHA-256 checksums and a build attestation: `gh attestation verify <file> --repo angeloruggieri/twintune`.

macOS reads MP3, AAC, ALAC, FLAC, WAV, AIFF and Opus by itself. Ogg Vorbis, APE, WavPack, Musepack, TTA, WMA and tag
editing need [`ffmpeg`](https://ffmpeg.org) (`brew install ffmpeg`). Windows and Linux always need `ffmpeg`: the app installer for Windows offers to install it (through `winget`), and the app `.deb` installs it with the app. With the AppImage and the command line version install it yourself (`winget install ffmpeg`, `sudo apt install ffmpeg`).

| | Data | To uninstall |
|---|---|---|
| **macOS, in Applications** | `~/Library/Application Support/Twintune` | Delete the app and that folder |
| **macOS portable** | `Twintune Data`, next to the app | Delete the folder |
| **App on Windows** | `%LOCALAPPDATA%\Twintune Data` | Windows Settings, then delete that folder |
| **App on Linux** | `~/.local/share/twintune`; AppImage: `Twintune Data`, next to the file | `apt remove twintune-app` or delete the file, then the folder |
| **Command line** | `twintune-cache.db`, in the current folder or where `--cache` says | Windows Settings, `apt remove twintune`, or delete the folder |

### Getting started

1. Add your music folders, or drop them on the window.
2. Press **⌘R** to find duplicates.
3. Choose **Mark Duplicates…**, or mark songs one by one with **⌫**. **Space** plays, **R** makes a song the reference.
4. Press **⌘⌫** to move the marked files to the Trash.

On Windows and Linux use **Ctrl** instead of **⌘**.

<img src="docs/images/mark-en-dark.png" width="600" alt="Mark Duplicates: required conditions and the criteria for the file to keep">

### How similarity is measured

| Method | Finds | Default threshold |
|---|---|---|
| **Precise** | The same recording | 65% |
| **Content** | Similar music: covers, live versions, remasters | 85% |
| **Tags** | Same artist and title, or file name when tags are missing | off |

Each song is decoded once. Precise compares a fingerprint of the energy changes in 33 frequency bands, Content compares
the harmony over time in any key. On the generated songs used by the tests, at the default thresholds, Precise finds all
the copies and Content 99.5% of them, with no false matches. Real libraries vary more, so check the results before deleting.

Copies at another speed or key show the difference and are never marked by *Mark Duplicates*.

### Quality report

<img src="docs/images/quality-en-dark.png" width="880" alt="The quality report: a rating for each song, with the details of the selected one">

A FLAC made from an MP3, or a 320 kbit/s MP3 made from a 128, is reported with a lower rating. A 320 made from a 256 cannot
be told apart and is not reported.

### Command line

For macOS, Windows and Linux, with the same search engine as the app.

```bash
twintune scan ~/Music                      # duplicates
twintune scan --separate Library New       # New against Library, not inside each
twintune analyse --json ~/Music            # quality report
twintune ignore 12 57                      # never report this pair again
```

It never modifies or deletes music files.

### Build from source

macOS: Xcode Command Line Tools and CMake. See [CONTRIBUTING.md](CONTRIBUTING.md) for tests, packages and the app and engine on Windows and Linux.

```bash
scripts/build-macos.sh      # dist/Twintune.app and dist/twintune
```

[CHANGELOG](CHANGELOG.md) · [Issues](https://github.com/angeloruggieri/twintune/issues) · [Security](SECURITY.md)

### License

MIT ([LICENSE](LICENSE)).

---

## Italiano

**Contenuti:** [Funzioni](#funzioni) · [Installazione](#installazione) · [Primi passi](#primi-passi) · [Come si misura la similarità](#come-si-misura-la-similarità) · [Controllo qualità](#controllo-qualità) · [Riga di comando](#riga-di-comando) · [Compilare](#compilare-dai-sorgenti) · [Licenza](#licenza)

<img src="docs/images/list-it-dark.png" width="880" alt="Twintune: un brano con le sue copie, la similarità di ognuna e il confronto con il riferimento">

### Funzioni

| | |
|---|---|
| **Ricerca per audio** | Trova la stessa registrazione in un altro formato, bitrate o volume, con un inizio diverso o con velocità fino a ±10%. Trova anche cover e versioni dal vivo. |
| **Un solo elenco** | Ogni brano di riferimento con tutti i brani simili, dal più vicino. I risultati compaiono durante l'analisi. |
| **Segna i duplicati** | Segna le copie di qualità inferiore secondo criteri ordinabili: qualità, tag, formato, bitrate, cartella, data. |
| **Ascolto** | Spazio passa da una copia all'altra nello stesso punto del brano, a volume pareggiato. |
| **Controllo qualità** | Valutazione, banda reale, clipping, click e file ricavati da sorgenti compresse. |
| **Cestino e cronologia** | I file segnati vanno nel Cestino o in una cartella. La finestra Cronologia li ripristina. |
| **Gruppi di cartelle** | Confronta i nuovi download con la libreria senza confrontare la libreria con sé stessa. |
| **Cache** | I brani già analizzati non vengono rianalizzati. Circa 9 KB per brano. |
| **Altro** | Modifica dei tag, spettrogrammi, esportazione CSV, italiano e inglese; Touch Bar su macOS. |

### Installazione

| Sistema | Pacchetto |
|---|---|
| macOS 14 o successivo, Apple Silicon | `…-macos-arm64.dmg`: aprilo e trascina Twintune in Applicazioni |
| | `…-macos-arm64-portable.zip`, senza installazione; include la versione a riga di comando |
| Windows 10 o successivo, x64 | `twintune-app-…-windows-x64-setup.exe`: l'app |
| | `twintune-cli-…-windows-x64-setup.exe` o `twintune-cli-…-windows-x64-portable.zip`: versione a riga di comando |
| Linux, x86-64 | `twintune-app-…-linux-amd64.deb` o `twintune-app-…-linux-x86_64.AppImage`: l'app |
| | `twintune-cli-…-linux-amd64.deb` o `twintune-cli-…-linux-x86_64-portable.tar.gz`: versione a riga di comando |

Si scaricano dalla [pagina delle release](https://github.com/angeloruggieri/twintune/releases/latest). I pacchetti non sono
firmati, quindi il sistema li blocca la prima volta:

- **macOS, immagine disco**: apri Twintune da Applicazioni, chiudi l'avviso, poi scegli **Impostazioni di Sistema → Privacy e sicurezza → Apri comunque**.
- **macOS, portable**: estrai lo zip, sposta la cartella `Twintune` dove vuoi tenerla, poi esegui nel Terminale, dall'interno della cartella:

  ```bash
  xattr -dr com.apple.quarantine .
  ```

- **Linux, AppImage**: rendi eseguibile il file (`chmod +x`), poi aprilo.
- **Windows**: nell'avviso di SmartScreen scegli **Ulteriori informazioni → Esegui comunque**.

Ogni release include i checksum SHA-256 e un'attestazione di build: `gh attestation verify <file> --repo angeloruggieri/twintune`.

macOS legge da solo MP3, AAC, ALAC, FLAC, WAV, AIFF e Opus. Per Ogg Vorbis, APE, WavPack, Musepack, TTA, WMA e per la
modifica dei tag serve [`ffmpeg`](https://ffmpeg.org) (`brew install ffmpeg`). Su Windows e Linux `ffmpeg` serve sempre: l'installer dell'app per Windows propone di installarlo (tramite `winget`) e il `.deb` dell'app lo installa insieme all'app. Con l'AppImage e la versione a riga di comando va installato a mano (`winget install ffmpeg`, `sudo apt install ffmpeg`).

| | Dati | Per disinstallare |
|---|---|---|
| **macOS, in Applicazioni** | `~/Library/Application Support/Twintune` | Elimina l'app e questa cartella |
| **macOS, portable** | `Twintune Data`, accanto all'app | Elimina la cartella |
| **App su Windows** | `%LOCALAPPDATA%\Twintune Data` | Impostazioni di Windows, poi elimina la cartella |
| **App su Linux** | `~/.local/share/twintune`; AppImage: `Twintune Data`, accanto al file | `apt remove twintune-app` o elimina il file, poi la cartella |
| **Riga di comando** | `twintune-cache.db`, nella cartella corrente o dove indica `--cache` | Impostazioni di Windows, `apt remove twintune`, oppure elimina la cartella |

### Primi passi

1. Aggiungi le cartelle di musica o trascinale nella finestra.
2. Premi **⌘R** per trovare i duplicati.
3. Scegli **Segna i duplicati…** oppure segna i brani uno per uno con **⌫**. **Spazio** riproduce, **R** usa il brano come riferimento.
4. Premi **⌘⌫** per spostare nel Cestino i file segnati.

Su Windows e Linux usa **Ctrl** al posto di **⌘**.

<img src="docs/images/mark-it-dark.png" width="600" alt="Segna i duplicati: condizioni richieste e criteri per il file da tenere">

### Come si misura la similarità

| Metodo | Trova | Soglia predefinita |
|---|---|---|
| **Precise** | La stessa registrazione | 65% |
| **Content** | Musica simile: cover, versioni dal vivo, rimasterizzazioni | 85% |
| **Tags** | Stesso artista e titolo, o nome del file se mancano i tag | spento |

Ogni brano viene decodificato una volta. Precise confronta un'impronta delle variazioni di energia in 33 bande di frequenza,
Content confronta l'armonia nel tempo in qualsiasi tonalità. Sui brani generati usati nei test, con le soglie predefinite,
Precise trova tutte le copie e Content il 99,5%, senza falsi positivi. Le librerie reali sono più varie: controlla i
risultati prima di eliminare i file.

Le copie con velocità o tonalità diversa riportano la differenza e sono escluse da *Segna i duplicati*.

### Controllo qualità

<img src="docs/images/quality-it-dark.png" width="880" alt="Il controllo qualità: una valutazione per ogni brano e i dettagli di quello selezionato">

Un FLAC ricavato da un MP3, o un MP3 a 320 kbit/s ricavato da uno a 128, viene segnalato con una valutazione più bassa. Un 320
ricavato da un 256 non è distinguibile e non viene segnalato.

### Riga di comando

Per macOS, Windows e Linux, con lo stesso motore di ricerca dell'app.

```bash
twintune scan ~/Music                      # duplicati
twintune scan --separate Libreria Nuovi    # Nuovi rispetto a Libreria, non all'interno di ognuna
twintune analyse --json ~/Music            # controllo qualità
twintune ignore 12 57                      # non mostrare più questa coppia
```

Non modifica e non elimina mai i file musicali.

### Compilare dai sorgenti

macOS: Xcode Command Line Tools e CMake. In [CONTRIBUTING.md](CONTRIBUTING.md) trovi test, pacchetti, app e motore su Windows e Linux.

```bash
scripts/build-macos.sh      # dist/Twintune.app e dist/twintune
```

[CHANGELOG](CHANGELOG.md) · [Issue](https://github.com/angeloruggieri/twintune/issues) · [Sicurezza](SECURITY.md)

### Licenza

MIT ([LICENSE](LICENSE)).
