// cli.cpp — 终端命令解析、JSON 行协议与本地 IPC 收发
#include "cli.h"

#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QLocalSocket>
#include <QStandardPaths>
#include <QTimer>

#include <cstdio>

#ifdef Q_OS_WIN
#include <windows.h>
#include <sddl.h>
#include <shellapi.h>
#else
#include <unistd.h>
#endif

#ifndef REMILIA_PET_VERSION
#define REMILIA_PET_VERSION "dev"
#endif

namespace
{
constexpr int kMaxMessageBytes = 64 * 1024;

struct Entry
{
    const char *name;
    Cli::Action action;
    int minArgs;
    int maxArgs;
};

const Entry kCommands[] = {
    {"help", Cli::Action::Help, 0, 1},
    {"version", Cli::Action::Version, 0, 0},
    {"show", Cli::Action::Show, 0, 0},
    {"start", Cli::Action::Show, 0, 0},
    {"hide", Cli::Action::Hide, 0, 0},
    {"toggle", Cli::Action::Toggle, 0, 0},
    {"status", Cli::Action::Status, 0, 0},
    {"quit", Cli::Action::Quit, 0, 0},
    {"exit", Cli::Action::Quit, 0, 0},
    {"reset-position", Cli::Action::ResetPosition, 0, 0},
    {"reset-size", Cli::Action::ResetSize, 0, 0},
    {"opacity", Cli::Action::Opacity, 0, 1},
    {"scale", Cli::Action::Scale, 0, 1},
    {"volume", Cli::Action::Volume, 0, 1},
    {"top", Cli::Action::Top, 0, 1},
    {"mouse-through", Cli::Action::MouseThrough, 0, 1},
    {"autostart", Cli::Action::AutoStart, 0, 1},
    {"dance", Cli::Action::Dance, 0, 2},
    {"gif", Cli::Action::Dance, 0, 2},
    {"ascii", Cli::Action::Dance, 0, 2},
};

const Entry *findEntry(const QString &name)
{
    for (const Entry &entry : kCommands)
    {
        if (name == QLatin1String(entry.name))
            return &entry;
    }
    return nullptr;
}

bool parseToggleValue(const QString &text, QString *canonical)
{
    const QString value = text.trimmed().toLower();
    if (value == QStringLiteral("on") || value == QStringLiteral("true") || value == QStringLiteral("1"))
    {
        *canonical = QStringLiteral("on");
        return true;
    }
    if (value == QStringLiteral("off") || value == QStringLiteral("false") || value == QStringLiteral("0"))
    {
        *canonical = QStringLiteral("off");
        return true;
    }
    return false;
}

bool parseIntegerValue(const QString &text, int minimum, int maximum, int *number, QString *error)
{
    bool ok = false;
    const int value = text.trimmed().toInt(&ok, 10);
    if (!ok || value < minimum || value > maximum)
    {
        if (error)
            *error = QStringLiteral("%1 到 %2 之间的整数").arg(minimum).arg(maximum);
        return false;
    }
    *number = value;
    return true;
}

#ifdef Q_OS_WIN
QString windowsUserKey()
{
    // 使用当前进程令牌的 SID 作为同用户隔离键，避免多用户会话共用同名命名管道。
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
        return QString();
    DWORD required = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &required);
    QByteArray buffer(static_cast<int>(required), '\0');
    const bool ok = required > 0 && GetTokenInformation(token, TokenUser, buffer.data(), required, &required);
    CloseHandle(token);
    if (ok)
    {
        const auto *user = reinterpret_cast<const TOKEN_USER *>(buffer.constData());
        LPWSTR sidText = nullptr;
        if (ConvertSidToStringSidW(user->User.Sid, &sidText))
        {
            const QString sid = QString::fromWCharArray(sidText);
            LocalFree(sidText);
            return sid;
        }
    }
    const QString domain = qEnvironmentVariable("USERDOMAIN");
    const QString name = qEnvironmentVariable("USERNAME");
    if (name.isEmpty())
        return QString();
    return domain + "\\" + name;
}

UINT g_savedOutputCodePage = 0;
bool g_attachedParentConsole = false;
#endif
} // namespace

namespace Cli
{
QStringList commandLineArguments(int argc, char **argv)
{
    QStringList arguments;
#ifdef Q_OS_WIN
    int wideArgc = 0;
    LPWSTR *wideArgv = CommandLineToArgvW(GetCommandLineW(), &wideArgc);
    if (wideArgv)
    {
        for (int i = 1; i < wideArgc; i++)
            arguments << QString::fromWCharArray(wideArgv[i]);
        LocalFree(wideArgv);
        return arguments;
    }
#endif
    for (int i = 1; i < argc; i++)
        arguments << QString::fromLocal8Bit(argv[i]);
    return arguments;
}

QString actionName(Action action)
{
    switch (action)
    {
    case Action::Help:
        return QStringLiteral("help");
    case Action::Version:
        return QStringLiteral("version");
    case Action::Show:
        return QStringLiteral("show");
    case Action::Hide:
        return QStringLiteral("hide");
    case Action::Toggle:
        return QStringLiteral("toggle");
    case Action::Status:
        return QStringLiteral("status");
    case Action::Quit:
        return QStringLiteral("quit");
    case Action::ResetPosition:
        return QStringLiteral("reset-position");
    case Action::ResetSize:
        return QStringLiteral("reset-size");
    case Action::Opacity:
    case Action::ResetOpacity:
        return QStringLiteral("opacity");
    case Action::Scale:
    case Action::ResetScale:
        return QStringLiteral("scale");
    case Action::Volume:
        return QStringLiteral("volume");
    case Action::Top:
        return QStringLiteral("top");
    case Action::MouseThrough:
        return QStringLiteral("mouse-through");
    case Action::AutoStart:
        return QStringLiteral("autostart");
    case Action::Dance:
        return QStringLiteral("dance");
    case Action::Launch:
        break;
    }
    return QString();
}

bool parseArguments(const QStringList &arguments, Command &command, QString *error)
{
    command = Command();
    if (arguments.isEmpty())
        return true;

    // 统一成位置参数：--opacity=50 / --opacity 50 都变成 opacity 50；-h、-v 是常用短选项。
    QStringList tokens;
    for (const QString &argument : arguments)
    {
        if (argument == QStringLiteral("-h") || argument == QStringLiteral("--help"))
        {
            tokens << QStringLiteral("help");
        }
        else if (argument == QStringLiteral("-v") || argument == QStringLiteral("-V") || argument == QStringLiteral("--version"))
        {
            tokens << QStringLiteral("version");
        }
        else if (argument.startsWith(QStringLiteral("--")) && argument.size() > 2)
        {
            const QString body = argument.mid(2);
            const int equals = body.indexOf('=');
            if (equals >= 0)
            {
                tokens << body.left(equals);
                tokens << body.mid(equals + 1);
            }
            else
            {
                tokens << body;
            }
        }
        else if (argument.startsWith('-') && argument.size() > 1)
        {
            if (error)
                *error = QStringLiteral("未知选项: %1").arg(argument);
            return false;
        }
        else
        {
            tokens << argument;
        }
    }
    if (tokens.isEmpty())
        return true;

    const QString name = tokens.first().toLower();
    const Entry *entry = findEntry(name);
    if (!entry)
    {
        if (error)
            *error = QStringLiteral("未知命令: %1").arg(tokens.first());
        return false;
    }
    command.action = entry->action;

    if (entry->action == Action::Help)
    {
        if (tokens.size() == 2)
        {
            const Entry *topic = findEntry(tokens.at(1).toLower());
            if (!topic)
            {
                if (error)
                    *error = QStringLiteral("没有名为 \"%1\" 的命令").arg(tokens.at(1));
                return false;
            }
            command.topic = actionName(topic->action);
        }
        else if (tokens.size() > 2)
        {
            if (error)
                *error = QStringLiteral("help 最多接受一个命令名");
            return false;
        }
        return true;
    }

    const int argumentCount = tokens.size() - 1;
    if (argumentCount < entry->minArgs || argumentCount > entry->maxArgs)
    {
        if (error)
        {
            if (entry->maxArgs == 0)
                *error = QStringLiteral("%1 不接受额外参数").arg(name);
            else if (argumentCount > entry->maxArgs)
                *error = QStringLiteral("%1 最多接受 %2 个参数，收到 %3 个").arg(name).arg(entry->maxArgs).arg(argumentCount);
            else
                *error = QStringLiteral("%1 缺少参数").arg(name);
        }
        return false;
    }
    QString parseError;
    if (entry->action == Action::Dance)
    {
        command.number = 2;
        command.columns = 0;
        if (argumentCount >= 1)
        {
            if (!parseIntegerValue(tokens.at(1), 1, 20, &command.number, &parseError))
            {
                if (error)
                    *error = QStringLiteral("%1 次数应为 1 到 20 的整数，实际为 \"%2\"").arg(name, tokens.at(1));
                return false;
            }
        }
        if (argumentCount == 2)
        {
            if (!parseIntegerValue(tokens.at(2), 16, 120, &command.columns, &parseError))
            {
                if (error)
                    *error = QStringLiteral("%1 列宽应为 16 到 120 的整数，实际为 \"%2\"").arg(name, tokens.at(2));
                return false;
            }
        }
        return true;
    }
    if (argumentCount == 0)
        return true;

    const QString value = tokens.at(1);
    const QString lowered = value.trimmed().toLower();
    switch (entry->action)
    {
    case Action::Opacity:
        if (lowered == QStringLiteral("reset"))
        {
            command.action = Action::ResetOpacity;
            command.value = QStringLiteral("reset");
            return true;
        }
        if (!parseIntegerValue(value, 20, 100, &command.number, &parseError))
        {
            if (error)
                *error = QStringLiteral("opacity 参数应为 20 到 100 的整数或 reset，实际为 \"%1\"").arg(value);
            return false;
        }
        command.value = QString::number(command.number);
        return true;
    case Action::Scale:
        if (lowered == QStringLiteral("reset"))
        {
            command.action = Action::ResetScale;
            command.value = QStringLiteral("reset");
            return true;
        }
        if (!parseIntegerValue(value, 30, 300, &command.number, &parseError))
        {
            if (error)
                *error = QStringLiteral("scale 参数应为 30 到 300 的整数或 reset，实际为 \"%1\"").arg(value);
            return false;
        }
        command.value = QString::number(command.number);
        return true;
    case Action::Volume:
        if (!parseIntegerValue(value, 0, 100, &command.number, &parseError))
        {
            if (error)
                *error = QStringLiteral("volume 参数应为 0 到 100 的整数，实际为 \"%1\"").arg(value);
            return false;
        }
        command.value = QString::number(command.number);
        return true;
    case Action::Top:
    case Action::MouseThrough:
    case Action::AutoStart:
        if (!parseToggleValue(value, &command.value))
        {
            if (error)
                *error = QStringLiteral("%1 参数应为 on/off、true/false 或 1/0，实际为 \"%2\"").arg(name, value);
            return false;
        }
        return true;
    default:
        break;
    }

    if (error)
        *error = QStringLiteral("%1 不接受参数").arg(name);
    return false;
}

QString versionText()
{
    return QStringLiteral("蕾米埃尔桌宠 %1").arg(QStringLiteral(REMILIA_PET_VERSION));
}

QString serverName()
{
#ifdef Q_OS_WIN
    static const QString userSuffix = []()
    {
        const QByteArray key = windowsUserKey().toUtf8();
        if (key.isEmpty())
            return QString();
        return QString::fromLatin1(QCryptographicHash::hash(key, QCryptographicHash::Sha256).toHex().left(16));
    }();
    if (!userSuffix.isEmpty())
        return QStringLiteral("remilia-pet-command-v1-") + userSuffix;
    return QStringLiteral("remilia-pet-command-v1");
#else
    // 放在用户临时目录并按 UID 隔离，避免多用户互相占用同名套接字。
    return QDir::tempPath() + QStringLiteral("/remilia-pet-command-v1-%1").arg(QString::number(getuid()));
#endif
}

QString instanceLockPath()
{
#ifdef Q_OS_WIN
    // Windows 的 RuntimeLocation 是用户主目录，实例锁改放每用户临时目录。
    return QDir::tempPath() + QStringLiteral("/remilia-pet-instance-v1.lock");
#else
    // 优先使用按用户隔离的运行时目录；不可用时退回系统临时目录。
    QString directory = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (directory.isEmpty() || !QDir(directory).exists())
        directory = QDir::tempPath();
    return directory + QStringLiteral("/remilia-pet-instance-v1-%1.lock").arg(QString::number(getuid()));
#endif
}

QString helpText(const QString &topic)
{
    if (topic.isEmpty())
    {
        QString text = QStringLiteral(R"(蕾米埃尔桌宠 %1 — 终端控制

用法:
  remilia-pet [命令] [参数]
  remilia-pet --help
  remilia-pet --version

不带参数启动桌宠；已有实例运行时只显示桌宠窗口。

常用命令:
  show, start, --show       显示桌宠（未运行时在后台启动）
  hide, --hide              隐藏桌宠（托盘仍保留）
  toggle, --toggle          切换显示 / 隐藏
  status, --status          查看运行状态与当前设置
  quit, exit, --quit        退出正在运行的桌宠
  reset-position            移回已固定显示器/主屏的右下角
  reset-size                将大小重置为 100%
  opacity [20-100|reset]    查看或设置透明度；reset 恢复 100%
  scale [30-300|reset]      查看或设置缩放百分比；reset 恢复 100%
  volume [0-100]            查看或设置音量
  top [on|off]              查看或设置置顶显示
  mouse-through [on|off]    查看或设置鼠标穿透
  autostart [on|off]        查看或设置登录时自启
  help [命令]               显示帮助，或查看单个命令的用法
  version, -v, --version    显示版本

彩蛋:
  dance [次数] [列宽]       用字符动态播放桌宠待机 GIF（默认 2 次，列宽自动）

选项与约定:
  -h, --help                显示本帮助
  -v, -V, --version         显示版本
  --命令 与 命令 等价，也支持 --opacity=50 这种写法
  top / mouse-through / autostart 可接受 on、off、true、false、1、0
  修改类命令需要桌宠正在运行；show / start 会在未运行时自动启动

退出码:
  0 成功    1 未运行或执行失败    2 参数错误

更多信息: remilia-pet help <命令>)");
        return text.replace(QStringLiteral("%1"), QStringLiteral(REMILIA_PET_VERSION));
    }

    const Entry *entry = findEntry(topic.toLower());
    if (!entry)
        return QString();
    switch (entry->action)
    {
    case Action::Show:
        return QStringLiteral(R"(用法: remilia-pet show

显示桌宠并置于前台。桌宠未运行时会在后台启动。
别名: start、--show。)");
    case Action::Hide:
        return QStringLiteral(R"(用法: remilia-pet hide

隐藏桌宠窗口；程序继续在托盘运行，可用 show 恢复显示。
别名: --hide。)");
    case Action::Toggle:
        return QStringLiteral(R"(用法: remilia-pet toggle

显示时隐藏，隐藏时显示。别名: --toggle。)");
    case Action::Status:
        return QStringLiteral(R"(用法: remilia-pet status

输出桌宠是否显示，以及缩放、透明度、置顶、鼠标穿透、音量和登录自启状态。
别名: --status。)");
    case Action::Quit:
        return QStringLiteral(R"(用法: remilia-pet quit

保存设置并退出桌宠程序。别名: exit、--quit。)");
    case Action::ResetPosition:
        return QStringLiteral(R"(用法: remilia-pet reset-position

将桌宠移回已固定显示器的右下角；未固定显示器时移到主屏右下角，并保存位置。)");
    case Action::ResetSize:
        return QStringLiteral(R"(用法: remilia-pet reset-size

将桌宠大小重置为 100%，同步已打开的侧窗并保存设置。)");
    case Action::Opacity:
    case Action::ResetOpacity:
        return QStringLiteral(R"(用法: remilia-pet opacity [20-100|reset]

不带参数时显示当前透明度；指定 20–100 的整数设置全局透明度；
reset 恢复为 100%。设置会立即生效并保存。)");
    case Action::Scale:
    case Action::ResetScale:
        return QStringLiteral(R"(用法: remilia-pet scale [30-300|reset]

不带参数时显示当前缩放百分比；指定 30–300 的整数调整大小；
reset 恢复为 100%。设置会立即生效并保存。)");
    case Action::Volume:
        return QStringLiteral(R"(用法: remilia-pet volume [0-100]

不带参数时显示当前音量；指定 0–100 的整数设置音量并保存。)");
    case Action::Top:
        return QStringLiteral(R"(用法: remilia-pet top [on|off]

不带参数时显示当前置顶状态；on 开启置顶，off 关闭置顶。
也接受 true/false、1/0。设置会立即生效并保存。)");
    case Action::MouseThrough:
        return QStringLiteral(R"(用法: remilia-pet mouse-through [on|off]

不带参数时显示当前鼠标穿透状态；on 开启鼠标穿透（点击穿过桌宠），
off 关闭。也接受 true/false、1/0。设置会立即生效并保存。)");
    case Action::AutoStart:
        return QStringLiteral(R"(用法: remilia-pet autostart [on|off]

不带参数时显示登录自启的真实状态；on 开启登录时自启，off 关闭。
写入失败时返回失败。也接受 true/false、1/0。)");
    case Action::Help:
        return QStringLiteral(R"(用法: remilia-pet help [命令]

不带参数显示命令总览；指定命令名查看该命令的详细用法。
示例: remilia-pet help opacity)");
    case Action::Version:
        return QStringLiteral(R"(用法: remilia-pet version

显示版本号。等价写法: -v、-V、--version。)");
    case Action::Dance:
        return QStringLiteral(R"(用法: remilia-pet dance [次数] [列宽]

彩蛋：在终端里用字符动态播放桌宠的待机 GIF。
次数 1–20，默认 2；列宽 16–120，默认按终端大小自适应。
输出被重定向时只打印第一帧。别名: gif、ascii。)");
    case Action::Launch:
        break;
    }
    return QString();
}

QByteArray encodeRequest(const Command &command)
{
    QJsonObject object;
    object.insert(QStringLiteral("command"), actionName(command.action));
    if (!command.value.isEmpty())
        object.insert(QStringLiteral("value"), command.value);
    return QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n';
}

bool decodeRequest(const QByteArray &data, Command &command, QString *error)
{
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(data.trimmed(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject())
    {
        if (error)
            *error = QStringLiteral("无效请求：需要 JSON 对象");
        return false;
    }
    const QJsonObject object = document.object();
    const QJsonValue commandValue = object.value(QStringLiteral("command"));
    if (!commandValue.isString() || commandValue.toString().trimmed().isEmpty())
    {
        if (error)
            *error = QStringLiteral("无效请求：缺少 command");
        return false;
    }

    QStringList arguments;
    arguments << commandValue.toString().trimmed();
    const QJsonValue value = object.value(QStringLiteral("value"));
    if (!value.isUndefined() && !value.isNull())
    {
        if (!value.isString())
        {
            if (error)
                *error = QStringLiteral("无效请求：value 必须是字符串");
            return false;
        }
        arguments << value.toString();
    }

    QString parseErrorText;
    if (!parseArguments(arguments, command, &parseErrorText))
    {
        if (error)
            *error = parseErrorText;
        return false;
    }
    if (command.action == Action::Launch || command.action == Action::Help || command.action == Action::Version || command.action == Action::Dance)
    {
        if (error)
            *error = QStringLiteral("该命令不支持远程执行");
        return false;
    }
    return true;
}

QByteArray encodeResponse(const Result &result)
{
    QJsonObject object;
    object.insert(QStringLiteral("ok"), result.ok);
    object.insert(QStringLiteral("message"), result.message);
    return QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n';
}

bool decodeResponse(const QByteArray &data, Result &result, QString *error)
{
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(data.trimmed(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject())
    {
        if (error)
            *error = QStringLiteral("无效响应：需要 JSON 对象");
        return false;
    }
    const QJsonObject object = document.object();
    if (!object.value(QStringLiteral("ok")).isBool() || !object.value(QStringLiteral("message")).isString())
    {
        if (error)
            *error = QStringLiteral("无效响应：缺少 ok 或 message");
        return false;
    }
    result.ok = object.value(QStringLiteral("ok")).toBool();
    result.message = object.value(QStringLiteral("message")).toString();
    return true;
}

SendOutcome sendCommand(const Command &command, Result *result, QString *error, int timeoutMs)
{
    QLocalSocket socket;
    socket.connectToServer(serverName(), QIODevice::ReadWrite);
    if (!socket.waitForConnected(timeoutMs))
    {
        if (error)
            *error = socket.errorString();
        if (socket.error() == QLocalSocket::ServerNotFoundError || socket.error() == QLocalSocket::ConnectionRefusedError)
            return SendOutcome::NoServer;
        return SendOutcome::Failed;
    }

    QElapsedTimer timer;
    timer.start();
    socket.write(encodeRequest(command));
    socket.flush();
    while (socket.bytesToWrite() > 0)
    {
        const int remaining = timeoutMs - static_cast<int>(timer.elapsed());
        if (remaining <= 0)
        {
            if (error)
                *error = QStringLiteral("发送命令超时");
            return SendOutcome::Failed;
        }
        if (!socket.waitForBytesWritten(remaining))
        {
            if (error)
                *error = socket.errorString();
            return SendOutcome::Failed;
        }
    }

    QByteArray data;
    while (!data.contains('\n'))
    {
        if (data.size() > kMaxMessageBytes)
        {
            if (error)
                *error = QStringLiteral("响应过长");
            return SendOutcome::Failed;
        }
        if (socket.bytesAvailable() == 0)
        {
            const int remaining = timeoutMs - static_cast<int>(timer.elapsed());
            if (remaining <= 0)
            {
                if (error)
                    *error = QStringLiteral("等待桌宠响应超时");
                return SendOutcome::Failed;
            }
            if (!socket.waitForReadyRead(remaining))
            {
                if (error)
                    *error = socket.errorString();
                return SendOutcome::Failed;
            }
        }
        data += socket.readAll();
    }
    socket.disconnectFromServer();
    const QByteArray line = data.left(data.indexOf('\n'));
    Result response;
    QString responseError;
    if (!decodeResponse(line, response, &responseError))
    {
        if (error)
            *error = responseError;
        return SendOutcome::Failed;
    }
    if (result)
        *result = response;
    return SendOutcome::Ok;
}

void prepareConsole()
{
#ifdef Q_OS_WIN
    const HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
    const HANDLE error = GetStdHandle(STD_ERROR_HANDLE);
    const DWORD outputType = (output && output != INVALID_HANDLE_VALUE) ? GetFileType(output) : FILE_TYPE_UNKNOWN;
    const DWORD errorType = (error && error != INVALID_HANDLE_VALUE) ? GetFileType(error) : FILE_TYPE_UNKNOWN;
    if ((outputType == FILE_TYPE_UNKNOWN || errorType == FILE_TYPE_UNKNOWN) && AttachConsole(ATTACH_PARENT_PROCESS))
    {
        g_attachedParentConsole = true;
        FILE *stream = nullptr;
        // 只补挂缺失的标准流，保留已经重定向到文件/管道的 stdout 或 stderr。
        if (outputType == FILE_TYPE_UNKNOWN)
            freopen_s(&stream, "CONOUT$", "w", stdout);
        if (errorType == FILE_TYPE_UNKNOWN)
            freopen_s(&stream, "CONOUT$", "w", stderr);
    }
    g_savedOutputCodePage = GetConsoleOutputCP();
    if (g_savedOutputCodePage != 0)
        SetConsoleOutputCP(CP_UTF8);
#endif
}

void restoreConsole()
{
#ifdef Q_OS_WIN
    fflush(stdout);
    fflush(stderr);
    if (g_savedOutputCodePage != 0)
        SetConsoleOutputCP(g_savedOutputCodePage);
    if (g_attachedParentConsole)
    {
        FreeConsole();
        g_attachedParentConsole = false;
    }
#endif
}
} // namespace Cli

CliServer::CliServer(QObject *parent)
    : QObject(parent), m_server(this)
{
    connect(&m_server, &QLocalServer::newConnection, this, &CliServer::onNewConnection);
}

bool CliServer::listen(QString *error)
{
    const QString name = Cli::serverName();
    m_server.setSocketOptions(QLocalServer::UserAccessOption);
    if (m_server.listen(name))
        return true;

    // 先确认同名服务是否真的存活：存活实例绝不能删除；仅清理崩溃残留的套接字。
    QLocalSocket probe;
    probe.connectToServer(name, QIODevice::ReadWrite);
    if (probe.waitForConnected(200))
    {
        probe.disconnectFromServer();
        if (error)
            *error = QStringLiteral("已有桌宠实例正在运行");
        return false;
    }
    QLocalServer::removeServer(name);
    m_server.setSocketOptions(QLocalServer::UserAccessOption);
    if (m_server.listen(name))
        return true;
    if (error)
        *error = m_server.errorString();
    return false;
}

void CliServer::setHandler(Handler handler)
{
    m_handler = std::move(handler);
}

void CliServer::setQuitHandler(QuitHandler handler)
{
    m_quitHandler = std::move(handler);
}

void CliServer::onNewConnection()
{
    while (m_server.hasPendingConnections())
    {
        QLocalSocket *socket = m_server.nextPendingConnection();
        if (!socket)
            continue;
        m_buffers.insert(socket, QByteArray());
        connect(socket, &QLocalSocket::readyRead, this, [this, socket]()
                { onReadyRead(socket); });
        connect(socket, &QLocalSocket::disconnected, this, [this, socket]()
                { onDisconnected(socket); });
        if (socket->bytesAvailable() > 0)
            onReadyRead(socket);
    }
}

void CliServer::onReadyRead(QLocalSocket *socket)
{
    auto it = m_buffers.find(socket);
    if (it == m_buffers.end())
        return;
    it.value().append(socket->readAll());
    if (it.value().size() > kMaxMessageBytes)
    {
        writeResponse(socket, {false, QStringLiteral("请求过长")});
        socket->disconnectFromServer();
        return;
    }
    const int newline = it.value().indexOf('\n');
    if (newline < 0)
        return;

    const QByteArray line = it.value().left(newline);
    it.value().remove(0, newline + 1);
    Cli::Command command;
    QString error;
    if (!Cli::decodeRequest(line, command, &error))
    {
        writeResponse(socket, {false, error.isEmpty() ? QStringLiteral("无效请求") : error});
        return;
    }
    if (!m_handler)
    {
        writeResponse(socket, {false, QStringLiteral("命令服务尚未就绪")});
        return;
    }

    const Cli::Result result = m_handler(command);
    writeResponse(socket, result);
    if (command.action == Cli::Action::Quit && result.ok && !m_quitScheduled)
    {
        m_quitScheduled = true;
        // 先让响应写入管道，再由主事件循环正常退出并触发 aboutToQuit 保存设置。
        QTimer::singleShot(50, this, [this]()
                           {
            if (m_quitHandler)
                m_quitHandler(); });
    }
}

void CliServer::onDisconnected(QLocalSocket *socket)
{
    m_buffers.remove(socket);
    socket->deleteLater();
}

void CliServer::writeResponse(QLocalSocket *socket, const Cli::Result &result)
{
    if (!socket)
        return;
    socket->write(Cli::encodeResponse(result));
    socket->flush();
}
