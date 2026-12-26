# Changelog

All notable changes to this project are documented here.

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and
this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

## [1.1.1] - 2026-12-26

### Fixed

- **App for Windows and Linux: files in a linked folder come back from the Trash.** When the music folder was reached through a symbolic link or a junction, the History said that the files were no longer in the Trash. Files trashed with 1.1.0 can be restored too.
- **App for Windows and Linux: opening it twice** shows the window already open. Two copies could overwrite each other's history.
- App for Linux: description, maintainer and standard icon sizes in the `.deb`.
- The website links of the app follow each new release.

### Changed

- **The Windows installer asks before installing FFmpeg**, and is also in Italian.
- The command line packages for Windows and Linux are now called `twintune-cli-…`, to tell them from the app. The website offers only the app; the command line version stays in the releases.
- App for Windows and Linux: names for the buttons with only an icon, for screen readers; switches also work from the keyboard.

## [1.1.0] - 2026-12-24

### Added

- **App for Windows and Linux**, with the screens of the macOS app: installer for Windows, `.deb` and AppImage for Linux. The installer and the `.deb` also install `ffmpeg`, which the app needs; with the AppImage install it yourself. The Touch Bar is the only macOS feature it does not have.

## [1.0.1] - 2026-12-24

### Changed

- **macOS: the installer is now a disk image** (`.dmg`): drag Twintune to Applications. It replaces the `.pkg`. The app itself is unchanged.

## [1.0.0] - 2026-12-24

First public release: the app for Macs with Apple Silicon (macOS 14 or newer) and the command line version for macOS, Windows and Linux.

### Added

- **Duplicate search by audio**: same recording (*Precise*), similar music (*Content*), artist and title (*Tags*), and copies at another speed or key.
- **One list**: each reference song with all its similar songs, the closest first. Results appear while the analysis runs.
- **Mark Duplicates**: marks the lower-quality copies by criteria you put in order.
- **Player** that switches between two copies at the same point of the song, with matched volume.
- **Quality report**: rating, real bandwidth, clipping, clicks, and files made from a lossy source.
- **History** of the files moved or sent to the Trash, with restore.
- **Tag editor**, spectrograms, CSV export, Touch Bar controls. English and Italian.
- **Installer and portable downloads** for each system: `.pkg` and `.zip` for macOS, `.exe` and `.zip` for Windows, `.deb` and `.tar.gz` for Linux.

### Known limits

- Windows and Linux have the command line version only.
- The packages are not signed: macOS and Windows ask for confirmation the first time ([steps](https://github.com/angeloruggieri/twintune#install)).
- Ogg Vorbis, APE, WavPack, Musepack, TTA, WMA and tag editing need `ffmpeg`. On Windows and Linux every format does.
- The thresholds were tuned on generated songs and may need adjusting for your library.
