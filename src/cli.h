// cli.h — 终端命令：参数解析、本地 IPC 协议与命令服务端
// 同一用户只运行一个桌宠实例：后续终端命令通过 QLocalSocket 发送给主实例执行。
#pragma once

#include <QByteArray>
#include <QHash>
#include <QLocalServer>
#include <QObject>
#include <QString>
#include <QStringList>
#include <functional>

class QLocalSocket;

namespace Cli
{
enum class Action
{
    Launch,
    Help,
    Version,
    Show,
    Hide,
    Toggle,
    Status,
    Quit,
    ResetPosition,
    ResetSize,
    Opacity,
    ResetOpacity,
    Scale,
    ResetScale,
    Volume,
    Top,
    MouseThrough,
    AutoStart,
    Dance
};

struct Command
{
    Action action = Action::Launch;
    QString value; // 设置值：数字字符串、"reset" 或 "on"/"off"；查询命令为空
    int number = 0;
    int columns = 0; // 彩蛋 dance 的终端字符列宽；0 表示自动
    QString topic;   // help 命令查看的主题（规范命令名）
};

struct Result
{
    bool ok = true;
    QString message;
};

enum class SendOutcome
{
    Ok,
    NoServer,
    Failed
};

// Windows 使用宽字符命令行（保留中文路径参数）；其他平台直接读取 argv。
QStringList commandLineArguments(int argc, char **argv);
// 解析终端参数。失败时返回 false 并通过 error 给出中文原因。
bool parseArguments(const QStringList &arguments, Command &command, QString *error = nullptr);
QString actionName(Action action);
QString helpText(const QString &topic = QString());
QString versionText();
QString serverName();
QString instanceLockPath();

QByteArray encodeRequest(const Command &command);
bool decodeRequest(const QByteArray &data, Command &command, QString *error = nullptr);
QByteArray encodeResponse(const Result &result);
bool decodeResponse(const QByteArray &data, Result &result, QString *error = nullptr);
// 发送命令并等待响应；连接失败时区分“没有运行实例”和其他传输错误。
SendOutcome sendCommand(const Command &command, Result *result, QString *error = nullptr, int timeoutMs = 5000);

// Windows GUI 子系统程序在终端中运行时，按需挂接父控制台并临时使用 UTF-8 代码页。
void prepareConsole();
void restoreConsole();
} // namespace Cli

// 主实例内的本地命令服务：接收 JSON 行请求，调用桌宠命令处理器并回写结果。
class CliServer : public QObject
{
    public:
    using Handler = std::function<Cli::Result(const Cli::Command &)>;
    using QuitHandler = std::function<void()>;

    explicit CliServer(QObject *parent = nullptr);
    bool listen(QString *error = nullptr);
    void setHandler(Handler handler);
    void setQuitHandler(QuitHandler handler);

    private:
    void onNewConnection();
    void onReadyRead(QLocalSocket *socket);
    void onDisconnected(QLocalSocket *socket);
    void writeResponse(QLocalSocket *socket, const Cli::Result &result);

    QLocalServer m_server;
    QHash<QLocalSocket *, QByteArray> m_buffers;
    Handler m_handler;
    QuitHandler m_quitHandler;
    bool m_quitScheduled = false;
};
