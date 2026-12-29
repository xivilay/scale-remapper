#ifndef AppVersion
  #define AppVersion "1.0.0"
#endif
#ifndef ArtefactsDir
  #define ArtefactsDir "..\..\build\ScaleRemapper_artefacts\Release"
#endif
#ifndef SourceRoot
  #define SourceRoot "..\.."
#endif
#ifndef OutputDir
  #define OutputDir "..\..\dist"
#endif
#ifndef NoticesFile
  #define NoticesFile "..\..\docs\THIRD_PARTY_NOTICES.md"
#endif

[Setup]
AppId={{8D7B1E3E-4D6A-4E6E-A3E4-6B5D9F8A1C2E}
AppName=ScaleRemapper
AppVersion={#AppVersion}
AppPublisher=xivilay
AppPublisherURL=https://github.com/xivilay/scale-remapper
DefaultDirName={autopf}\ScaleRemapper
DefaultGroupName=ScaleRemapper
LicenseFile={#SourceRoot}\LICENSE.md
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
Compression=lzma2/ultra64
SolidCompression=yes
WizardStyle=modern
OutputDir={#OutputDir}
OutputBaseFilename=ScaleRemapper-Windows-Setup

[Types]
Name: "full"; Description: "Full installation (Standalone, VST3, LV2)"
Name: "plugins"; Description: "Plug-ins only (VST3, LV2)"
Name: "custom"; Description: "Custom installation"; Flags: iscustom

[Components]
Name: "standalone"; Description: "Standalone Application"; Types: full custom
Name: "vst3"; Description: "VST3 Plug-in"; Types: full plugins custom
Name: "lv2"; Description: "LV2 Plug-in"; Types: full plugins custom

[Files]
Source: "{#ArtefactsDir}\Standalone\ScaleRemapper.exe"; DestDir: "{app}"; Components: standalone; Flags: ignoreversion
Source: "{#ArtefactsDir}\VST3\ScaleRemapper.vst3\*"; DestDir: "{commoncf64}\VST3\ScaleRemapper.vst3"; Components: vst3; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#ArtefactsDir}\LV2\ScaleRemapper.lv2\*"; DestDir: "{commoncf64}\LV2\ScaleRemapper.lv2"; Components: lv2; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#SourceRoot}\LICENSE.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#NoticesFile}"; DestDir: "{app}"; DestName: "THIRD_PARTY_NOTICES.txt"; Flags: ignoreversion

[Icons]
Name: "{group}\ScaleRemapper"; Filename: "{app}\ScaleRemapper.exe"; Components: standalone
Name: "{group}\Uninstall ScaleRemapper"; Filename: "{uninstallexe}"
