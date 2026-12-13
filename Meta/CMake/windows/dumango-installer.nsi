; Copyright (c) 2026-present, the Dumango Browser developers.
;
; SPDX-License-Identifier: BSD-2-Clause
;
; The Windows installer of Dumango Browser. It installs the browser for all users of the computer into the programs
; folder, where only administrators can change it, adds it to the start menu and to the list of installed programs, and
; removes it again without touching the profiles of the users. Meta/package-windows.py builds it from an installation of
; the build:
;
;     makensis /DVERSION=<version> /DSTAGE=<installed files> /DOUTFILE=<installer> dumango-installer.nsi
;
; The browser's own update helper runs it with /S, which asks nothing, and /D=<folder of the installation>.

Unicode true
ManifestDPIAware true
ManifestSupportedOS all
RequestExecutionLevel admin
SetCompressor /SOLID lzma
SetCompressorDictSize 64

!ifndef VERSION
  !error "VERSION is missing"
!endif
!ifndef STAGE
  !error "STAGE is missing"
!endif
; With a sign command (Meta/package-windows.py --sign-command), the uninstaller and the installer are signed too.
!ifdef SIGN_COMMAND
  !uninstfinalize '${SIGN_COMMAND}'
  !finalize '${SIGN_COMMAND}'
!endif
; A signing service that only signs finished files (SignPath on GitHub Actions) needs the uninstaller on its own: with
; /DUNINSTALLER_OUT=<file> the built program only writes the uninstaller there and ends, and with
; /DSIGNED_UNINSTALLER=<file> the installer brings that signed uninstaller along instead of writing a new one.
!ifndef OUTFILE
  !define OUTFILE "dumango-browser-${VERSION}-win64.exe"
!endif

!define PRODUCT "Dumango Browser"
!define EXECUTABLE "bin\ladybird.exe"
; What the start menu, the desktop and the installer start the browser with: it shows at once that the browser starts.
!define STARTER "bin\DumangoBrowser.exe"
!define UNINSTALL_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\DumangoBrowser"
!define APP_KEY "Software\DumangoBrowser"
; How Windows offers the browser for web links and pages; UI/Qt/DefaultBrowserWindows.cpp reads the same names.
!define BROWSER_KEY "Software\Clients\StartMenuInternet\DumangoBrowser"
!define PROG_ID "DumangoHTML"

!include "MUI2.nsh"
!include "x64.nsh"
!include "LogicLib.nsh"
!include "FileFunc.nsh"
!include "nsDialogs.nsh"

Name "${PRODUCT}"
OutFile "${OUTFILE}"
InstallDir "$PROGRAMFILES64\${PRODUCT}"
InstallDirRegKey HKLM "${APP_KEY}" "InstallLocation"
BrandingText "${PRODUCT} ${VERSION}"

VIProductVersion "${VERSION}.0"
VIAddVersionKey /LANG=1031 "ProductName" "${PRODUCT}"
VIAddVersionKey /LANG=1031 "CompanyName" "${PRODUCT}"
VIAddVersionKey /LANG=1031 "FileDescription" "Installationsprogramm von ${PRODUCT}"
VIAddVersionKey /LANG=1031 "FileVersion" "${VERSION}"
VIAddVersionKey /LANG=1031 "ProductVersion" "${VERSION}"
VIAddVersionKey /LANG=1031 "LegalCopyright" "BSD-2-Clause"

!define MUI_ICON "${__FILEDIR__}\dumango.ico"
!define MUI_UNICON "${__FILEDIR__}\dumango.ico"
!define MUI_ABORTWARNING
!define MUI_FINISHPAGE_RUN "$INSTDIR\${STARTER}"
!define MUI_FINISHPAGE_RUN_TEXT "${PRODUCT} jetzt starten"
; The finish page starts the browser as the user, not with the installer's administrator rights.
!define MUI_FINISHPAGE_RUN_FUNCTION StartBrowserAsUser

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "${__FILEDIR__}\..\..\..\LICENSE"
!insertmacro MUI_PAGE_DIRECTORY
Page custom PrivacyPage PrivacyPageLeave
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES

!insertmacro MUI_LANGUAGE "German"

Function StartBrowserAsUser
  Exec '"$WINDIR\explorer.exe" "$INSTDIR\${STARTER}"'
FunctionEnd

; Files that a running browser keeps open cannot be replaced or moved. The installer moves the folders of the installed
; version aside, which works only once neither the browser nor any of its helpers runs any more; if that fails, it asks to
; close the browser. Silent, as the browser's update helper runs it, the browser is just ending, so it waits for that.
!macro MoveOldVersionAside un
Function ${un}MoveOldVersionAside
  StrCpy $1 0
  RMDir /r "$INSTDIR\.alt"
  retry:
    ClearErrors
    CreateDirectory "$INSTDIR\.alt"
    ${If} ${FileExists} "$INSTDIR\bin\*.*"
      Rename "$INSTDIR\bin" "$INSTDIR\.alt\bin"
      ${If} ${Errors}
        Goto in_use
      ${EndIf}
    ${EndIf}
    ${If} ${FileExists} "$INSTDIR\libexec\*.*"
      Rename "$INSTDIR\libexec" "$INSTDIR\.alt\libexec"
      ${If} ${Errors}
        ; Brings bin back, so that the installed version stays whole.
        Rename "$INSTDIR\.alt\bin" "$INSTDIR\bin"
        Goto in_use
      ${EndIf}
    ${EndIf}
    Return
  in_use:
    ${If} ${Silent}
      IntOp $1 $1 + 1
      Sleep 500
      ${If} $1 < 240
        Goto retry
      ${EndIf}
      Abort "${PRODUCT} läuft noch."
    ${EndIf}
    MessageBox MB_RETRYCANCEL|MB_ICONEXCLAMATION "${PRODUCT} läuft noch. Schließe alle Fenster von ${PRODUCT} und klicke dann auf „Wiederholen“." IDRETRY retry
    Abort "${PRODUCT} läuft noch."
FunctionEnd
!macroend
!insertmacro MoveOldVersionAside ""
!insertmacro MoveOldVersionAside "un."

; An update that the browser installed itself starts the browser again, as the user who started the update.
Function StartBrowserAfterUpdate
  ${GetParameters} $0
  ClearErrors
  ${GetOptions} $0 "/UPDATE" $2
  ${IfNot} ${Errors}
    Exec '"$WINDIR\explorer.exe" "$INSTDIR\${STARTER}"'
    ; The checked copy of this installer lies in a folder that only administrators can change; it goes at the next start.
    Delete /REBOOTOK "$EXEPATH"
    RMDir /REBOOTOK "$EXEDIR"
    SetRebootFlag false
  ${EndIf}
FunctionEnd

Function .onInstFailed
  ; A failed update leaves the version before in place, which starts again.
  ${If} ${FileExists} "$INSTDIR\.alt\bin\*.*"
  ${AndIfNot} ${FileExists} "$INSTDIR\${EXECUTABLE}"
    RMDir /r "$INSTDIR\bin"
    RMDir /r "$INSTDIR\libexec"
    Rename "$INSTDIR\.alt\bin" "$INSTDIR\bin"
    Rename "$INSTDIR\.alt\libexec" "$INSTDIR\libexec"
  ${EndIf}
  ${GetParameters} $0
  ClearErrors
  ${GetOptions} $0 "/UPDATE" $2
  ${IfNot} ${Errors}
    MessageBox MB_OK|MB_ICONEXCLAMATION "Das Update von ${PRODUCT} ließ sich nicht installieren. Die bisherige Version bleibt erhalten und startet jetzt wieder."
    Exec '"$WINDIR\explorer.exe" "$INSTDIR\${EXECUTABLE}"'
  ${EndIf}
FunctionEnd

; Which connections the browser makes by itself, and the choice whether new profiles may make them. Browsing and what the
; user starts are not affected. The choice is only where a new profile starts; the settings can change it at any time.
Var PrivacyDialog
Var BackgroundNetworkingCheckbox
Var BackgroundNetworking

Function PrivacyPage
  !insertmacro MUI_HEADER_TEXT "Datenschutz" "Welche Verbindungen ${PRODUCT} von sich aus aufbaut"
  nsDialogs::Create 1018
  Pop $PrivacyDialog
  ${If} $PrivacyDialog == error
    Abort
  ${EndIf}
  ${NSD_CreateLabel} 0 0 100% 96u "${PRODUCT} sendet keine Nutzungsdaten, keine Telemetrie und keinen Verlauf an Dritte. Von sich aus verbindet sich der Browser nur, um nach Updates zu suchen (git.dumango.com, Codeberg), um eingeschaltete Filter- und Schutzlisten gegen Werbung, Tracker, Schadsoftware und Phishing zu aktualisieren, die auf deinem Gerät prüfen, und um den Namen jeder besuchten Website ohne Pfad und ohne Cookies bei Quad9 (Schweiz) auf Phishing und Schadsoftware zu prüfen. Absturzberichte gehen nur nach deiner Zustimmung hinaus, Synchronisation nur zu einem Server, den du selbst einrichtest.$\r$\n$\r$\nDiese Verbindungen lassen sich jederzeit unter Einstellungen → Datenschutz und Sicherheit → Automatische Verbindungen ändern."
  Pop $0
  ${NSD_CreateCheckbox} 0 104u 100% 24u "Automatische Verbindungen erlauben (Update-Prüfung, Filter- und Schutzlisten, Prüfung bei Quad9)"
  Pop $BackgroundNetworkingCheckbox
  ${If} $BackgroundNetworking == 0
    ${NSD_Uncheck} $BackgroundNetworkingCheckbox
  ${Else}
    ${NSD_Check} $BackgroundNetworkingCheckbox
  ${EndIf}
  nsDialogs::Show
FunctionEnd

Function PrivacyPageLeave
  ${NSD_GetState} $BackgroundNetworkingCheckbox $0
  ${If} $0 == ${BST_CHECKED}
    StrCpy $BackgroundNetworking 1
  ${Else}
    StrCpy $BackgroundNetworking 0
  ${EndIf}
FunctionEnd

Function .onInit
!ifdef UNINSTALLER_OUT
  WriteUninstaller "${UNINSTALLER_OUT}"
  SetErrorLevel 0
  Quit
!endif
  ${IfNot} ${RunningX64}
    MessageBox MB_ICONSTOP "${PRODUCT} läuft nur auf 64-Bit-Windows." /SD IDOK
    Abort
  ${EndIf}
  SetRegView 64
  ; A new installation offers the connections; an update keeps what was chosen before, and the silent update asks nothing.
  ClearErrors
  ReadRegDWORD $BackgroundNetworking HKLM "${APP_KEY}" "BackgroundNetworking"
  ${If} ${Errors}
    StrCpy $BackgroundNetworking ""
  ${EndIf}
FunctionEnd

Function un.onInit
  SetRegView 64
FunctionEnd

; Registers the browser for web links and pages, so that the user can pick it as the default browser in the settings.
; Windows lets no program make that choice itself.
Function RegisterAsBrowser
  WriteRegStr HKLM "Software\Classes\${PROG_ID}" "" "Dumango Browser HTML-Dokument"
  WriteRegStr HKLM "Software\Classes\${PROG_ID}" "FriendlyTypeName" "Dumango Browser HTML-Dokument"
  WriteRegStr HKLM "Software\Classes\${PROG_ID}" "URL Protocol" ""
  WriteRegStr HKLM "Software\Classes\${PROG_ID}\DefaultIcon" "" "$INSTDIR\${EXECUTABLE},0"
  WriteRegStr HKLM "Software\Classes\${PROG_ID}\shell\open\command" "" '"$INSTDIR\${EXECUTABLE}" "%1"'

  WriteRegStr HKLM "${BROWSER_KEY}" "" "${PRODUCT}"
  WriteRegStr HKLM "${BROWSER_KEY}\DefaultIcon" "" "$INSTDIR\${EXECUTABLE},0"
  WriteRegStr HKLM "${BROWSER_KEY}\shell\open\command" "" '"$INSTDIR\${EXECUTABLE}"'
  WriteRegStr HKLM "${BROWSER_KEY}\Capabilities" "ApplicationName" "${PRODUCT}"
  WriteRegStr HKLM "${BROWSER_KEY}\Capabilities" "ApplicationDescription" "Schneller, sicherer Browser mit eingebautem Werbe- und Trackerschutz"
  WriteRegStr HKLM "${BROWSER_KEY}\Capabilities" "ApplicationIcon" "$INSTDIR\${EXECUTABLE},0"
  WriteRegStr HKLM "${BROWSER_KEY}\Capabilities\StartMenu" "StartMenuInternet" "DumangoBrowser"
  WriteRegStr HKLM "${BROWSER_KEY}\Capabilities\URLAssociations" "http" "${PROG_ID}"
  WriteRegStr HKLM "${BROWSER_KEY}\Capabilities\URLAssociations" "https" "${PROG_ID}"
  WriteRegStr HKLM "${BROWSER_KEY}\Capabilities\FileAssociations" ".htm" "${PROG_ID}"
  WriteRegStr HKLM "${BROWSER_KEY}\Capabilities\FileAssociations" ".html" "${PROG_ID}"
  WriteRegStr HKLM "${BROWSER_KEY}\Capabilities\FileAssociations" ".xhtml" "${PROG_ID}"
  WriteRegStr HKLM "Software\RegisteredApplications" "${PRODUCT}" "${BROWSER_KEY}\Capabilities"
  ; Explorer reads the associations again.
  System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
FunctionEnd

Section "Dumango Browser" SecMain
  SectionIn RO
  SetShellVarContext all
  Call MoveOldVersionAside

  ; Files of an earlier version that this one no longer has must not stay behind, as the browser would still load them.
  RMDir /r "$INSTDIR\share"
  RMDir /r "$INSTDIR\lib"

  SetOutPath "$INSTDIR"
  ClearErrors
  File /r "${STAGE}\*.*"
  ${If} ${Errors}
    Abort "Die Dateien ließen sich nicht schreiben."
  ${EndIf}
  RMDir /r "$INSTDIR\.alt"

!ifdef SIGNED_UNINSTALLER
  File "/oname=Deinstallieren.exe" "${SIGNED_UNINSTALLER}"
!else
  WriteUninstaller "$INSTDIR\Deinstallieren.exe"
!endif

  CreateShortCut "$SMPROGRAMS\${PRODUCT}.lnk" "$INSTDIR\${STARTER}" "" "$INSTDIR\${EXECUTABLE}" 0
  ; The banking window: its own profile, only HTTPS, no extensions, nothing kept on disk.
  CreateShortCut "$SMPROGRAMS\${PRODUCT} Banking-Fenster.lnk" "$INSTDIR\${STARTER}" "--profile banking" "$INSTDIR\${EXECUTABLE}" 0 SW_SHOWNORMAL "" "Abgeschottetes Fenster für Onlinebanking"
  ${IfNot} ${Silent}
    CreateShortCut "$DESKTOP\${PRODUCT}.lnk" "$INSTDIR\${STARTER}" "" "$INSTDIR\${EXECUTABLE}" 0
  ${EndIf}

  WriteRegStr HKLM "${APP_KEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKLM "${APP_KEY}" "Version" "${VERSION}"
  ${If} $BackgroundNetworking != ""
    WriteRegDWORD HKLM "${APP_KEY}" "BackgroundNetworking" $BackgroundNetworking
  ${EndIf}
  WriteRegStr HKLM "${UNINSTALL_KEY}" "DisplayName" "${PRODUCT}"
  WriteRegStr HKLM "${UNINSTALL_KEY}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKLM "${UNINSTALL_KEY}" "Publisher" "Dumango Browser"
  WriteRegStr HKLM "${UNINSTALL_KEY}" "DisplayIcon" "$INSTDIR\${EXECUTABLE}"
  WriteRegStr HKLM "${UNINSTALL_KEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKLM "${UNINSTALL_KEY}" "URLInfoAbout" "https://git.dumango.com/msdong/Dumango_Browser"
  WriteRegStr HKLM "${UNINSTALL_KEY}" "UninstallString" '"$INSTDIR\Deinstallieren.exe"'
  WriteRegStr HKLM "${UNINSTALL_KEY}" "QuietUninstallString" '"$INSTDIR\Deinstallieren.exe" /S'
  WriteRegDWORD HKLM "${UNINSTALL_KEY}" "NoModify" 1
  WriteRegDWORD HKLM "${UNINSTALL_KEY}" "NoRepair" 1
  ${GetSize} "$INSTDIR" "/S=0K" $0 $1 $2
  IntFmt $0 "0x%08X" $0
  WriteRegDWORD HKLM "${UNINSTALL_KEY}" "EstimatedSize" "$0"

  Call RegisterAsBrowser

  Call StartBrowserAfterUpdate
SectionEnd

; The profiles of the users, with their bookmarks, passwords and history, stay: they lie in the users' own folders.
Section "Uninstall"
  SetShellVarContext all
  Call un.MoveOldVersionAside
  RMDir /r "$INSTDIR\.alt"
  Delete "$SMPROGRAMS\${PRODUCT}.lnk"
  Delete "$SMPROGRAMS\${PRODUCT} Banking-Fenster.lnk"
  Delete "$DESKTOP\${PRODUCT}.lnk"
  RMDir /r "$INSTDIR\bin"
  RMDir /r "$INSTDIR\libexec"
  RMDir /r "$INSTDIR\share"
  RMDir /r "$INSTDIR\lib"
  Delete "$INSTDIR\Deinstallieren.exe"
  RMDir "$INSTDIR"
  DeleteRegKey HKLM "${UNINSTALL_KEY}"
  DeleteRegKey HKLM "${APP_KEY}"
  DeleteRegValue HKLM "Software\RegisteredApplications" "${PRODUCT}"
  DeleteRegKey HKLM "${BROWSER_KEY}"
  DeleteRegKey HKLM "Software\Classes\${PROG_ID}"
  System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
SectionEnd
