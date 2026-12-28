; The Sinter setup wizard (Inno Setup 6.7). For now only its preview: every page works, but the
; download is pretend and nothing is written to the PC.
;
;   ISCC.exe installer\sinter.iss      ->  build\installer\SinterSetup-preview.exe

#define AppName "Sinter"
#define AppVersion "0.1.0"
#define Site "https://aniyow07.github.io/Sinter/"

[Setup]
AppName={#AppName} (preview)
AppVersion={#AppVersion}
AppPublisher={#AppName}
AppPublisherURL={#Site}
OutputDir=..\build\installer
OutputBaseFilename=SinterSetup-preview
SetupIconFile=..\assets\icon\sinter.ico
LicenseFile=..\LICENSE
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
DisableWelcomePage=no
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
; The preview leaves nothing behind: no folder, no uninstaller.
CreateAppDir=no
Uninstallable=no

[Messages]
WelcomeLabel1=Welcome to Sinter
WelcomeLabel2=Sinter splits songs into vocals, drums, bass and other, and lets you jam with the parts of different songs in one tempo and one key.%n%nSetup installs the app, then downloads the models it needs. That takes a while on a slow connection.%n%nThis is a preview: you can click through every page, but nothing is installed or downloaded.
FinishedHeadingLabel=Sinter is ready
FinishedLabelNoIcons=That was the last page of the preview. Nothing was installed or downloaded.
FinishedLabel=That was the last page of the preview. Nothing was installed or downloaded.
ClickFinish=The real setup puts Sinter in the Start menu.

[Code]
#include "models.iss"
#include "nvidia.iss"
#include "pages.iss"
