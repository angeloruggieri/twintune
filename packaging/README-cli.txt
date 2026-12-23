Twintune, command line version

Finds duplicate and similar songs by comparing their audio. It needs ffmpeg:
  Windows  winget install ffmpeg   (or put ffmpeg.exe beside twintune.exe)
  Linux    sudo apt install ffmpeg

  twintune scan FOLDER       find duplicates
  twintune analyse FOLDER    quality report
  twintune --help            all options

It never modifies or deletes music files. The analysis is stored in twintune-cache.db,
in the current folder; choose another file with --cache.

https://github.com/angeloruggieri/twintune
