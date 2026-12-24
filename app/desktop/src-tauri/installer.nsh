; Twintune reads the songs with FFmpeg: install it with the app when it is not there.
; SPDX-License-Identifier: MIT
!macro NSIS_HOOK_POSTINSTALL
  nsExec::Exec 'cmd /c where ffmpeg'
  Pop $0
  ${If} $0 != "0"
  ${AndIfNot} ${FileExists} "$LOCALAPPDATA\Microsoft\WinGet\Links\ffmpeg.exe"
    DetailPrint "Installing FFmpeg..."
    nsExec::ExecToLog 'cmd /c winget install --id Gyan.FFmpeg -e --source winget --no-upgrade --silent --accept-package-agreements --accept-source-agreements --disable-interactivity'
    Pop $0
    ${If} $0 != "0"
      MessageBox MB_ICONEXCLAMATION "FFmpeg could not be installed. Twintune needs it: open a terminal and run$\n$\nwinget install ffmpeg" /SD IDOK
    ${EndIf}
  ${EndIf}
!macroend
