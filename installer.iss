; Inno Setup 安装脚本 — 蕾米埃尔桌宠
; 用法: iscc installer.iss
; CI 用法: iscc /DBuildDir="<repo>\build-static\Release" installer.iss
;          iscc /DBuildDir="<repo>\build-static-arm64\Release" /DArm64 installer.iss

#ifndef BuildDir
#define BuildDir "build-static\Release"
#endif

#define MyAppName "蕾米埃尔桌宠"
#define MyAppExeName "蕾米埃尔桌宠_Qt6.exe"
#define MyAppVersion "1.0.16"
#define MyAppPublisher "b站星光-k"
#define MyAppURL "https://space.bilibili.com/32819169"

[Setup]
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppPublisher={#MyAppPublisher}
AppPublisherURL={#MyAppURL}
DefaultDirName={autopf}\{#MyAppName}
DefaultGroupName={#MyAppName}
OutputBaseFilename=蕾米埃尔桌宠_Setup_v{#MyAppVersion}
Compression=lzma2/ultra64
SolidCompression=yes
UninstallDisplayIcon={app}\{#MyAppExeName}
PrivilegesRequired=lowest
WizardStyle=modern
; 架构安装包：ARM64 静态版仅允许在 ARM64 Windows 上安装；x64 静态版仅允许
; x64 兼容（含 ARM64 Windows 11 的 x64 模拟）且排除 ARM64，避免与 ARM64 包混装。
#ifdef Arm64
ArchitecturesAllowed=arm64
ArchitecturesInstallIn64BitMode=arm64
#else
ArchitecturesAllowed=x64compatible and not arm64
ArchitecturesInstallIn64BitMode=x64compatible
#endif

[Languages]
Name: "chinese"; MessagesFile: "compiler:Languages\ChineseSimplified.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"
Name: "autostart";   Description: "登录时自动启动"

[Files]
Source: "{#BuildDir}\{#MyAppExeName}"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{group}\{#MyAppName}";          Filename: "{app}\{#MyAppExeName}"
Name: "{group}\卸载{#MyAppName}";       Filename: "{uninstallexe}"
Name: "{autodesktop}\{#MyAppName}";     Filename: "{app}\{#MyAppExeName}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#MyAppExeName}"; Description: "{cm:LaunchProgram,{#MyAppName}}"; Flags: nowait postinstall skipifsilent

[Registry]
; 登录时自启 — HKCU Run（用户级，无需管理员，用户登录时触发）
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueName: "{#MyAppName}"; ValueType: string; ValueData: """{app}\{#MyAppExeName}"""; Tasks: autostart; Flags: uninsdeletevalue
; 清除任务管理器「已禁用」标记，确保默认勾选的登录自启真实生效
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Explorer\StartupApproved\Run"; ValueName: "{#MyAppName}"; ValueType: none; Tasks: autostart; Flags: deletevalue
