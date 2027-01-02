// gifascii.cpp — 把 Gif 帧降采样成亮度字符画；终端中隐藏光标原地刷新，按帧延时播放
#include "gifascii.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QStandardPaths>
#include <QThread>
#include <QVector>

#include <csignal>
#include <cstdio>

#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <sys/ioctl.h>
#include <unistd.h>
#endif

namespace
{
volatile std::sig_atomic_t gStopRequested = 0;

void requestStop(int)
{
    gStopRequested = 1;
}

class SignalGuard
{
    public:
    SignalGuard()
    {
        gStopRequested = 0;
        m_previousInt = std::signal(SIGINT, requestStop);
#ifdef SIGTERM
        m_previousTerm = std::signal(SIGTERM, requestStop);
#endif
    }
    ~SignalGuard()
    {
        std::signal(SIGINT, m_previousInt);
#ifdef SIGTERM
        std::signal(SIGTERM, m_previousTerm);
#endif
    }

    private:
    using Handler = void (*)(int);
    Handler m_previousInt = SIG_DFL;
#ifdef SIGTERM
    Handler m_previousTerm = SIG_DFL;
#endif
};

class TerminalGuard
{
    public:
    TerminalGuard()
    {
#ifdef Q_OS_WIN
        m_output = GetStdHandle(STD_OUTPUT_HANDLE);
        DWORD mode = 0;
        if (m_output && m_output != INVALID_HANDLE_VALUE && GetConsoleMode(m_output, &mode))
        {
            m_tty = true;
            m_originalMode = mode;
            // Windows 10+ 控制台支持 VT 转义；不支持时退化为静态打印一帧。
            m_animated = SetConsoleMode(m_output, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING) != 0;
            CONSOLE_SCREEN_BUFFER_INFO info;
            if (GetConsoleScreenBufferInfo(m_output, &info))
            {
                m_columns = info.srWindow.Right - info.srWindow.Left + 1;
                m_rows = info.srWindow.Bottom - info.srWindow.Top + 1;
            }
        }
#else
        m_tty = isatty(STDOUT_FILENO) == 1;
        m_animated = m_tty;
        struct winsize size = {};
        if (m_tty && ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) == 0)
        {
            m_columns = size.ws_col;
            m_rows = size.ws_row;
        }
#endif
    }
    ~TerminalGuard()
    {
        if (m_animated)
        {
            std::fputs("\x1b[?25h", stdout);
            std::fflush(stdout);
        }
#ifdef Q_OS_WIN
        if (m_tty)
            SetConsoleMode(m_output, m_originalMode);
#endif
    }
    TerminalGuard(const TerminalGuard &) = delete;
    TerminalGuard &operator=(const TerminalGuard &) = delete;

    bool tty() const
    {
        return m_tty;
    }
    bool animated() const
    {
        return m_animated;
    }
    int columns() const
    {
        return m_columns;
    }
    int rows() const
    {
        return m_rows;
    }

    private:
    bool m_tty = false;
    bool m_animated = false;
    int m_columns = 0;
    int m_rows = 0;
#ifdef Q_OS_WIN
    HANDLE m_output = INVALID_HANDLE_VALUE;
    DWORD m_originalMode = 0;
#endif
};

QString idleGifPath()
{
    const QStringList roots = {
        QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/RemiliaPet/resources/",
        QCoreApplication::applicationDirPath() + "/resources/",
        QCoreApplication::applicationDirPath() + "/资源/"};
    for (const QString &root : roots)
    {
        if (!QDir(root).exists())
            continue;
        const QString override = root + "gif/idle.gif";
        if (QFileInfo::exists(override))
            return override;
        break;
    }
    return QStringLiteral(":/gif/idle.gif");
}

bool loadFrames(const QString &path, QVector<QImage> &frames, QVector<int> &delays, QString *error)
{
    QImageReader reader(path);
    reader.setDecideFormatFromContent(true);
    if (!reader.canRead())
    {
        if (error)
            *error = QStringLiteral("无法读取待机 GIF：%1").arg(reader.errorString());
        return false;
    }
    // 动画格式的 read() 会自动前进到下一帧；额外调用 jumpToNextImage() 会让遍历在第一帧后终止。
    while (true)
    {
        const QImage frame = reader.read();
        if (frame.isNull())
        {
            if (frames.isEmpty())
            {
                if (error)
                    *error = QStringLiteral("无法读取待机 GIF：%1").arg(reader.errorString());
                return false;
            }
            break;
        }
        frames.append(frame.convertToFormat(QImage::Format_ARGB32));
        delays.append(qBound(20, reader.nextImageDelay(), 2000));
    }
    if (frames.isEmpty())
    {
        if (error)
            *error = QStringLiteral("待机 GIF 没有可显示的帧");
        return false;
    }
    return true;
}

QByteArray renderFrame(const QImage &frame, int columns, int rows)
{
    static const char kRamp[] = ".:-=+*#%@";
    constexpr int kRampLength = sizeof(kRamp) - 1;
    const QImage scaled = frame.scaled(columns, rows, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_ARGB32);
    QByteArray result;
    result.resize(rows * (columns + 1));
    char *out = result.data();
    for (int y = 0; y < rows; ++y)
    {
        const QRgb *line = reinterpret_cast<const QRgb *>(scaled.constScanLine(y));
        for (int x = 0; x < columns; ++x)
        {
            const QRgb pixel = line[x];
            const int alpha = qAlpha(pixel);
            char glyph = ' ';
            if (alpha >= 24)
            {
                const int luminance = (qRed(pixel) * 299 + qGreen(pixel) * 587 + qBlue(pixel) * 114) / 1000;
                const int value = (luminance * alpha + 127) / 255;
                const int level = qBound(0, value * (kRampLength - 1) / 255, kRampLength - 1);
                glyph = kRamp[level];
            }
            *out++ = glyph;
        }
        *out++ = '\n';
    }
    return result;
}

void chooseGeometry(int sourceWidth, int sourceHeight, bool tty, int terminalColumns, int terminalRows, int requestedColumns, int *columns, int *rows)
{
    int width = requestedColumns > 0 ? requestedColumns : 48;
    if (tty && terminalColumns > 0)
        width = qMin(width, qMax(16, terminalColumns - 2));
    if (tty && terminalRows > 0)
    {
        const int maxRows = qMax(1, terminalRows - 2);
        const int maxWidthByHeight = qMax(16, (maxRows * 2 * sourceWidth) / qMax(1, sourceHeight));
        width = qMin(width, maxWidthByHeight);
    }
    width = qBound(16, width, 120);
    *columns = width;
    *rows = qMax(1, qRound(width * static_cast<double>(sourceHeight) / qMax(1, sourceWidth) * 0.5));
}

void sleepInterruptible(int milliseconds)
{
    int remaining = milliseconds;
    while (remaining > 0 && !gStopRequested)
    {
        const int slice = qMin(20, remaining);
        QThread::msleep(static_cast<unsigned long>(slice));
        remaining -= slice;
    }
}
} // namespace

namespace GifAscii
{
int play(int loops, int columns, QString *error)
{
    loops = qBound(1, loops, 20);
    if (columns > 0)
        columns = qBound(16, columns, 120);

    QVector<QImage> frames;
    QVector<int> delays;
    if (!loadFrames(idleGifPath(), frames, delays, error))
        return 1;

    TerminalGuard terminal;
    int columnsOut = 0;
    int rowsOut = 0;
    chooseGeometry(frames.first().width(), frames.first().height(), terminal.tty(), terminal.columns(), terminal.rows(), columns, &columnsOut, &rowsOut);

    QVector<QByteArray> rendered;
    rendered.reserve(frames.size());
    for (const QImage &frame : frames)
        rendered.append(renderFrame(frame, columnsOut, rowsOut));

    if (!terminal.animated())
    {
        const QByteArray &first = rendered.first();
        if (std::fwrite(first.constData(), 1, static_cast<size_t>(first.size()), stdout) != static_cast<size_t>(first.size()) || std::fflush(stdout) != 0)
        {
            if (error)
                *error = QStringLiteral("写入终端失败");
            return 1;
        }
        return 0;
    }

    SignalGuard signalGuard;
    // 先预留 rowsOut 行再回到起始行：终端底部首帧换行触发滚动时，后续“上移 rowsOut 行”仍能对齐。
    const QByteArray prefix = QByteArray("\x1b[?25l") + QByteArray(rowsOut, '\n') + "\x1b[" + QByteArray::number(rowsOut) + 'A';
    if (std::fwrite(prefix.constData(), 1, static_cast<size_t>(prefix.size()), stdout) != static_cast<size_t>(prefix.size()) || std::fflush(stdout) != 0)
    {
        if (error)
            *error = QStringLiteral("写入终端失败");
        return 1;
    }
    bool firstFrame = true;
    for (int loop = 0; loop < loops && !gStopRequested; ++loop)
    {
        for (int i = 0; i < rendered.size() && !gStopRequested; ++i)
        {
            if (!firstFrame)
            {
                const QByteArray moveUp = QByteArray("\x1b[") + QByteArray::number(rowsOut) + 'A';
                std::fwrite(moveUp.constData(), 1, static_cast<size_t>(moveUp.size()), stdout);
            }
            const QByteArray &frame = rendered.at(i);
            if (std::fwrite(frame.constData(), 1, static_cast<size_t>(frame.size()), stdout) != static_cast<size_t>(frame.size()) || std::fflush(stdout) != 0)
            {
                if (error)
                    *error = QStringLiteral("写入终端失败");
                return 1;
            }
            firstFrame = false;
            sleepInterruptible(delays.at(i));
        }
    }
    return 0;
}
} // namespace GifAscii
