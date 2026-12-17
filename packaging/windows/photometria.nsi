; Instalador de Photometria para Windows 7 en adelante (NSIS 3, se compila en Linux con makensis).
; Lo arma packaging/windows/make-installer.sh a partir del zip portable de observatorium/windows/make-app.sh:
;   makensis -DVERSION=0.13 -DARCH=i686 -DSRC=…/photometria-win7-i686 -DICON=… -DOUT=… photometria.nsi
;
; Instala en «Archivos de programa\Sculptor Observatorium\Photometria», con un acceso en la carpeta
; «Sculptor Observatorium» del menú Inicio y otro en el escritorio (opcional). El desinstalador queda en
; «Agregar o quitar programas» y pregunta si borra también %LOCALAPPDATA%\photometria (por omisión, no).
; Nunca toca %LOCALAPPDATA%\sculptor-astro-soft, que comparten todas las apps.

Unicode true
SetCompressor /SOLID lzma
RequestExecutionLevel admin
ManifestSupportedOS all

!ifndef VERSION
  !error "Falta -DVERSION=…"
!endif
!ifndef SRC
  !error "Falta -DSRC=carpeta del zip portable"
!endif
!ifndef ARCH
  !define ARCH i686
!endif
!ifndef ICON
  !define ICON "..\..\art\icon\photometria.ico"
!endif
!ifndef OUT
  !define OUT .
!endif

!define APP      "photometria"
!define NAME     "Photometria"
!define SUITE    "Sculptor Observatorium"
!define PUBLISHER "Sculptor Astro Soft"
!define URL      "https://sculptor-astro.net/"
!define UNINSTKEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\${SUITE} ${NAME}"

Name "${NAME} ${VERSION}"
!if "${ARCH}" == "i686"
  OutFile "${OUT}\${APP}-win7-setup.exe"
!else
  OutFile "${OUT}\${APP}-win7-${ARCH}-setup.exe"
!endif
!if "${ARCH}" == "x86_64"
  InstallDir "$PROGRAMFILES64\${SUITE}\${NAME}"
!else
  InstallDir "$PROGRAMFILES\${SUITE}\${NAME}"
!endif
InstallDirRegKey HKLM "${UNINSTKEY}" "InstallLocation"
BrandingText "${PUBLISHER}"

VIProductVersion "${VERSION}.0.0"
VIAddVersionKey /LANG=0 "ProductName" "${NAME}"
VIAddVersionKey /LANG=0 "ProductVersion" "${VERSION}"
VIAddVersionKey /LANG=0 "FileVersion" "${VERSION}"
VIAddVersionKey /LANG=0 "CompanyName" "${PUBLISHER}"
VIAddVersionKey /LANG=0 "FileDescription" "${NAME} ${VERSION}"
VIAddVersionKey /LANG=0 "LegalCopyright" "GPL v3"

!include "MUI2.nsh"
!include "x64.nsh"

!define MUI_ICON   "${ICON}"
!define MUI_UNICON "${ICON}"
!define MUI_ABORTWARNING
!define MUI_LANGDLL_ALLLANGUAGES

!insertmacro MUI_PAGE_LICENSE "${SRC}\LICENSE.txt"
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_RUN "$INSTDIR\bin\${APP}.exe"
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES

!insertmacro MUI_LANGUAGE "Spanish"
!insertmacro MUI_LANGUAGE "English"
!insertmacro MUI_LANGUAGE "French"
!insertmacro MUI_LANGUAGE "Portuguese"
!insertmacro MUI_RESERVEFILE_LANGDLL

LangString SecApp     ${LANG_SPANISH}    "${NAME} (obligatorio)"
LangString SecApp     ${LANG_ENGLISH}    "${NAME} (required)"
LangString SecApp     ${LANG_FRENCH}     "${NAME} (obligatoire)"
LangString SecApp     ${LANG_PORTUGUESE} "${NAME} (obrigatório)"
LangString SecDesk    ${LANG_SPANISH}    "Acceso en el escritorio"
LangString SecDesk    ${LANG_ENGLISH}    "Desktop shortcut"
LangString SecDesk    ${LANG_FRENCH}     "Raccourci sur le bureau"
LangString SecDesk    ${LANG_PORTUGUESE} "Atalho na área de trabalho"
LangString AskData    ${LANG_SPANISH}    "¿Borrar también tus archivos de ${NAME} (preferencias, registro y caché en $LOCALAPPDATA\${APP})?$\n$\nTus imágenes no se tocan."
LangString AskData    ${LANG_ENGLISH}    "Also delete your ${NAME} files (preferences, log and cache in $LOCALAPPDATA\${APP})?$\n$\nYour images are not touched."
LangString AskData    ${LANG_FRENCH}     "Supprimer aussi vos fichiers de ${NAME} (préférences, journal et cache dans $LOCALAPPDATA\${APP}) ?$\n$\nVos images ne sont pas touchées."
LangString AskData    ${LANG_PORTUGUESE} "Apagar também os seus arquivos do ${NAME} (preferências, registro e cache em $LOCALAPPDATA\${APP})?$\n$\nAs suas imagens não são tocadas."
LangString NeedWin7   ${LANG_SPANISH}    "${NAME} necesita Windows 7 o posterior."
LangString NeedWin7   ${LANG_ENGLISH}    "${NAME} needs Windows 7 or later."
LangString NeedWin7   ${LANG_FRENCH}     "${NAME} nécessite Windows 7 ou ultérieur."
LangString NeedWin7   ${LANG_PORTUGUESE} "${NAME} precisa do Windows 7 ou posterior."
LangString Need64     ${LANG_SPANISH}    "Este instalador es de 64 bits. Usá el de 32 bits (i686)."
LangString Need64     ${LANG_ENGLISH}    "This installer is 64-bit. Use the 32-bit one (i686)."
LangString Need64     ${LANG_FRENCH}     "Cet installateur est en 64 bits. Utilisez celui en 32 bits (i686)."
LangString Need64     ${LANG_PORTUGUESE} "Este instalador é de 64 bits. Use o de 32 bits (i686)."

!include "WinVer.nsh"

Function .onInit
  ${IfNot} ${AtLeastWin7}
    MessageBox MB_ICONSTOP "$(NeedWin7)"
    Abort
  ${EndIf}
  !if "${ARCH}" == "x86_64"
    ${IfNot} ${RunningX64}
      MessageBox MB_ICONSTOP "$(Need64)"
      Abort
    ${EndIf}
    SetRegView 64
  !endif
  !insertmacro MUI_LANGDLL_DISPLAY
FunctionEnd

Function un.onInit
  !if "${ARCH}" == "x86_64"
    SetRegView 64
  !endif
  !insertmacro MUI_UNGETLANGUAGE
FunctionEnd

Section "$(SecApp)" SecMain
  SectionIn RO
  SetShellVarContext all
  ; Una versión anterior: se reemplaza entera (no quedan DLL ni traducciones viejas).
  RMDir /r "$INSTDIR\bin"
  RMDir /r "$INSTDIR\lib"
  RMDir /r "$INSTDIR\etc"
  RMDir /r "$INSTDIR\share"
  SetOutPath "$INSTDIR"
  File /r "${SRC}\*.*"

  CreateDirectory "$SMPROGRAMS\${SUITE}"
  CreateShortCut "$SMPROGRAMS\${SUITE}\${NAME}.lnk" "$INSTDIR\bin\${APP}.exe" "" "$INSTDIR\bin\${APP}.exe" 0

  WriteUninstaller "$INSTDIR\uninstall.exe"
  WriteRegStr   HKLM "${UNINSTKEY}" "DisplayName"     "${NAME}"
  WriteRegStr   HKLM "${UNINSTKEY}" "DisplayVersion"  "${VERSION}"
  WriteRegStr   HKLM "${UNINSTKEY}" "Publisher"       "${PUBLISHER}"
  WriteRegStr   HKLM "${UNINSTKEY}" "URLInfoAbout"    "${URL}"
  WriteRegStr   HKLM "${UNINSTKEY}" "DisplayIcon"     "$INSTDIR\bin\${APP}.exe"
  WriteRegStr   HKLM "${UNINSTKEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr   HKLM "${UNINSTKEY}" "UninstallString" '"$INSTDIR\uninstall.exe"'
  WriteRegStr   HKLM "${UNINSTKEY}" "QuietUninstallString" '"$INSTDIR\uninstall.exe" /S'
  WriteRegDWORD HKLM "${UNINSTKEY}" "NoModify" 1
  WriteRegDWORD HKLM "${UNINSTKEY}" "NoRepair" 1
SectionEnd

Section "$(SecDesk)" SecDesktop
  SetShellVarContext all
  CreateShortCut "$DESKTOP\${NAME}.lnk" "$INSTDIR\bin\${APP}.exe" "" "$INSTDIR\bin\${APP}.exe" 0
SectionEnd

Section "Uninstall"
  SetShellVarContext all
  Delete "$DESKTOP\${NAME}.lnk"
  Delete "$SMPROGRAMS\${SUITE}\${NAME}.lnk"
  RMDir "$SMPROGRAMS\${SUITE}"              ; solo si quedó vacía (las otras apps de la suite siguen)
  RMDir /r "$INSTDIR\bin"
  RMDir /r "$INSTDIR\lib"
  RMDir /r "$INSTDIR\etc"
  RMDir /r "$INSTDIR\share"
  RMDir /r "$INSTDIR\tests"
  Delete "$INSTDIR\*.txt"
  Delete "$INSTDIR\pruebas.cmd"
  Delete "$INSTDIR\uninstall.exe"
  RMDir "$INSTDIR"
  RMDir "$INSTDIR\.."                       ; «Sculptor Observatorium», solo si quedó vacía
  DeleteRegKey HKLM "${UNINSTKEY}"

  ; Los archivos del usuario: se pregunta, y por omisión se conservan (en silencio, /S, también).
  SetShellVarContext current
  IfFileExists "$LOCALAPPDATA\${APP}\*.*" 0 done
    MessageBox MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2 "$(AskData)" /SD IDNO IDNO done
    RMDir /r "$LOCALAPPDATA\${APP}"
  done:
SectionEnd
