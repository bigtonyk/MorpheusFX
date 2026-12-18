; MorphFX on Windows: one setup that puts the plug-ins where hosts search and the
; standalone where a player finds it, so a download needs no hand copy.
;
; tools/make_installer.py supplies the four values and compiles this script. It names the
; Release build it was given, so the setup always carries the binaries that build made.

#define AppName "MorphFX"
#define AppVersion GetEnv("MORPHFX_VERSION")
#define SourceDir GetEnv("MORPHFX_ARTEFACTS")
#define DocsDir GetEnv("MORPHFX_DOCS")
#define OutputDir GetEnv("MORPHFX_OUTPUT")

#if AppVersion == ""
  #error MORPHFX_VERSION is empty: run tools/make_installer.py, not iscc alone
#endif
#if SourceDir == ""
  #error MORPHFX_ARTEFACTS is empty: run tools/make_installer.py, not iscc alone
#endif
#if OutputDir == ""
  #error MORPHFX_OUTPUT is empty: run tools/make_installer.py, not iscc alone
#endif

[Setup]
; One identity across versions, so an install over an older build is an upgrade and not a
; second copy in the host's list.
AppId={{A1E8C2D4-7B36-4F0A-9C5E-2D8B6F41C903}
AppName={#AppName}
AppVersion={#AppVersion}
AppPublisher=MorphFX
AppPublisherURL=https://github.com/bigtonyk/MorpheusFX
AppSupportURL=https://github.com/bigtonyk/MorpheusFX
AppUpdatesURL=https://github.com/bigtonyk/MorpheusFX/releases
DefaultDirName={autopf}\MorphFX
DisableProgramGroupPage=yes
; The plug-ins go in the common VST3 and CLAP folders, which all-users hosts search, so the
; install is for the machine and needs the rights to write there.
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir={#OutputDir}
OutputBaseFilename=MorphFX-{#AppVersion}-windows-x64-setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
UninstallDisplayIcon={app}\MorphFX.exe
LicenseFile={#DocsDir}\LICENSE-AGPL-3.0.txt

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
; The VST3 bundle is a directory, not a file: the host reads Contents\x86_64-win\MorphFX.vst3
; inside it, so the whole tree has to land under the name a host scans. The CLAP plug-in is
; one file and goes in the common CLAP folder beside it.
Source: "{#SourceDir}\VST3\MorphFX.vst3\*"; DestDir: "{commoncf}\VST3\MorphFX.vst3"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#SourceDir}\CLAP\MorphFX.clap"; DestDir: "{commoncf}\CLAP"; Flags: ignoreversion
Source: "{#SourceDir}\Standalone\MorphFX.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#DocsDir}\User-Guide.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#OutputDir}\tutorials\*"; DestDir: "{app}\Tutorials"; Flags: ignoreversion recursesubdirs createallsubdirs skipifsourcedoesntexist
Source: "{#DocsDir}\LICENSE-AGPL-3.0.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#DocsDir}\Distribution-Credits.txt"; DestDir: "{app}"; Flags: ignoreversion
; The offer names the source archive of this build, so it travels with the object code.
Source: "{#OutputDir}\Source-Offer.txt"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\MorphFX"; Filename: "{app}\MorphFX.exe"
Name: "{autodesktop}\MorphFX"; Filename: "{app}\MorphFX.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\MorphFX.exe"; Description: "{cm:LaunchProgram,MorphFX}"; Flags: nowait postinstall skipifsilent
