# Security policy

## Supported versions

Only the latest release receives fixes.

## Reporting a vulnerability

Please do **not** open a public issue for a security problem. Use GitHub's private reporting:
**Security → Report a vulnerability** on <https://github.com/angeloruggieri/twintune/security/advisories/new>.

Include the Twintune version, your system and the steps to reproduce.

## What the app does

- **Network**: none. The app opens no connection and has no update check.
- **Files**: it reads the folders you add. It writes to songs only when you save tags, and moves files only when you
  confirm the Trash or *Move to a Folder*. It never deletes files for good.
- **Other programs**: it runs `ffmpeg`, if installed, for the formats macOS cannot read and for tag editing.

Release packages are not signed. Verify them with the SHA-256 checksums and the build
attestation (`gh attestation verify <file> --repo angeloruggieri/twintune`).
