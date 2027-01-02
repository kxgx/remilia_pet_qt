// main.cpp — 程序入口
// 先处理帮助/版本与终端控制命令，再启动 GUI 主实例和本地命令服务。
#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QIcon>
#include <QLockFile>
#include <QProcess>
#include <QThread>

#include "petwindow.h"
#include "cli.h"
#include "gifascii.h"

#include <cstdio>

#ifdef Q_OS_MACOS
#include <objc/objc.h>
#include <objc/message.h>
#endif

namespace
{
class ConsoleScope
{
    public:
    ConsoleScope()
    {
        Cli::prepareConsole();
    }
    ~ConsoleScope()
    {
        Cli::restoreConsole();
    }
};

void writeStandard(FILE *stream, const QString &text)
{
    QByteArray bytes = text.toUtf8();
    if (!bytes.endsWith('\n'))
        bytes.append('\n');
    std::fwrite(bytes.constData(), 1, static_cast<size_t>(bytes.size()), stream);
    std::fflush(stream);
}

bool launchInBackground()
{
    QString program = QCoreApplication::applicationFilePath();
#if defined(Q_OS_LINUX)
    // AppImage 必须经 $APPIMAGE 重新挂载启动；直接执行内部二进制在父进程退出后会丢失挂载。
    const QString appImage = qEnvironmentVariable("APPIMAGE");
    if (!appImage.isEmpty())
        program = appImage;
#endif
    // 后台实例的标准流指向空设备，避免它继续占用调用方（终端/管道）的输出句柄。
    QProcess process;
    process.setProgram(program);
    process.setArguments(QStringList());
    process.setWorkingDirectory(QDir::currentPath());
    process.setStandardInputFile(QProcess::nullDevice());
    process.setStandardOutputFile(QProcess::nullDevice());
    process.setStandardErrorFile(QProcess::nullDevice());
#ifdef Q_OS_WIN
    // QProcess 默认 inheritHandles=true，会让后台实例继续持有调用方管道的可继承句柄。
    // GUI 子进程不需要继承任何句柄，关闭继承后 `show` 被管道捕获时才能立即返回。
    process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *arguments)
                                              { arguments->inheritHandles = false; });
#endif
    return process.startDetached();
}

bool waitForServer(int timeoutMs)
{
    QElapsedTimer timer;
    timer.start();
    Cli::Command status;
    status.action = Cli::Action::Status;
    while (timer.elapsed() < timeoutMs)
    {
        Cli::Result result;
        QString error;
        if (Cli::sendCommand(status, &result, &error, 200) == Cli::SendOutcome::Ok && result.ok)
            return true;
        QThread::msleep(50);
    }
    return false;
}

bool forwardShow(int timeoutMs)
{
    Cli::Command showCommand;
    showCommand.action = Cli::Action::Show;
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs)
    {
        const int remaining = timeoutMs - static_cast<int>(timer.elapsed());
        if (remaining <= 0)
            break;
        Cli::Result result;
        QString error;
        if (Cli::sendCommand(showCommand, &result, &error, qMin(remaining, 250)) == Cli::SendOutcome::Ok && result.ok)
            return true;
        QThread::msleep(50);
    }
    return false;
}

void configureApplication(QCoreApplication &app)
{
    app.setOrganizationName("RemiliaPet");
    app.setApplicationName("RemiliaPet");
#ifdef REMILIA_PET_VERSION
    app.setApplicationVersion(QStringLiteral(REMILIA_PET_VERSION));
#endif
}
} // namespace

int main(int argc, char *argv[])
{
    const QStringList arguments = Cli::commandLineArguments(argc, argv);
    Cli::Command command;
    QString parseError;
    if (!Cli::parseArguments(arguments, command, &parseError))
    {
        ConsoleScope console;
        writeStandard(stderr, QStringLiteral("错误：%1").arg(parseError));
        writeStandard(stderr, QStringLiteral("运行 remilia-pet help 查看用法。"));
        return 2;
    }
    if (command.action == Cli::Action::Help)
    {
        ConsoleScope console;
        writeStandard(stdout, Cli::helpText(command.topic));
        return 0;
    }
    if (command.action == Cli::Action::Version)
    {
        ConsoleScope console;
        writeStandard(stdout, Cli::versionText());
        return 0;
    }
    if (command.action == Cli::Action::Dance)
    {
        QCoreApplication app(argc, argv);
        configureApplication(app);
        ConsoleScope console;
        QString error;
        const int exitCode = GifAscii::play(command.number, command.columns, &error);
        if (!error.isEmpty())
            writeStandard(stderr, error);
        return exitCode;
    }

    if (command.action != Cli::Action::Launch)
    {
        QCoreApplication app(argc, argv);
        configureApplication(app);
        Cli::Result response;
        QString transportError;
        const Cli::SendOutcome outcome = Cli::sendCommand(command, &response, &transportError);

        if (outcome == Cli::SendOutcome::NoServer && command.action == Cli::Action::Show)
        {
            const bool started = launchInBackground();
            const bool ready = started && waitForServer(5000);
            ConsoleScope console;
            if (ready)
            {
                writeStandard(stdout, QStringLiteral("已启动并显示桌宠"));
                return 0;
            }
            writeStandard(stderr, started ? QStringLiteral("启动桌宠超时，请检查程序是否正常运行") : QStringLiteral("无法在后台启动桌宠"));
            return 1;
        }

        ConsoleScope console;
        if (outcome == Cli::SendOutcome::NoServer)
        {
            writeStandard(stderr, QStringLiteral("蕾米埃尔桌宠未运行，无法执行 %1。").arg(Cli::actionName(command.action)));
            writeStandard(stderr, QStringLiteral("可先运行 remilia-pet 或 remilia-pet show 启动。"));
            return 1;
        }
        if (outcome == Cli::SendOutcome::Failed)
        {
            writeStandard(stderr, QStringLiteral("与桌宠通信失败：%1").arg(transportError));
            return 1;
        }
        if (!response.ok)
        {
            writeStandard(stderr, response.message);
            return 1;
        }
        writeStandard(stdout, response.message);
        return 0;
    }

    qputenv("QT_ENABLE_HIGHDPI_SCALING", "0");
    QApplication app(argc, argv);
    configureApplication(app);
    qputenv("QT_QPA_PLATFORM_PLUGIN_PATH",
            (QCoreApplication::applicationDirPath() + "/platforms").toUtf8());
    app.addLibraryPath(QCoreApplication::applicationDirPath());
    app.setWindowIcon(QIcon(":/icon.png"));
    app.setQuitOnLastWindowClosed(false);

#ifdef Q_OS_MACOS
    // Hide Dock icon, keep menu bar tray
    Class nsapp = (Class)objc_getClass("NSApplication");
    if (nsapp)
    {
        id sharedApp = ((id (*)(Class, SEL))objc_msgSend)(nsapp, sel_registerName("sharedApplication"));
        // NSApplicationActivationPolicyAccessory = 1
        ((void (*)(id, SEL, long))objc_msgSend)(sharedApp, sel_registerName("setActivationPolicy:"), 1L);
    }
#endif

    // QLocalServer::listen() 本身不是跨进程互斥（Windows 命名管道可重复监听，
    // Unix 的 socket rename 也会覆盖）；必须先用独立的实例锁选出唯一主进程并持有至退出。
    QLockFile instanceLock(Cli::instanceLockPath());
    // 长生命周期锁：关闭按年龄判定过期，崩溃残留仍由 QLockFile 按 PID/进程名校验清理。
    instanceLock.setStaleLockTime(0);
    if (!instanceLock.tryLock(0))
    {
        // 主实例可能仍在初始化：轮询并转发显示命令，而不是另起一个新的桌宠。
        return forwardShow(5000) ? 0 : 1;
    }
    CliServer server;
    QString listenError;
    if (!server.listen(&listenError))
    {
        // 同名命令服务已存在（并非本实例锁的持有者）：转发显示后退出，不抢占通道。
        return forwardShow(2000) ? 0 : 1;
    }

    DesktopPet pet;
    server.setHandler([&pet](const Cli::Command &cliCommand)
                      { return pet.executeCliCommand(cliCommand); });
    server.setQuitHandler([]()
                          { QCoreApplication::quit(); });
    return app.exec();
}
