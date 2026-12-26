; Twintune reads the songs with FFmpeg: when it is not there, offer to install it with the app.
; The Italian text has no accents: this file has no declared encoding. A silent installation accepts.
; SPDX-License-Identifier: MIT
!macro NSIS_HOOK_POSTINSTALL
  nsExec::Exec 'cmd /c where ffmpeg'
  Pop $0
  ${If} $0 != "0"
  ${AndIfNot} ${FileExists} "$LOCALAPPDATA\Microsoft\WinGet\Links\ffmpeg.exe"
    ${If} $LANGUAGE == 1040
      StrCpy $1 "Twintune legge i brani con FFmpeg, che non risulta installato.$\n$\nScaricarlo e installarlo ora con winget? Il pacchetto (Gyan.FFmpeg) viene da Internet e ha una licenza propria, la GPL v3: scegliendo Yes la accetti insieme alle condizioni di winget.$\n$\nSenza FFmpeg Twintune non trova i duplicati. Si installa anche in seguito, dal terminale: winget install ffmpeg"
      StrCpy $2 "Impossibile installare FFmpeg. Twintune ne ha bisogno: apri un terminale ed esegui$\n$\nwinget install ffmpeg"
      StrCpy $3 "Installazione di FFmpeg..."
    ${Else}
      StrCpy $1 "Twintune reads the songs with FFmpeg, which does not seem to be installed.$\n$\nDownload and install it now with winget? The package (Gyan.FFmpeg) comes from the Internet and has its own licence, the GPL v3: by choosing Yes you accept it, together with the terms of winget.$\n$\nWithout FFmpeg Twintune cannot find duplicates. You can also install it later, from a terminal: winget install ffmpeg"
      StrCpy $2 "FFmpeg could not be installed. Twintune needs it: open a terminal and run$\n$\nwinget install ffmpeg"
      StrCpy $3 "Installing FFmpeg..."
    ${EndIf}
    MessageBox MB_YESNO|MB_ICONQUESTION "$1" /SD IDYES IDNO ffmpeg_done
    DetailPrint "$3"
    nsExec::ExecToLog 'cmd /c winget install --id Gyan.FFmpeg -e --source winget --no-upgrade --silent --accept-package-agreements --accept-source-agreements --disable-interactivity'
    Pop $0
    ${If} $0 != "0"
      MessageBox MB_ICONEXCLAMATION "$2" /SD IDOK
    ${EndIf}
    ffmpeg_done:
  ${EndIf}
!macroend
