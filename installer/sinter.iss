; The Sinter setup wizard (Inno Setup 6.7). Build it with tools\build_installer.ps1, which first
; collects the files to install in build\installer\app (cmake/Package.cmake).
;
; It installs the app, then downloads the models and, for an NVIDIA card, NVIDIA's files. A download
; that is stopped or fails leaves the app installed; running the setup again gets only the rest.

#ifndef AppVersion
  #error Pass /DAppVersion=... (tools\build_installer.ps1 does)
#endif
; Where the models that Sinter converted itself are.
#ifndef ModelsUrl
  #error Pass /DModelsUrl=... (tools\build_installer.ps1 does)
#endif

#define AppName "Sinter"
#define Site "https://aniyow07.github.io/Sinter/"

[Setup]
AppId={{BE59B8D6-DC6D-430C-89D5-9ADCF002CB7C}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher={#AppName}
AppPublisherURL={#Site}
DefaultDirName={autopf}\{#AppName}
DisableProgramGroupPage=yes
DisableWelcomePage=no
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.17763
; The models and NVIDIA's files, which come after the app itself.
ExtraDiskSpaceRequired=5300000000
ArchiveExtraction=full
Compression=lzma2
SolidCompression=yes
LZMAUseSeparateProcess=yes
LZMANumBlockThreads=8
OutputDir=..\build\installer
OutputBaseFilename=SinterSetup
SetupIconFile=..\assets\icon\sinter.ico
UninstallDisplayIcon={app}\sinter.exe
LicenseFile=..\LICENSE
WizardStyle=modern dynamic
WizardSizePercent=115
WizardBackColor=#ecebe7
WizardBackColorDynamicDark=#121315
WizardImageFile=images\side.png
WizardImageFileDynamicDark=images\side.png
WizardSmallImageFile=images\corner.png
WizardSmallImageFileDynamicDark=images\corner.png
WizardSmallImageBackColor=none
WizardSmallImageBackColorDynamicDark=none

[Messages]
WelcomeLabel1=Welcome to Sinter
WelcomeLabel2=Sinter splits songs into vocals, drums, bass and other, and lets you jam with the parts of different songs in one tempo and one key.%n%nSetup installs the app, then downloads the models it needs. That takes a while on a slow connection.
WizardSelectDir=Folder
SelectDirDesc=Where should Sinter go?
SelectDirLabel3=Setup puts Sinter and its models in this folder.
FinishedHeadingLabel=Sinter is ready
FinishedLabel=Sinter is in the Start menu.
FinishedLabelNoIcons=Sinter is installed.

[Files]
Source: "..\build\installer\app\*"; DestDir: "{app}"; Flags: recursesubdirs ignoreversion

[Icons]
Name: "{autoprograms}\{#AppName}"; Filename: "{app}\sinter.exe"

[Run]
Filename: "{app}\sinter.exe"; Description: "Open Sinter"; Flags: postinstall nowait skipifsilent

; What was downloaded, by name: nothing else in the folder is touched. The songs stay too, in
; %LOCALAPPDATA%\Sinter.
[UninstallDelete]
Type: files; Name: "{app}\models\mel_band_roformer_kim.onnx"
Type: files; Name: "{app}\models\htdemucs_ft_*.onnx"
Type: files; Name: "{app}\models\htdemucs_6s.onnx"
Type: files; Name: "{app}\models\beat_this_final0.onnx"
Type: files; Name: "{app}\models\drone_v2.onnx"
Type: files; Name: "{app}\models\songformer_*.onnx"
Type: dirifempty; Name: "{app}\models"
Type: files; Name: "{app}\cudnn*64_9.dll"
Type: files; Name: "{app}\cublas64_13.dll"
Type: files; Name: "{app}\cublasLt64_13.dll"
Type: dirifempty; Name: "{app}"

[Code]
#include "models.iss"
#include "nvidia.iss"
#include "pages.iss"
#include "download.iss"
#include "wizard.iss"
