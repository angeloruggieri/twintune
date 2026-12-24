# Desktop app for Windows and Linux

## Intent
Twintune on Windows and Linux looks and behaves like the macOS app (without Liquid Glass), and the same on
both systems. The macOS Swift app stays as it is and is the reference for every screen and text.

## Non-goals
Replacing the macOS app, Touch Bar, changes to the matching engine.

## Approaches
| Approach | Trade-off |
|---|---|
| **Tauri 2 (chosen)** | Closest look, Rust logic. Two web engines: WebView2 and WebKitGTK. |
| Qt 6 (C++) | Links the engine directly; every control has to be redrawn. |
| Slint / egui | Only Rust; text, menus and tables look less native. |

## Design
- `app/desktop/src-tauri`: Rust. Compiles `core/` with the `cc` crate (SQLite from `libsqlite3-sys`,
  bundled), owns the whole state, ports `Model`, `Groups`, `History`, `Support` and `Compare`.
- `app/desktop/ui`: plain HTML, CSS and JavaScript. No Node, no bundler. Renders what Rust sends; lists are
  virtualised for large libraries.
- Same on both systems: layout, menus, alerts, switches, scroll bars; bundled Inter font and SVG icons.
- Follows the system: the window buttons (Windows caption buttons, round buttons on Linux, both top right),
  the folder and save dialogs, and "Show in File Explorer" on Windows.
- Settings, history, tag editor and spectrogram are separate windows, as on macOS.
- Player in Rust: ffmpeg decodes, `rodio` plays. Every format works on both systems and switching between
  copies keeps the moment and matches the volume.
- Covers: `lofty`. Trash and restore: `trash`. Shortcuts: Ctrl where macOS uses Command.
- Data: `Twintune Data` next to a portable app, otherwise the user's data folder.

## Verification
Unit tests for grouping, marks, time left, history, alignment. Accuracy evaluation unchanged. The running app
is driven and photographed on Windows and on WSL with generated songs.

## Order of work
1. Engine binding and state. 2. Main window: sidebar, list, table, inspector, toolbar, search.
3. Marking, Trash, move, history, export. 4. Player. 5. Settings, tags, spectrogram. 6. Packages, CI, README.
