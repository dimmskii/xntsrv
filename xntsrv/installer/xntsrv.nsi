; XNTsrv installer.
;
; Copies the staged components (see stage.ps1) to Program Files and hands
; the machine-wide setup to xntsrv-register; the uninstaller calls
; xntsrv-unregister.  All setup logic lives in those tools, not here.
;
; Components: the core X server (always, with the XNTsrv Start menu group),
; the bridge services (the Session, WSL and TCP services, and the files for
; Linux guests), audio, and adding the install folder to PATH (off unless
; chosen).  An upgrade offers the previous install's choices, and keeps the
; services' settings.  Silent installs take them from the command line:
;   setup.exe /S [/NOSERVICES|/SERVICES] [/NOGUEST|/GUEST] [/NOAUDIO|/AUDIO]
;                [/PATH|/NOPATH] [/TCP]
; Without them, an upgrade keeps the previous choices and a new install takes
; everything but PATH.  Where the services were not installed before, the
; Session and WSL services are enabled (and TCP too with /TCP).
;
; Build:  makensis /DVERSION=x.y.z /DBUILD=nnnn /DSTAGE=<staged folder> /DOUTFILE=<setup.exe> xntsrv.nsi
; (BUILD: the four-digit build number, see xntsrv/common/xntsrv-build.h.in.)
;
; SPDX-License-Identifier: MIT

Unicode true
!include "LogicLib.nsh"
!include "Sections.nsh"
!include "FileFunc.nsh"
!include "MUI2.nsh"

!ifndef VERSION
  !error "pass /DVERSION=x.y.z"
!endif
!ifndef BUILD
  !define BUILD "0000"
!endif
!ifndef STAGE
  !error "pass /DSTAGE=<staged folder>"
!endif
!ifndef OUTFILE
  !error "pass /DOUTFILE=<setup.exe>"
!endif

!define PUBLISHER "Dmitri Poterianski"
!define UNINSTKEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\XNTsrv"
; Which components are installed, one DWORD each (1 or 0).  Under the key
; xntsrv-register writes, so xntsrv-unregister removes it too.
!define COMPKEY "SOFTWARE\XNTsrv\Components"
; Upstream's own icon and licence text, used as they are.
!define ICON "..\..\xorg-server\hw\xwin\X.ico"
!define LICENCE "..\..\COPYING"

Name "XNTsrv"
OutFile "${OUTFILE}"
InstallDir "$PROGRAMFILES64\XNTsrv"
RequestExecutionLevel admin
SetCompressor /SOLID lzma
!define MUI_ICON "${ICON}"
!define MUI_UNICON "${ICON}"
!define MUI_ABORTWARNING

VIProductVersion "${VERSION}.${BUILD}"
VIAddVersionKey "ProductName" "XNTsrv"
VIAddVersionKey "FileDescription" "XNTsrv Setup"
VIAddVersionKey "FileVersion" "${VERSION}.${BUILD}"
VIAddVersionKey "ProductVersion" "${VERSION}.${BUILD}"
VIAddVersionKey "CompanyName" "${PUBLISHER}"
VIAddVersionKey "LegalCopyright" "${PUBLISHER}; includes VcXsrv, see NOTICE.txt"

InstType "Full"
InstType "X server only"

; The command line, and whether the bridge services were installed before
; (if not, the Session and WSL services are enabled for this install).
Var Params
Var HadServices

!insertmacro MUI_PAGE_LICENSE "${LICENCE}"
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
; The Bridge Service Setup Wizard, offered when the services are installed:
; an interactive install leaves them for it to set up.
!define MUI_FINISHPAGE_RUN
!define MUI_FINISHPAGE_RUN_TEXT "Launch the Bridge Service Setup Wizard"
!define MUI_FINISHPAGE_RUN_FUNCTION LaunchWizard
!define MUI_PAGE_CUSTOMFUNCTION_SHOW FinishPageShow
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES

!insertmacro MUI_LANGUAGE "English"

; ---- remembering the choice ------------------------------------------

!macro RememberComponent SECTION NAME
  ${If} ${SectionIsSelected} ${SECTION}
    WriteRegDWORD HKLM "${COMPKEY}" "${NAME}" 1
  ${Else}
    WriteRegDWORD HKLM "${COMPKEY}" "${NAME}" 0
  ${EndIf}
!macroend

; Select or unselect SECTION as the previous install had it (value 1 or 0);
; then the command line decides: /NO<OPTION> leaves it out, /<OPTION> puts
; it in.
!macro ChooseComponent SECTION NAME OPTION
  ClearErrors
  ReadRegDWORD $1 HKLM "${COMPKEY}" "${NAME}"
  ${IfNot} ${Errors}
    ${If} $1 == 0
      !insertmacro UnselectSection ${SECTION}
    ${Else}
      !insertmacro SelectSection ${SECTION}
    ${EndIf}
  ${EndIf}
  ClearErrors
  ${GetOptions} $Params "/NO${OPTION}" $1
  ${IfNot} ${Errors}
    !insertmacro UnselectSection ${SECTION}
  ${EndIf}
  ClearErrors
  ${GetOptions} $Params "/${OPTION}" $1
  ${IfNot} ${Errors}
    !insertmacro SelectSection ${SECTION}
  ${EndIf}
!macroend

; ---- components ------------------------------------------------------

Section "Core X server" SecCore
  SectionIn RO 1 2
  SetRegView 64
  SetShellVarContext all

  ; Stop a previous install's services and programs so their files can be
  ; replaced, keeping the services, their settings and PATH.  An install
  ; from before --keep-settings does not know it (exit code 2): stop it the
  ; old way, which removes its services; they are then set up afresh.
  ${If} ${FileExists} "$INSTDIR\xntsrv-unregister.exe"
    nsExec::ExecToLog '"$INSTDIR\xntsrv-unregister.exe" --keep-settings'
    Pop $0
    ${If} $0 == 2
      nsExec::ExecToLog '"$INSTDIR\xntsrv-unregister.exe"'
      Pop $0
      StrCpy $HadServices ""
    ${EndIf}
  ${EndIf}

  ; Remove the optional components; the sections below put back the chosen ones.
  RMDir /r "$INSTDIR\audio"
  RMDir /r "$INSTDIR\guest"
  Delete "$SMPROGRAMS\XNTsrv.lnk"
  RMDir /r "$SMPROGRAMS\XNTsrv"

  SetOutPath "$INSTDIR"
  File /r "${STAGE}\core\*.*"
  WriteUninstaller "$INSTDIR\uninstall.exe"

  ; The Start menu group.  Programs we start are always named by their full
  ; path in the install folder, never looked up on PATH.
  CreateDirectory "$SMPROGRAMS\XNTsrv"
  CreateShortCut "$SMPROGRAMS\XNTsrv\XNTsrv (Headless Start).lnk" "$INSTDIR\xntsrvw.exe" "" "$INSTDIR\xntsrv-server.exe" 0
  WriteINIStr "$SMPROGRAMS\XNTsrv\XNTsrv documentation.url" "InternetShortcut" "URL" "https://github.com/dimmskii/xntsrv/tree/master/docs/en-US"
SectionEnd

SectionGroup /e "Bridge services" SecBridge
  ; The services are xntsrv-service.exe, among the core files; -Register
  ; installs them, or removes them when this is left out.
  Section "Services (Session, WSL, TCP)" SecServices
    SectionIn 1
    SetShellVarContext all
    CreateShortCut "$SMPROGRAMS\XNTsrv\Bridge Service Setup Wizard.lnk" "$INSTDIR\xntsrvbwiz.exe" "" "$INSTDIR\xntsrv-server.exe" 0
  SectionEnd

  Section "Files for Linux guests" SecGuest
    SectionIn 1
    SetOutPath "$INSTDIR\guest"
    File /r "${STAGE}\guest\*.*"
  SectionEnd
SectionGroupEnd

Section "Audio" SecAudio
  SectionIn 1
  SetOutPath "$INSTDIR\audio"
  File /r "${STAGE}\audio\*.*"
SectionEnd

; Off unless chosen: the install folder also holds X's own tools (xauth,
; xhost, plink and others), which take any of those names no earlier PATH
; entry has.  -Register appends it (xntsrv-register --path), in full,
; without NSIS's string length limit.
Section /o "Add to PATH" SecPath
SectionEnd

; Last, once every chosen component's files are in place.
Section "-Register"
  SetRegView 64
  SetOutPath "$INSTDIR"

  ; What xntsrv-register is to do with the services and PATH.
  StrCpy $3 ""
  ${IfNot} ${SectionIsSelected} ${SecServices}
    StrCpy $3 "--no-services"
  ${Else}
    ; A silent install enables Session and WSL where there were no services;
    ; an interactive one leaves that to the wizard on the finish page.
    StrCpy $4 ""
    ${If} $HadServices == ""
    ${AndIf} ${Silent}
      StrCpy $4 "session,wsl"
    ${EndIf}
    ClearErrors
    ${GetOptions} $Params "/TCP" $1
    ${IfNot} ${Errors}
      ${If} $4 == ""
        StrCpy $4 "tcp"
      ${Else}
        StrCpy $4 "$4,tcp"
      ${EndIf}
    ${EndIf}
    ${If} $4 != ""
      StrCpy $3 "--enable=$4"
    ${EndIf}
  ${EndIf}
  ${If} ${SectionIsSelected} ${SecPath}
    StrCpy $3 "$3 --path"
  ${Else}
    StrCpy $3 "$3 --no-path"
  ${EndIf}

  nsExec::ExecToLog '"$INSTDIR\xntsrv-register.exe" $3'
  Pop $0
  ${If} $0 != 0
    MessageBox MB_OK|MB_ICONSTOP "Setting up XNTsrv failed (xntsrv-register exit code $0).$\nThe details are in the installer's log window." /SD IDOK
    SetErrorLevel 1
    Abort
  ${EndIf}

  !insertmacro RememberComponent ${SecServices} "Services"
  !insertmacro RememberComponent ${SecGuest} "Guest"
  !insertmacro RememberComponent ${SecAudio} "Audio"
  !insertmacro RememberComponent ${SecPath} "Path"

  WriteRegStr HKLM "${UNINSTKEY}" "DisplayName" "XNTsrv"
  WriteRegStr HKLM "${UNINSTKEY}" "DisplayVersion" "${VERSION}.${BUILD}"
  WriteRegStr HKLM "${UNINSTKEY}" "Publisher" "${PUBLISHER}"
  WriteRegStr HKLM "${UNINSTKEY}" "URLInfoAbout" "https://github.com/dimmskii/xntsrv"
  WriteRegStr HKLM "${UNINSTKEY}" "DisplayIcon" "$INSTDIR\xntsrv-server.exe"
  WriteRegStr HKLM "${UNINSTKEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKLM "${UNINSTKEY}" "UninstallString" '"$INSTDIR\uninstall.exe"'
  WriteRegStr HKLM "${UNINSTKEY}" "QuietUninstallString" '"$INSTDIR\uninstall.exe" /S'
  WriteRegDWORD HKLM "${UNINSTKEY}" "NoModify" 1
  WriteRegDWORD HKLM "${UNINSTKEY}" "NoRepair" 1
SectionEnd

; As the logged-in user, not elevated like the installer: through Explorer.
; An administrator's elevation is the wizard's own business, at Finish.
Function LaunchWizard
  Exec '"$WINDIR\explorer.exe" "$INSTDIR\xntsrvbwiz.exe"'
FunctionEnd

Function FinishPageShow
  ${IfNot} ${SectionIsSelected} ${SecServices}
    ShowWindow $mui.FinishPage.Run ${SW_HIDE}
    SendMessage $mui.FinishPage.Run ${BM_SETCHECK} ${BST_UNCHECKED} 0
  ${EndIf}
FunctionEnd

Function .onInit
  ; Upgrade in place: reuse the folder a previous install registered, and
  ; offer the components it had.
  SetRegView 64
  ReadRegStr $0 HKLM "SOFTWARE\XNTsrv" "InstallDir"
  ${If} $0 != ""
    StrCpy $INSTDIR $0
  ${EndIf}
  ; Installed services, from this or an earlier version.
  StrCpy $HadServices ""
  ReadRegStr $0 HKLM "SYSTEM\CurrentControlSet\Services\XNTsrvSession" "ImagePath"
  ${If} $0 != ""
    StrCpy $HadServices "1"
  ${EndIf}
  ${GetParameters} $Params
  !insertmacro ChooseComponent ${SecServices} "Services" "SERVICES"
  !insertmacro ChooseComponent ${SecGuest} "Guest" "GUEST"
  !insertmacro ChooseComponent ${SecAudio} "Audio" "AUDIO"
  !insertmacro ChooseComponent ${SecPath} "Path" "PATH"
FunctionEnd

Section "Uninstall"
  SetRegView 64
  SetShellVarContext all

  ; Only ever remove a folder that really is an XNTsrv install.
  ${IfNot} ${FileExists} "$INSTDIR\xntsrv-unregister.exe"
    MessageBox MB_OK|MB_ICONSTOP "$INSTDIR does not look like an XNTsrv installation; nothing was removed." /SD IDOK
    SetErrorLevel 1
    Abort
  ${EndIf}

  ; Removes the services, firewall rule and registration; user settings are kept.
  nsExec::ExecToLog '"$INSTDIR\xntsrv-unregister.exe"'
  Pop $0

  Delete "$SMPROGRAMS\XNTsrv.lnk"
  RMDir /r "$SMPROGRAMS\XNTsrv"
  DeleteRegKey HKLM "${UNINSTKEY}"
  RMDir /r "$INSTDIR"
SectionEnd
