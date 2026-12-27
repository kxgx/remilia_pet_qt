; Inno Setup 安装脚本 — 蕾米埃尔桌宠
; 用法: iscc installer.iss
; CI 用法: iscc /DBuildDir="<repo>\build-static\Release" installer.iss

#ifndef BuildDir
#define BuildDir "build-static\Release"
#endif

#define MyAppName "蕾米埃尔桌宠"
#define MyAppExeName "蕾米埃尔桌宠_Qt6.exe"
#define MyAppVersion "1.0.12"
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
