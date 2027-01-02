// petwindow.cpp — 桌面宠物主窗口 DesktopPet 实现
// 包含 GIF 状态机、托盘、设置、各功能侧窗类定义，以及资源覆盖目录的
// 扫描（loadOverrides）、文件监听（QFileSystemWatcher）与即时重载（applyResourceChanges）。
// macOS ARM64 由 Intel runner 交叉编译（Qt universal2 + CMAKE_OSX_ARCHITECTURES=arm64，见 build.yml）。
#include "petwindow.h"
#include "windowbounds.h"

#include <QApplication>
#include <QMenu>
#include <QAction>
#include <QCursor>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QContextMenuEvent>
#include <QCloseEvent>
#include <QScreen>
#include <QImageReader>
#include <QFile>
#include <QSaveFile>
#include <QDir>
#include <QStandardPaths>
#include <QUrl>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QSlider>
#include <QPushButton>
#include <QMessageBox>
#include <QPointer>
#include <QRandomGenerator>
#include <QPixmap>
#include <QStyle>
#include <QPropertyAnimation>
#include <QGraphicsEffect>
#include <QGraphicsOpacityEffect>
#include <QCheckBox>
#include <QFileSystemWatcher>
#include <QPainter>
#include <QLineEdit>
#include <QIntValidator>
#include <QPen>
#include <QBrush>
#include <QColor>
#include <QFont>
#include <QFontDatabase>
#include <QRectF>
#include <QSettings>
#include <QWidgetAction>
#include <QActionGroup>
#include <QWindow>
#include <QFileDialog>
#include <QDialog>
#include <QEvent>
#include <QSignalBlocker>
#include <QDesktopServices>
#include <cmath>
#include "inappfiledialog.h"
#include "resourcewindow.h"
#include "keydisplaywindow.h"
#include "gamepadwindow.h"
#include "musicwindow.h"
#include "keyhook.h"
#include "gamepad.h"
#include "mediainfo.h"
#include "cli.h"

// 键位显示钩子回调的桌宠实例（构造函数中赋值，声明须在构造函数之前）
static DesktopPet *s_keyPet = nullptr;

// 非常驻音乐信息：暂停后停留 2.5 秒再隐藏；叠加后端/UI 各 800ms 轮询后，
// 从用户暂停到隐藏最坏约 4.1 秒，满足 5 秒内隐藏；恢复播放时重新显示。
static constexpr int kMusicPauseHideMs = 2500;

static QString screenKey(QScreen *screen)
{
    if (!screen)
        return QString();
    const QList<QScreen *> screens = QGuiApplication::screens();
    const QString name = screen->name();
    if (!name.isEmpty())
    {
        const QString serial = screen->serialNumber();
        if (!serial.isEmpty())
            return name + QStringLiteral("|") + serial;
        int duplicateCount = 0, occurrence = 0;
        for (QScreen *s : screens)
        {
            if (s && s->name() == name)
            {
                duplicateCount++;
                if (s == screen)
                    occurrence = duplicateCount;
            }
        }
        if (duplicateCount > 1)
            return QString("%1#%2").arg(name).arg(occurrence);
        return name;
    }
    const QRect geo = screen->geometry();
    return QString("#%1:%2,%3").arg(screens.indexOf(screen)).arg(geo.x()).arg(geo.y());
}

// 全局颜色：色相旋转 + 饱和度 + 亮度，3×3 RGB 矩阵（W3C filter 同款系数），保留 alpha。
// 在 manualPaintFrame 中对每一帧应用，因此覆盖所有状态、全部帧与资源替换后的 GIF。
static void applyColorAdjustment(QImage &image, int hueDegrees, int saturationPercent, int brightnessPercent)
{
    if (image.isNull() || (hueDegrees == 0 && saturationPercent == 100 && brightnessPercent == 100))
        return;
    const double hue = hueDegrees * 3.14159265358979323846 / 180.0;
    const double hc = std::cos(hue), hs = std::sin(hue);
    const double sat = saturationPercent / 100.0;
    const double bri = brightnessPercent / 100.0;
    const double H[3][3] = {
        {0.213 + hc * 0.787 - hs * 0.213, 0.715 - hc * 0.715 - hs * 0.715, 0.072 - hc * 0.072 + hs * 0.928},
        {0.213 - hc * 0.213 + hs * 0.143, 0.715 + hc * 0.285 + hs * 0.140, 0.072 - hc * 0.072 - hs * 0.283},
        {0.213 - hc * 0.213 - hs * 0.787, 0.715 - hc * 0.715 + hs * 0.715, 0.072 + hc * 0.928 + hs * 0.072}};
    const double S[3][3] = {
        {0.213 + 0.787 * sat, 0.715 - 0.715 * sat, 0.072 - 0.072 * sat},
        {0.213 - 0.213 * sat, 0.715 + 0.285 * sat, 0.072 - 0.072 * sat},
        {0.213 - 0.213 * sat, 0.715 - 0.715 * sat, 0.072 + 0.928 * sat}};
    double M[3][3];
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++)
            M[i][j] = bri * (H[i][0] * S[0][j] + H[i][1] * S[1][j] + H[i][2] * S[2][j]);

    for (int y = 0; y < image.height(); y++)
    {
        QRgb *line = reinterpret_cast<QRgb *>(image.scanLine(y));
        for (int x = 0; x < image.width(); x++)
        {
            const QRgb px = line[x];
            const int alpha = qAlpha(px);
            if (alpha == 0)
                continue;
            const double r = qRed(px), g = qGreen(px), b = qBlue(px);
            const int nr = qBound(0, qRound(M[0][0] * r + M[0][1] * g + M[0][2] * b), 255);
            const int ng = qBound(0, qRound(M[1][0] * r + M[1][1] * g + M[1][2] * b), 255);
            const int nb = qBound(0, qRound(M[2][0] * r + M[2][1] * g + M[2][2] * b), 255);
            line[x] = qRgba(nr, ng, nb, alpha);
        }
    }
}

// 作用于功能侧窗顶层的颜色矩阵效果：整窗（文字/边框/背景）统一调色。
// 菜单/对话框不挂效果；桌宠不走此效果，由 manualPaintFrame 按 m_colorAffectsPet 单独处理。
class ColorMatrixEffect : public QGraphicsEffect
{
    public:
    ColorMatrixEffect(int hue, int saturation, int brightness)
        : m_hue(hue), m_saturation(saturation), m_brightness(brightness)
    {
        setEnabled(true);
    }

    void setColor(int hue, int saturation, int brightness)
    {
        if (m_hue == hue && m_saturation == saturation && m_brightness == brightness)
            return;
        m_hue = hue;
        m_saturation = saturation;
        m_brightness = brightness;
        update();
    }

    protected:
    void draw(QPainter *painter) override
    {
        if (!source())
            return;
        QPoint offset;
        const QPixmap pixmap = sourcePixmap(Qt::LogicalCoordinates, &offset, QGraphicsEffect::NoPad);
        if (pixmap.isNull())
            return;
        QImage image = pixmap.toImage().convertToFormat(QImage::Format_ARGB32);
        applyColorAdjustment(image, m_hue, m_saturation, m_brightness);
        painter->drawImage(offset, image);
    }

    private:
    int m_hue;
    int m_saturation;
    int m_brightness;
};
#include <QFileInfo>
#ifdef Q_OS_WIN
#include <windows.h>
#endif
#ifdef Q_OS_MACOS
#include <objc/objc.h>
#include <objc/message.h>
#include <CoreGraphics/CoreGraphics.h>
#endif
#include <QListWidget>
#include <QRegularExpression>

// ========== DesktopPet resource override ==========

QString DesktopPet::resolveResourcePath(const QString &qrcPath) const
{
    QString key;
    if (qrcPath.startsWith("qrc:"))
        key = qrcPath.mid(4);
    else if (qrcPath.startsWith(":/"))
        key = qrcPath.mid(2);
    else
        return qrcPath;

    int dotIdx = key.lastIndexOf('.');
    if (dotIdx > 0)
        key = key.left(dotIdx);
    if (key.startsWith('/'))
        key = key.mid(1);

    if (m_resourceOverrides.contains(key))
        return m_resourceOverrides[key];
    return qrcPath;
}

// 统计 :/dir/base1.ext .. baseN.ext 中连续存在的最大编号（内置 QRC + 覆盖目录都算）。
// 用户放入 card_56.png / drawing_16.png 这类新增编号文件即可被抽到（编号需连续）。
int DesktopPet::numberedResourceCount(const QString &dir, const QString &base, const QString &ext) const
{
    for (int i = 1; i <= 999; i++)
    {
        QString path = resolveResourcePath(QString(":/%1/%2%3%4").arg(dir, base).arg(i).arg(ext));
        if (!QFile::exists(path))
            return i - 1;
    }
    return 999;
}

void DesktopPet::loadOverrides()
{
    QStringList cand;
    cand << QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/RemiliaPet/resources/"
         << QApplication::applicationDirPath() + "/resources/"
         << QApplication::applicationDirPath() + QString::fromUtf8("/\u8D44\u6E90/");
    m_resourceDir.clear();
    for (const QString &d : cand)
    {
        if (QDir(d).exists())
        {
            m_resourceDir = d;
            break;
        }
    }
    if (m_resourceDir.isEmpty())
    {
        m_resourceDir = cand.first();
        // 首次运行（三级候选目录都不存在）：自动创建资源根目录与四个子目录。
        QDir root(m_resourceDir);
        root.mkpath(".");
        const QStringList subDirs = {"gif", "audio", "cards", "drawing"};
        for (const QString &sd : subDirs)
            root.mkpath(sd);
        return;
    }
    struct
    {
        QByteArray sd;
        QByteArray ex;
    } m[] = {
        {"gif", ".gif"}, {"audio", ".wav"}, {"cards", ".png"}, {"drawing", ".png"}};
    for (auto &x : m)
    {
        QDir dir(m_resourceDir + x.sd);
        if (!dir.exists())
        {
            dir.mkpath(".");
            continue;
        }
        for (const QString &f : dir.entryList(QDir::Files))
        {
            QFileInfo fi(dir.absoluteFilePath(f));
            if (fi.suffix().toLower() != x.ex.mid(1))
                continue;
            m_resourceOverrides[x.sd + "/" + fi.completeBaseName()] = fi.absoluteFilePath();
        }
    }
}

void DesktopPet::refreshOverrides()
{
    m_resourceOverrides.clear();
    loadOverrides();
}

// Debounced reload entry: file-manager signals and external watcher events both route
// here, so bursts of changes coalesce into a single applyResourceChanges().
void DesktopPet::scheduleResourceReload()
{
    if (m_resourceWatchTimer)
        m_resourceWatchTimer->start(); // restart the debounce window
    else
        applyResourceChanges();
}

void DesktopPet::startResourceWatcher()
{
    m_resourceWatcher = new QFileSystemWatcher(this);
    connect(m_resourceWatcher, &QFileSystemWatcher::directoryChanged, this, &DesktopPet::onResourceWatchChanged);
    connect(m_resourceWatcher, &QFileSystemWatcher::fileChanged, this, &DesktopPet::onResourceWatchChanged);
    m_resourceWatchTimer = new QTimer(this);
    m_resourceWatchTimer->setSingleShot(true);
    m_resourceWatchTimer->setInterval(300);
    connect(m_resourceWatchTimer, &QTimer::timeout, this, &DesktopPet::applyResourceChanges);
    syncResourceWatcher();
}

// Rebuild the watch set: resource root + existing subdirs + all override files.
// File-level watches also cover in-place overwrites on Linux (dir watches don't).
void DesktopPet::syncResourceWatcher()
{
    if (!m_resourceWatcher)
        return;
    QStringList paths;
    paths << m_resourceDir;
    const QStringList subDirs = {"gif", "audio", "cards", "drawing"};
    for (const QString &s : subDirs)
    {
        QString d = m_resourceDir + s;
        if (QDir(d).exists())
            paths << d;
    }
    for (const QString &f : m_resourceOverrides)
        paths << f;
    for (const QString &p : m_resourceWatcher->directories())
        m_resourceWatcher->removePath(p);
    for (const QString &p : m_resourceWatcher->files())
        m_resourceWatcher->removePath(p);
    m_resourceWatcher->addPaths(paths);
}

void DesktopPet::onResourceWatchChanged(const QString &)
{
    syncResourceWatcher(); // watched paths may have been deleted/recreated
    scheduleResourceReload();
}

// ========== DrawEffectWindow ==========
class DrawEffectWindow : public QWidget
{
    public:
    DrawEffectWindow(DesktopPet *pet, const QString &cardsDir, float scale)
        : QWidget(nullptr, Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool), m_pet(pet), m_cardsDir(cardsDir), m_scale(scale)
    {
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_DeleteOnClose);
        m_label = new QLabel(this);
        m_label->setAlignment(Qt::AlignCenter);
        m_opacity = new QGraphicsOpacityEffect(m_label);
        m_opacity->setOpacity(1.0);
        m_label->setGraphicsEffect(m_opacity);

        m_movie = new QMovie(m_pet->resolveResourcePath(":/gif/draw.gif"), QByteArray(), this);
        m_movie->jumpToFrame(0);
        QSize native = m_movie->frameRect().size();
        if (native.isValid() && native.width() > 0)
        {
            const int pad = 6;
            const int desiredW = qMin(qMax(20, (int)(native.width() * scale)), qMax(20, m_pet->width() - 12));
            const QSize imgSize = WindowBounds::fitAspect(native, desiredW, WindowBounds::imageBox(WindowBounds::availableFor(m_pet->geometry(), m_pet), pad));
            const int sw = imgSize.width(), sh = imgSize.height();
            setFixedSize(sw + pad * 2, sh + pad * 2);
            m_label->setGeometry(pad, pad, sw, sh);
            m_movie->setScaledSize(QSize(sw, sh));
            // Record width ratio to the pet window; later updates follow the pet,
            // not the wheel's m_scale directly.
            if (m_pet->width() > 12)
                m_sizeRatio = (float)desiredW / (float)m_pet->width();
        }
        m_label->setMovie(m_movie);
        m_totalFrames = m_movie->frameCount();
        connect(m_movie, &QMovie::frameChanged, this, &DrawEffectWindow::onFrameChanged);
    }

    void startShow()
    {
        positionNearPet();
        show();
        m_movie->start();
    }

    void updateScaleAndPosition(float scale)
    {
        m_scale = scale;
        QSize native = m_movie->frameRect().size();
        if (native.isValid() && native.width() > 0)
        {
            // 与桌宠窗口等比联动：宽度 = 宠物窗口宽 × 创建时比值，而非 draw.gif × scale
            const int pad = 6;
            const int desiredW = qMin(qMax(20, (int)(m_pet->width() * m_sizeRatio)), qMax(20, m_pet->width() - 12));
            const QSize imgSize = WindowBounds::fitAspect(native, desiredW, WindowBounds::imageBox(WindowBounds::availableFor(m_pet->geometry(), m_pet), pad));
            const int sw = imgSize.width(), sh = imgSize.height();
            setFixedSize(sw + pad * 2, sh + pad * 2);
            m_label->setGeometry(pad, pad, sw, sh);
            if (m_movie && m_movie->state() == QMovie::Running)
                m_movie->setScaledSize(QSize(sw, sh));
            else if (m_cardRevealed)
                renderCardContent();
        }
        positionNearPet();
    }

    private slots:
    void onFrameChanged(int frame)
    {
        if (m_closed)
            return;
        if (m_totalFrames > 0 && frame == m_totalFrames - 1)
        {
            m_movie->stop();
            revealCard();
        }
    }

    private:
    void revealCard()
    {
        if (m_closed)
            return;
        m_pet->setState(DesktopPet::Result);
        m_pet->playSound("result.wav", false);
        m_label->setMovie(nullptr);
        int count = m_pet->numberedResourceCount("cards", "card_", ".png");
        int num = QRandomGenerator::global()->bounded(1, qMax(1, count) + 1);
        m_revealedCardPath = m_pet->resolveResourcePath(m_cardsDir + QString("card_%1.png").arg(num));
        m_cardRevealed = true;
        renderCardContent();
        QPropertyAnimation *anim = new QPropertyAnimation(m_opacity, "opacity", this);
        anim->setDuration(500);
        anim->setStartValue(0.0);
        anim->setEndValue(1.0);
        anim->start(QAbstractAnimation::DeleteWhenStopped);
        QTimer::singleShot(5000, this, &DrawEffectWindow::finishDraw);
    }

    void renderCardContent()
    {
        if (!m_cardRevealed || m_revealedCardPath.isEmpty())
            return;
        QPixmap cardPix(m_revealedCardPath);
        if (cardPix.isNull())
            return;
        int lw = m_label->width(), lh = m_label->height();
        int iw = (int)(lw * 0.5), ih = (int)(lh * 0.5);
        QPixmap scaled = cardPix.scaled(QSize(qMax(5, iw), qMax(5, ih)), Qt::KeepAspectRatio, Qt::SmoothTransformation);
        QPixmap canvas(lw, lh);
        canvas.fill(Qt::transparent);
        QPainter p(&canvas);
        p.setRenderHint(QPainter::Antialiasing);
        QFont font;
        font.setPixelSize(qMax(6, (int)(lh * 0.08)));
        font.setBold(true);
        font.setStyleStrategy(QFont::PreferAntialias);
        p.setFont(font);
        p.setPen(QColor(255, 255, 255));
        int textH = p.fontMetrics().height();
        int spacing = (int)(lh * 0.03);
        int totalH = textH + spacing + scaled.height();
        int startY = (lh - totalH) / 2;
        QRect textR(0, startY, lw, textH);
        p.drawText(textR, Qt::AlignCenter, QString::fromUtf8("调频结果"));
        int cardY = startY + textH + spacing;
        p.drawPixmap((lw - scaled.width()) / 2, cardY, scaled);
        p.end();
        m_label->setPixmap(canvas);
    }

    void finishDraw()
    {
        if (m_pet->m_effectWindow != this)
            return;
        if (m_closed)
            return;
        m_pet->m_isDrawingCard = false;
        m_pet->m_idleCounter = 0;
        m_pet->m_effectWindow = nullptr;
        m_pet->setState(DesktopPet::Idle);
        close();
    }

    void closeEvent(QCloseEvent *) override
    {
        m_closed = true;
        if (m_pet)
            m_pet->m_effectWindow = nullptr;
    }

    void positionNearPet()
    {
        if (m_pet)
        {
            QRect pr = m_pet->geometry();
            const QRect avail = WindowBounds::availableFor(pr, m_pet);
            move(WindowBounds::beside(size(), pr, avail));
        }
    }

    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QRectF r(2.0, 2.0, width() - 4.0, height() - 4.0);
        p.setBrush(QBrush(QColor(0, 0, 0, 255)));
        p.setPen(QPen(PINK, 4));
        p.drawRoundedRect(r, 10, 10);
    }

    DesktopPet *m_pet;
    QString m_cardsDir;
    float m_scale;
    QString m_revealedCardPath;
    bool m_cardRevealed = false;
    QLabel *m_label = nullptr;
    QMovie *m_movie = nullptr;
    QGraphicsOpacityEffect *m_opacity = nullptr;
    int m_totalFrames = 0;
    bool m_closed = false;
    // 与桌宠窗口的宽度比值（创建时记录，之后随桌宠等比联动而非直接跟 m_scale）
    float m_sizeRatio = 1.0f;
};

// ========== DrawingEffectWindow ==========
class DrawingEffectWindow : public QWidget
{
    public:
    DrawingEffectWindow(DesktopPet *pet, const QString &drawingDir, float scale)
        : QWidget(nullptr, Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool), m_pet(pet), m_drawingDir(drawingDir), m_scale(scale)
    {
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_DeleteOnClose);
        m_label = new QLabel(this);
        m_label->setAlignment(Qt::AlignCenter);
        m_opacity = new QGraphicsOpacityEffect(m_label);
        m_label->setGraphicsEffect(m_opacity);
    }

    void startShow()
    {
        int count = m_pet->numberedResourceCount("drawing", "drawing_", ".png");
        int num = QRandomGenerator::global()->bounded(1, qMax(1, count) + 1);
        m_drawPath = m_pet->resolveResourcePath(m_drawingDir + QString("drawing_%1.png").arg(num));
        QPixmap pix(m_drawPath);
        if (pix.isNull())
        {
            close();
            return;
        }
        QSize native = pix.size();
        if (native.width() > 0)
        {
            const int pad = 6;
            const int desiredW = qMin(qMax(20, (int)(native.width() * 1.4 * m_scale)), qMax(20, m_pet->width() - 12));
            const QSize imgSize = WindowBounds::fitAspect(native, desiredW, WindowBounds::imageBox(WindowBounds::availableFor(m_pet->geometry(), m_pet), pad));
            const int sw = imgSize.width(), sh = imgSize.height();
            setFixedSize(sw + pad * 2, sh + pad * 2);
            m_label->setGeometry(pad, pad, sw, sh);
            m_label->setPixmap(pix.scaled(sw, sh, Qt::KeepAspectRatio, Qt::SmoothTransformation));
        }
        positionNearPet();
        show();
        QPropertyAnimation *anim = new QPropertyAnimation(m_opacity, "opacity", this);
        anim->setDuration(500);
        anim->setStartValue(0.0);
        anim->setEndValue(1.0);
        anim->start(QAbstractAnimation::DeleteWhenStopped);
        QTimer::singleShot(3500, this, &DrawingEffectWindow::startFadeOut);
    }

    void updateScaleAndPosition(float scale)
    {
        m_scale = scale;
        if (!m_drawPath.isEmpty())
        {
            QPixmap pix(m_drawPath);
            if (!pix.isNull())
            {
                QSize native = pix.size();
                if (native.width() > 0)
                {
                    const int pad = 6;
                    const int desiredW = qMin(qMax(20, (int)(native.width() * 1.4 * m_scale)), qMax(20, m_pet->width() - 12));
                    const QSize imgSize = WindowBounds::fitAspect(native, desiredW, WindowBounds::imageBox(WindowBounds::availableFor(m_pet->geometry(), m_pet), pad));
                    const int sw = imgSize.width(), sh = imgSize.height();
                    setFixedSize(sw + pad * 2, sh + pad * 2);
                    m_label->setGeometry(pad, pad, sw, sh);
                    m_label->setPixmap(pix.scaled(sw, sh, Qt::KeepAspectRatio, Qt::SmoothTransformation));
                }
            }
        }
        positionNearPet();
    }

    private slots:
    void startFadeOut()
    {
        if (m_closed)
            return;
        QPropertyAnimation *anim = new QPropertyAnimation(m_opacity, "opacity", this);
        anim->setDuration(500);
        anim->setStartValue(1.0);
        anim->setEndValue(0.0);
        connect(anim, &QPropertyAnimation::finished, this, [this]()
                {
            if (m_closed) return;
            m_pet->m_isDrawingCard = false;
            m_pet->m_idleCounter = 0;
            m_pet->m_drawingWindow = nullptr;
            m_pet->setState(DesktopPet::Idle);
            close(); });
        anim->start(QAbstractAnimation::DeleteWhenStopped);
    }

    void closeEvent(QCloseEvent *) override
    {
        m_closed = true;
        if (m_pet)
            m_pet->m_drawingWindow = nullptr;
    }

    private:
    void positionNearPet()
    {
        if (m_pet)
        {
            QRect pr = m_pet->geometry();
            const QRect avail = WindowBounds::availableFor(pr, m_pet);
            move(WindowBounds::beside(size(), pr, avail));
        }
    }

    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QRectF r(2.0, 2.0, width() - 4.0, height() - 4.0);
        p.setBrush(QBrush(QColor(255, 255, 255, 255)));
        p.setPen(QPen(PINK, 4));
        p.drawRoundedRect(r, 10, 10);
    }

    DesktopPet *m_pet;
    QString m_drawingDir;
    QString m_drawPath;
    float m_scale;
    QLabel *m_label = nullptr;
    QGraphicsOpacityEffect *m_opacity = nullptr;
    bool m_closed = false;
};

// ========== TimerWindow ==========
class TimerWindow : public QWidget
{
    public:
    TimerWindow(DesktopPet *pet, float scale)
        : QWidget(nullptr, Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool), m_pet(pet), m_scale(scale)
    {
        setAttribute(Qt::WA_TranslucentBackground);
        m_countdownTimer = new QTimer(this);
        connect(m_countdownTimer, &QTimer::timeout, this, &TimerWindow::updateCountdown);
        initUi();
        updateScaleAndPosition(scale);
    }

    void updateScaleAndPosition(float scale)
    {
        const QRect avail = WindowBounds::availableFor(m_pet->geometry(), m_pet);
        scale = WindowBounds::fitScale(scale, 350.0f, 190.0f, avail);
        m_scale = scale;
        int sw = qMax(250, (int)(350 * scale));
        int sh = qMax(140, (int)(190 * scale));
        if (avail.isValid())
        {
            sw = qMin(sw, qMax(1, avail.width() - 32));
            sh = qMin(sh, qMax(1, avail.height() - 32));
        }
        setFixedSize(sw, sh);
        int pad = 12;
        int mlr = qMax(8, (int)(12 * scale)), mtb = qMax(6, (int)(9 * scale));
        m_mainLayout->setContentsMargins(pad + mlr, pad + mtb, pad + mlr, pad + mtb);
        m_mainLayout->setSpacing(qMax(4, (int)(6 * scale)));
        int fs = qMax(12, (int)(18 * scale));
        m_titleLabel->setStyleSheet(QString("color: #FF8DA1; font-weight: bold; font-size: %1px;").arg(fs));
        m_minUnit->setStyleSheet(QString("color: #FF8DA1; font-weight: bold; font-size: %1px;").arg(fs));
        m_secUnit->setStyleSheet(QString("color: #FF8DA1; font-weight: bold; font-size: %1px;").arg(fs));
        QString inputStyle = QString("QLineEdit{background:#222;color:#FF8DA1;border:1px solid #FF8DA1;border-radius:2px;padding:%1px;font-size:%2px;font-weight:bold;}").arg(qMax(2, (int)(3 * scale))).arg(fs);
        m_minInput->setStyleSheet(inputStyle);
        m_secInput->setStyleSheet(inputStyle);
        m_confirmBtn->setStyleSheet(QString("QPushButton{background:#FF8DA1;color:#111;border-radius:2px;font-weight:bold;font-size:%1px;padding:%2px;}QPushButton:hover{background:#FFA5B5;}").arg(fs).arg(qMax(4, (int)(6 * scale))));
        int bs = qMax(18, (int)(24 * scale));
        m_closeBtn->setFixedSize(bs, bs);
        m_closeBtn->setStyleSheet(QString("QPushButton{background:transparent;color:#FF8DA1;border:1px solid #FF8DA1;border-radius:%1px;font-weight:bold;font-size:%2px;padding:0;}QPushButton:hover{background:#FF8DA1;color:#111;}").arg(bs / 2).arg(qMax(10, (int)(13 * scale))));
        // 状态文字也要随缩放自适应（倒计时 22*scale / 提醒文案 26*scale，下限保证最小缩放可读）
        if (m_statusLabel && !m_statusLabel->isHidden())
        {
            int sfs = m_isFinishedReminding ? qMax(14, (int)(26 * scale)) : qMax(12, (int)(22 * scale));
            m_statusLabel->setStyleSheet(QString("color:#FF8DA1;font-weight:bold;font-size:%1px;").arg(sfs));
        }
        positionNearPet();
    }

    void stopAndCleanup()
    {
        m_isRunning = false;
        m_isFinishedReminding = false;
        m_countdownTimer->stop();
        close();
        m_pet->m_idleCounter = 0;
        m_pet->setState(DesktopPet::Idle);
    }

    private:
    void initUi()
    {
        m_mainLayout = new QVBoxLayout(this);
        QHBoxLayout *topBar = new QHBoxLayout();
        topBar->setContentsMargins(0, 0, 0, 0);
        m_titleLabel = new QLabel(QString::fromUtf8("\u8BBE\u5B9A\u5012\u8BA1\u65F6"), this);
        m_titleLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        m_closeBtn = new QPushButton(QString::fromUtf8("\u2715"), this);
        m_closeBtn->setCursor(Qt::PointingHandCursor);
        connect(m_closeBtn, &QPushButton::clicked, this, &TimerWindow::closeTimer);
        topBar->addWidget(m_titleLabel);
        topBar->addStretch();
        topBar->addWidget(m_closeBtn);

        m_inputWidget = new QWidget(this);
        QHBoxLayout *inputLay = new QHBoxLayout(m_inputWidget);
        inputLay->setContentsMargins(0, 0, 0, 0);
        m_minInput = new QLineEdit(this);
        m_minInput->setPlaceholderText("0");
        m_minInput->setValidator(new QIntValidator(0, 999, this));
        m_minInput->setAlignment(Qt::AlignCenter);
        m_minUnit = new QLabel(QString::fromUtf8("\u5206"), this);
        m_secInput = new QLineEdit(this);
        m_secInput->setPlaceholderText("0");
        m_secInput->setValidator(new QIntValidator(0, 59, this));
        m_secInput->setAlignment(Qt::AlignCenter);
        m_secUnit = new QLabel(QString::fromUtf8("\u79D2"), this);
        m_confirmBtn = new QPushButton(QString::fromUtf8("\u786E\u8BA4"), this);
        m_confirmBtn->setCursor(Qt::PointingHandCursor);
        connect(m_confirmBtn, &QPushButton::clicked, this, &TimerWindow::startCountdown);
        inputLay->addWidget(m_minInput, 2);
        inputLay->addWidget(m_minUnit);
        inputLay->addWidget(m_secInput, 2);
        inputLay->addWidget(m_secUnit);
        inputLay->addWidget(m_confirmBtn, 2);

        m_statusLabel = new QLabel("", this);
        m_statusLabel->setAlignment(Qt::AlignCenter);
        m_statusLabel->setWordWrap(true);
        m_statusLabel->hide();

        m_mainLayout->addLayout(topBar);
        m_mainLayout->addWidget(m_inputWidget);
        m_mainLayout->addWidget(m_statusLabel);
    }

    void startCountdown()
    {
        int mins = m_minInput->text().trimmed().toInt();
        int secs = m_secInput->text().trimmed().toInt();
        int total = mins * 60 + secs;
        if (total <= 0)
            return;
        m_remainingSeconds = total;
        m_isRunning = true;
        m_pet->setState(DesktopPet::Idle);
        m_titleLabel->setText(QString::fromUtf8("\u5012\u8BA1\u65F6\u4E2D"));
        m_inputWidget->hide();
        m_statusLabel->show();
        updateCountdownDisplay();
        m_countdownTimer->start(1000);
    }

    void updateCountdown()
    {
        m_remainingSeconds--;
        if (m_remainingSeconds <= 0)
        {
            m_countdownTimer->stop();
            m_isRunning = false;
            m_isFinishedReminding = true;
            m_pet->setState(DesktopPet::Drag);
            m_pet->playSound("alarm.wav");
            m_titleLabel->setText(QString::fromUtf8("\u63D0\u9192"));
            int fs = qMax(14, (int)(26 * m_scale));
            m_statusLabel->setStyleSheet(QString("color:#FF8DA1;font-weight:bold;font-size:%1px;").arg(fs));
            m_statusLabel->setText(QString::fromUtf8("\u65F6\u95F4\u5230\u4E86\u54E6\uFF0C\u7EF3\u5320")); // 时间到了哦，绳匠
        }
        else
        {
            updateCountdownDisplay();
        }
    }

    void updateCountdownDisplay()
    {
        int mins = m_remainingSeconds / 60;
        int secs = m_remainingSeconds % 60;
        int fs = qMax(12, (int)(22 * m_scale));
        m_statusLabel->setStyleSheet(QString("color:#FF8DA1;font-weight:bold;font-size:%1px;").arg(fs));
        m_statusLabel->setText(QString("%1:%2").arg(mins, 2, 10, QChar('0')).arg(secs, 2, 10, QChar('0')));
    }

    void closeTimer()
    {
        m_isRunning = false;
        m_isFinishedReminding = false;
        m_countdownTimer->stop();
        close();
        m_pet->m_timerWindow = nullptr;
        m_pet->m_idleCounter = 0;
        m_pet->setState(DesktopPet::Idle);
    }

    void positionNearPet()
    {
        if (m_pet)
        {
            QRect pr = m_pet->geometry();
            const QRect avail = WindowBounds::availableFor(pr, m_pet);
            move(WindowBounds::beside(size(), pr, avail));
        }
    }

    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QRectF r(2.0, 2.0, width() - 4.0, height() - 4.0);
        p.setBrush(QBrush(QColor(0, 0, 0, 255)));
        p.setPen(QPen(PINK, 4));
        p.drawRoundedRect(r, 10, 10);
    }

    DesktopPet *m_pet;
    float m_scale;
    int m_remainingSeconds = 0;
    bool m_isRunning = false;
    bool m_isFinishedReminding = false;
    QTimer *m_countdownTimer = nullptr;
    QVBoxLayout *m_mainLayout = nullptr;
    QLabel *m_titleLabel = nullptr;
    QPushButton *m_closeBtn = nullptr;
    QWidget *m_inputWidget = nullptr;
    QLineEdit *m_minInput = nullptr;
    QLabel *m_minUnit = nullptr;
    QLineEdit *m_secInput = nullptr;
    QLabel *m_secUnit = nullptr;
    QPushButton *m_confirmBtn = nullptr;
    QLabel *m_statusLabel = nullptr;
};

// ========== VolumeSliderWindow ==========
class VolumeSliderWindow : public QWidget
{
    public:
    VolumeSliderWindow(DesktopPet *pet, float scale)
        : QWidget(nullptr, Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool), m_pet(pet), m_scale(scale)
    {
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_DeleteOnClose);
        initUi();
        updateScaleAndPosition(scale);
    }

    void updateScaleAndPosition(float scale)
    {
        const QRect avail = WindowBounds::availableFor(m_pet->geometry(), m_pet);
        scale = WindowBounds::fitScale(scale, 70.0f, 180.0f, avail);
        m_scale = scale;
        int sw = qMax(50, (int)(70 * scale));
        int sh = qMax(120, (int)(180 * scale));
        if (avail.isValid())
        {
            sw = qMin(sw, qMax(1, avail.width() - 32));
            sh = qMin(sh, qMax(1, avail.height() - 32));
        }
        setFixedSize(sw, sh);
        int pad = 6;
        int mlr = qMax(4, (int)(6 * scale)), mtb = qMax(4, (int)(6 * scale));
        m_mainLayout->setContentsMargins(pad + mlr, pad + mtb, pad + mlr, pad + mtb);
        m_mainLayout->setSpacing(qMax(4, (int)(6 * scale)));
        int fs = qMax(8, (int)(11 * scale));
        m_volLabel->setStyleSheet(QString("color:#FF8DA1;font-weight:bold;font-size:%1px;").arg(fs));
        int bs = qMax(12, (int)(16 * scale));
        m_closeBtn->setFixedSize(bs, bs);
        m_closeBtn->setStyleSheet(QString("QPushButton{background:transparent;color:#FF8DA1;border:1px solid #FF8DA1;border-radius:%1px;font-weight:bold;font-size:%2px;padding:0;}QPushButton:hover{background:#FF8DA1;color:#111;}").arg(bs / 2).arg(qMax(7, (int)(9 * scale))));
        int swd = qMax(8, (int)(12 * scale)), hd = qMax(16, (int)(24 * scale));
        m_slider->setStyleSheet(QString("QSlider::groove:vertical{background:#222;border:1px solid #FF8DA1;width:%1px;border-radius:%2px;}QSlider::add-page:vertical{background:#FF8DA1;border-radius:%2px;}QSlider::handle:vertical{background:#FF8DA1;border:1px solid #fff;height:%3px;margin-left:-%4px;margin-right:-%4px;border-radius:%5px;}QSlider::handle:vertical:hover{background:#FFA5B5;}").arg(swd).arg(swd / 2).arg(hd).arg(hd / 4).arg(hd / 2));
        positionNearPet();
    }

    private:
    void initUi()
    {
        m_mainLayout = new QVBoxLayout(this);
        QHBoxLayout *topBar = new QHBoxLayout();
        topBar->setContentsMargins(0, 0, 0, 0);
        topBar->addStretch();
        m_closeBtn = new QPushButton(QString::fromUtf8("\u2715"), this);
        m_closeBtn->setCursor(Qt::PointingHandCursor);
        connect(m_closeBtn, &QPushButton::clicked, this, &VolumeSliderWindow::closeVolumeWindow);
        topBar->addWidget(m_closeBtn);
        m_slider = new QSlider(Qt::Vertical, this);
        m_slider->setRange(0, 100);
        m_slider->setValue(m_pet->globalVolume());
        m_slider->setCursor(Qt::PointingHandCursor);
        connect(m_slider, &QSlider::valueChanged, this, &VolumeSliderWindow::onVolumeChanged);
        m_volLabel = new QLabel(QString("%1%").arg(m_pet->globalVolume()), this);
        m_volLabel->setAlignment(Qt::AlignCenter);
        m_mainLayout->addLayout(topBar);
        m_mainLayout->addWidget(m_slider, 1, Qt::AlignCenter);
        m_mainLayout->addWidget(m_volLabel);
    }

    void onVolumeChanged(int value)
    {
        m_volLabel->setText(QString("%1%").arg(value));
        m_pet->setGlobalVolume(value);
    }

    void closeVolumeWindow()
    {
        m_pet->m_volumeWindow = nullptr;
        close();
    }

    void positionNearPet()
    {
        if (m_pet)
        {
            QRect pr = m_pet->geometry();
            const QRect avail = WindowBounds::availableFor(pr, m_pet);
            move(WindowBounds::beside(size(), pr, avail));
        }
    }

    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QRectF r(2.0, 2.0, width() - 4.0, height() - 4.0);
        p.setBrush(QBrush(QColor(0, 0, 0, 255)));
        p.setPen(QPen(PINK, 4));
        p.drawRoundedRect(r, 10, 10);
    }

    DesktopPet *m_pet;
    float m_scale;
    QVBoxLayout *m_mainLayout = nullptr;
    QPushButton *m_closeBtn = nullptr;
    QSlider *m_slider = nullptr;
    QLabel *m_volLabel = nullptr;
};

// ========== AppearanceWindow ==========
class AppearanceWindow : public QWidget
{
    public:
    AppearanceWindow(DesktopPet *pet, float scale, const QRect &trayAnchor = QRect(), bool trayFallback = false)
        : QWidget(nullptr, Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool), m_pet(pet), m_scale(scale),
          m_trayAnchor(trayAnchor), m_trayFallback(trayFallback)
    {
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_DeleteOnClose);
        initUi();
        updateScaleAndPosition(scale);
    }

    bool isTrayFallback() const
    {
        return m_trayFallback;
    }

    void updateScaleAndPosition(float scale)
    {
        QScreen *screen = targetScreen();
        const QRect avail = screen ? screen->availableGeometry() : QRect();
        scale = WindowBounds::fitScale(scale, 340.0f, 290.0f, avail, 16);
        m_scale = scale;
        int sw = qMax(260, (int)(340 * scale));
        int sh = qMax(240, (int)(290 * scale));
        if (screen)
        {
            sw = qMin(sw, qMax(260, avail.width() - 20));
            sh = qMin(sh, qMax(240, avail.height() - 20));
        }
        setFixedSize(sw, sh);
        const int pad = 6;
        const int mlr = qMax(6, (int)(12 * scale)), mtb = qMax(5, (int)(8 * scale));
        m_mainLayout->setContentsMargins(pad + mlr, pad + mtb, pad + mlr, pad + mtb);
        m_mainLayout->setSpacing(qMax(3, (int)(6 * scale)));
        for (QHBoxLayout *row : m_sliderRows)
            row->setSpacing(qMax(6, (int)(10 * scale)));
        for (QLabel *label : m_rowLabels)
            label->setMinimumWidth(qMax(42, (int)(58 * scale)));
        const int fs = qMax(8, (int)(11 * scale));
        const int vfs = qMax(8, (int)(10 * scale));
        const int tfs = qMax(10, (int)(13 * scale));
        m_titleLabel->setStyleSheet(QString("color:#FF8DA1;font-weight:bold;font-size:%1px;background:transparent;").arg(tfs));
        const QString labelStyle = QString("color:#FF8DA1;font-weight:bold;font-size:%1px;background:transparent;").arg(fs);
        for (QLabel *label : {m_opacityLabel, m_globalColorLabel, m_hueLabel, m_saturationLabel, m_brightnessLabel})
            label->setStyleSheet(labelStyle);
        const QString valueStyle = QString("color:#fff;font-weight:bold;font-size:%1px;min-width:%2px;background:transparent;").arg(vfs).arg(qMax(34, (int)(44 * scale)));
        for (QLabel *label : {m_opacityValue, m_hueValue, m_saturationValue, m_brightnessValue})
            label->setStyleSheet(valueStyle);
        const int bs = qMax(12, (int)(16 * scale));
        m_closeBtn->setFixedSize(bs, bs);
        m_closeBtn->setStyleSheet(QString("QPushButton{background:transparent;color:#FF8DA1;border:1px solid #FF8DA1;border-radius:%1px;font-weight:bold;font-size:%2px;padding:0;}QPushButton:hover{background:#FF8DA1;color:#111;}").arg(bs / 2).arg(qMax(7, (int)(9 * scale))));
        m_resetBtn->setFixedHeight(qMax(22, (int)(28 * scale)));
        m_resetBtn->setStyleSheet(QString("QPushButton{background:transparent;color:#FF8DA1;border:1px solid #FF8DA1;border-radius:%1px;font-weight:bold;font-size:%2px;padding:2px %3px;}QPushButton:hover{background:#FF8DA1;color:#111;}").arg(qMax(3, (int)(5 * scale))).arg(vfs).arg(qMax(8, (int)(14 * scale))));
        const QString sliderStyle = "QSlider::groove:horizontal{height:4px;background:#222;border:1px solid #FF8DA1;border-radius:2px;}"
                                    "QSlider::sub-page:horizontal{background:#FF8DA1;border-radius:2px;}"
                                    "QSlider::handle:horizontal{background:#FF8DA1;border:1px solid #fff;width:12px;margin:-5px 0;border-radius:6px;}"
                                    "QSlider::handle:horizontal:hover{background:#FFA5B5;}";
        for (QSlider *slider : {m_opacitySlider, m_hueSlider, m_saturationSlider, m_brightnessSlider})
            slider->setStyleSheet(sliderStyle);
        m_petColorCheck->setStyleSheet(QString("QCheckBox{color:#FF8DA1;font-weight:bold;font-size:%1px;background:transparent;}").arg(fs));
        positionForMode();
    }

    // 托盘/其他入口修改透明度时同步本窗滑块与数值，避免两边状态不一致。
    // 用 QSignalBlocker 防止 setValue 触发 valueChanged 回写 m_pet。
    void syncOpacity(int percent)
    {
        if (m_opacitySlider)
        {
            const QSignalBlocker blocker(m_opacitySlider);
            m_opacitySlider->setValue(qBound(20, percent, 100));
        }
        updateValueLabels();
    }

    private:
    void initUi()
    {
        m_mainLayout = new QVBoxLayout(this);
        QHBoxLayout *topBar = new QHBoxLayout();
        topBar->setContentsMargins(0, 0, 0, 0);
        m_titleLabel = new QLabel(QString::fromUtf8("\u5916\u89C2\u8C03\u8282"), this);
        m_closeBtn = new QPushButton(QString::fromUtf8("\u2715"), this);
        connect(m_closeBtn, &QPushButton::clicked, this, &AppearanceWindow::closeAppearanceWindow);
        topBar->addWidget(m_titleLabel);
        topBar->addStretch();
        topBar->addWidget(m_closeBtn);
        m_mainLayout->addLayout(topBar);

        m_opacityLabel = new QLabel(QString::fromUtf8("\u900F\u660E\u5EA6"), this);
        m_opacitySlider = new QSlider(Qt::Horizontal, this);
        m_opacitySlider->setRange(20, 100);
        m_opacitySlider->setValue(m_pet->petOpacity());
        m_opacityValue = new QLabel(this);
        m_opacityValue->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        m_mainLayout->addLayout(makeSliderRow(m_opacityLabel, m_opacitySlider, m_opacityValue));

        m_globalColorLabel = new QLabel(QString::fromUtf8("\u5168\u5C40\u989C\u8272"), this);
        m_mainLayout->addWidget(m_globalColorLabel);

        m_hueLabel = new QLabel(QString::fromUtf8("\u8272\u76F8"), this);
        m_hueSlider = new QSlider(Qt::Horizontal, this);
        m_hueSlider->setRange(-180, 180);
        m_hueSlider->setValue(m_pet->colorHue());
        m_hueValue = new QLabel(this);
        m_hueValue->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        m_mainLayout->addLayout(makeSliderRow(m_hueLabel, m_hueSlider, m_hueValue));

        m_saturationLabel = new QLabel(QString::fromUtf8("\u9971\u548C\u5EA6"), this);
        m_saturationSlider = new QSlider(Qt::Horizontal, this);
        m_saturationSlider->setRange(0, 200);
        m_saturationSlider->setValue(m_pet->colorSaturation());
        m_saturationValue = new QLabel(this);
        m_saturationValue->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        m_mainLayout->addLayout(makeSliderRow(m_saturationLabel, m_saturationSlider, m_saturationValue));

        m_brightnessLabel = new QLabel(QString::fromUtf8("\u4EAE\u5EA6"), this);
        m_brightnessSlider = new QSlider(Qt::Horizontal, this);
        m_brightnessSlider->setRange(50, 150);
        m_brightnessSlider->setValue(m_pet->colorBrightness());
        m_brightnessValue = new QLabel(this);
        m_brightnessValue->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        m_mainLayout->addLayout(makeSliderRow(m_brightnessLabel, m_brightnessSlider, m_brightnessValue));

        m_petColorCheck = new QCheckBox(QString::fromUtf8("\u989C\u8272\u8C03\u8282\u5305\u542B\u684C\u5BA0"), this);
        m_petColorCheck->setCursor(Qt::PointingHandCursor);
        m_petColorCheck->setChecked(m_pet->colorAffectsPet());
        m_mainLayout->addWidget(m_petColorCheck);

        m_resetBtn = new QPushButton(QString::fromUtf8("\u6062\u590D\u9ED8\u8BA4"), this);
        m_resetBtn->setCursor(Qt::PointingHandCursor);
        m_mainLayout->addWidget(m_resetBtn, 0, Qt::AlignRight);

        for (QSlider *slider : {m_opacitySlider, m_hueSlider, m_saturationSlider, m_brightnessSlider})
            slider->setCursor(Qt::PointingHandCursor);
        m_saveTimer = new QTimer(this);
        m_saveTimer->setSingleShot(true);
        m_saveTimer->setInterval(300);
        connect(m_saveTimer, &QTimer::timeout, this, [this]()
                { m_pet->saveSettings(); });
        connect(m_opacitySlider, &QSlider::valueChanged, this, [this](int value)
                {
            m_pet->setPetOpacity(value);
            updateValueLabels();
            m_saveTimer->start(); });
        auto colorChanged = [this](int)
        {
            m_pet->setGlobalColor(m_hueSlider->value(), m_saturationSlider->value(), m_brightnessSlider->value());
            updateValueLabels();
            m_saveTimer->start();
        };
        connect(m_hueSlider, &QSlider::valueChanged, this, colorChanged);
        connect(m_saturationSlider, &QSlider::valueChanged, this, colorChanged);
        connect(m_brightnessSlider, &QSlider::valueChanged, this, colorChanged);
        connect(m_petColorCheck, &QCheckBox::toggled, this, [this](bool on)
                {
            m_pet->setColorAffectsPet(on);
            m_saveTimer->start(); });
        connect(m_resetBtn, &QPushButton::clicked, this, [this]()
                {
            m_opacitySlider->setValue(100);
            m_hueSlider->setValue(0);
            m_saturationSlider->setValue(100);
            m_brightnessSlider->setValue(100);
            m_petColorCheck->setChecked(false);
            m_pet->setPetOpacity(100);
            m_pet->setColorAffectsPet(false);
            m_pet->setGlobalColor(0, 100, 100);
            updateValueLabels();
            m_saveTimer->start(); });
        updateValueLabels();
    }

    QHBoxLayout *makeSliderRow(QLabel *label, QSlider *slider, QLabel *valueLabel)
    {
        QHBoxLayout *row = new QHBoxLayout();
        row->setSpacing(qMax(6, (int)(10 * m_scale)));
        label->setMinimumWidth(qMax(42, (int)(58 * m_scale)));
        m_sliderRows << row;
        m_rowLabels << label;
        row->addWidget(label);
        row->addWidget(slider, 1);
        row->addWidget(valueLabel);
        return row;
    }

    void updateValueLabels()
    {
        m_opacityValue->setText(QString("%1%").arg(m_pet->petOpacity()));
        const int hue = m_pet->colorHue();
        m_hueValue->setText(QString("%1%2").arg(hue > 0 ? "+" : "").arg(hue) + QString::fromUtf8("\u00B0"));
        m_saturationValue->setText(QString("%1%").arg(m_pet->colorSaturation()));
        m_brightnessValue->setText(QString("%1%").arg(m_pet->colorBrightness()));
    }

    void closeAppearanceWindow()
    {
        m_pet->m_appearanceWindow = nullptr;
        close();
    }

    void closeEvent(QCloseEvent *event) override
    {
        if (m_saveTimer)
            m_saveTimer->stop();
        if (!m_pet->m_closing)
            m_pet->saveSettings();
        QWidget::closeEvent(event);
    }

    void positionForMode()
    {
        if (m_trayFallback && m_trayAnchor.isValid())
            positionNearAnchor();
        else
            positionNearPet();
    }

    // 托盘兜底窗口优先使用托盘菜单所在屏幕；菜单找不到屏幕时回退桌宠屏/主屏。
    QScreen *targetScreen() const
    {
        if (m_trayFallback && m_trayAnchor.isValid())
        {
            if (QScreen *sc = QGuiApplication::screenAt(m_trayAnchor.center()))
                return sc;
        }
        if (m_pet)
        {
            if (QScreen *sc = QGuiApplication::screenAt(m_pet->geometry().center()))
                return sc;
            if (QScreen *sc = m_pet->screen())
                return sc;
        }
        return QGuiApplication::primaryScreen();
    }

    // 托盘兜底入口：贴靠托盘菜单（不可用时为光标点），优先放菜单左侧，
    // 放不下则依次试右侧、上方、下方，最后钳位到锚点所在屏幕的可用区。
    void positionNearAnchor()
    {
        QScreen *sc = targetScreen();
        const int gap = 8;
        const int w = width(), h = height();
        int x = m_trayAnchor.left() - w - gap;
        int y = m_trayAnchor.top() + (m_trayAnchor.height() - h) / 2;
        if (sc)
        {
            const QRect avail = sc->availableGeometry();
            const int rightEdge = avail.x() + avail.width();
            const int bottomEdge = avail.y() + avail.height();
            if (x < avail.x())
            {
                x = m_trayAnchor.x() + m_trayAnchor.width() + gap;
                if (x + w > rightEdge)
                {
                    x = m_trayAnchor.center().x() - w / 2;
                    y = m_trayAnchor.y() - h - gap;
                    if (y < avail.y())
                        y = m_trayAnchor.y() + m_trayAnchor.height() + gap;
                }
            }
            x = qBound(avail.x(), x, qMax(avail.x(), rightEdge - w));
            y = qBound(avail.y(), y, qMax(avail.y(), bottomEdge - h));
        }
        move(x, y);
    }

    void positionNearPet()
    {
        if (!m_pet)
            return;
        const QRect pr = m_pet->geometry();
        int px = pr.x() + pr.width() + 10;
        int py = pr.y() + (pr.height() - height()) / 2;
        QScreen *sc = QGuiApplication::screenAt(pr.center());
        if (!sc)
            sc = m_pet->screen();
        if (sc)
        {
            const QRect avail = sc->availableGeometry();
            const int rightEdge = avail.x() + avail.width();
            const int bottomEdge = avail.y() + avail.height();
            if (px + width() > rightEdge)
                px = pr.x() - width() - 10;
            px = qBound(avail.x(), px, qMax(avail.x(), rightEdge - width()));
            py = qBound(avail.y(), py, qMax(avail.y(), bottomEdge - height()));
        }
        move(px, py);
    }

    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QRectF r(2.0, 2.0, width() - 4.0, height() - 4.0);
        p.setBrush(QBrush(QColor(0, 0, 0, 255)));
        p.setPen(QPen(PINK, 4));
        p.drawRoundedRect(r, 10, 10);
    }

    DesktopPet *m_pet;
    float m_scale;
    QRect m_trayAnchor;
    bool m_trayFallback = false;
    QVBoxLayout *m_mainLayout = nullptr;
    QList<QHBoxLayout *> m_sliderRows;
    QList<QLabel *> m_rowLabels;
    QLabel *m_titleLabel = nullptr;
    QPushButton *m_closeBtn = nullptr;
    QPushButton *m_resetBtn = nullptr;
    QLabel *m_opacityLabel = nullptr;
    QLabel *m_globalColorLabel = nullptr;
    QLabel *m_hueLabel = nullptr;
    QLabel *m_saturationLabel = nullptr;
    QLabel *m_brightnessLabel = nullptr;
    QLabel *m_opacityValue = nullptr;
    QLabel *m_hueValue = nullptr;
    QLabel *m_saturationValue = nullptr;
    QLabel *m_brightnessValue = nullptr;
    QSlider *m_opacitySlider = nullptr;
    QSlider *m_hueSlider = nullptr;
    QSlider *m_saturationSlider = nullptr;
    QSlider *m_brightnessSlider = nullptr;
    QCheckBox *m_petColorCheck = nullptr;
    QTimer *m_saveTimer = nullptr;
};

// ========== AuthorWindow ==========
class AuthorWindow : public QWidget
{
    public:
    AuthorWindow(DesktopPet *pet, float scale)
        : QWidget(nullptr, Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool), m_pet(pet), m_scale(scale)
    {
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_DeleteOnClose);
        m_mainLayout = new QVBoxLayout(this);
        QHBoxLayout *topBar = new QHBoxLayout();
        topBar->setContentsMargins(0, 0, 0, 0);
        topBar->addStretch();
        m_closeBtn = new QPushButton(QString::fromUtf8("\u2715"), this);
        m_closeBtn->setCursor(Qt::PointingHandCursor);
        connect(m_closeBtn, &QPushButton::clicked, this, &AuthorWindow::closeAuthorWindow);
        topBar->addWidget(m_closeBtn);
        m_imgLabel = new QLabel(this);
        m_imgLabel->setAlignment(Qt::AlignCenter);
        m_textLabel = new QLabel(QString::fromUtf8("\u684C\u5BA0\u8BBE\u8BA1\u4F5C\u8005\uFF1Ab\u7AD9\u8BC9\u8BF4\u65B0\u8BED\uFF0C\u6B64\u684C\u5BA0\u4E3A\u514D\u8D39\u684C\u5BA0\n\u5982\u679C\u559C\u6B22\u8FD9\u4E2A\u684C\u5BA0\u7684\u8BDD\u8BB0\u5F97\u7ED9up\u70B9\u70B9\u5173\u6CE8\u54E6\n\u7531b\u7AD9\u661F\u5149-k\u4F7F\u7528AI\u5DE5\u5177\u79FB\u690D\u5E76\u4F18\u5316"), this);
        m_textLabel->setAlignment(Qt::AlignCenter);
        m_textLabel->setWordWrap(true);
        m_mainLayout->addLayout(topBar);
        m_mainLayout->addWidget(m_imgLabel, 1);
        m_mainLayout->addWidget(m_textLabel);

        QString authorPath = m_pet->resolveResourcePath(":/drawing/author.png");
        m_authorPix = QPixmap(authorPath);
        updateScaleAndPosition(scale);
    }

    void updateScaleAndPosition(float scale)
    {
        const QRect avail = WindowBounds::availableFor(m_pet->geometry(), m_pet);
        scale = WindowBounds::fitScale(scale, 280.0f, 200.0f, avail);
        m_scale = scale;
        int sw = qMax(200, (int)(280 * scale));
        int sh = qMax(150, (int)(200 * scale));
        if (avail.isValid())
        {
            sw = qMin(sw, qMax(1, avail.width() - 32));
            sh = qMin(sh, qMax(1, avail.height() - 32));
        }
        setFixedSize(sw, sh);
        int pad = 6;
        int mlr = qMax(8, (int)(12 * scale)), mtb = qMax(6, (int)(9 * scale));
        m_mainLayout->setContentsMargins(pad + mlr, pad + mtb, pad + mlr, pad + mtb);
        m_mainLayout->setSpacing(qMax(4, (int)(6 * scale)));
        int bs = qMax(12, (int)(16 * scale));
        m_closeBtn->setFixedSize(bs, bs);
        m_closeBtn->setStyleSheet(QString("QPushButton{background:transparent;color:#FF8DA1;border:1px solid #FF8DA1;border-radius:%1px;font-weight:bold;font-size:%2px;padding:0;}QPushButton:hover{background:#FF8DA1;color:#fff;}").arg(bs / 2).arg(qMax(7, (int)(9 * scale))));
        if (!m_authorPix.isNull())
        {
            int iw = qMax(50, (int)(sw * 0.75));
            int ih = qMax(50, (int)(sh * 0.45));
            m_imgLabel->setPixmap(m_authorPix.scaled(iw, ih, Qt::KeepAspectRatio, Qt::SmoothTransformation));
        }
        int fs = qMax(8, (int)(11 * scale));
        m_textLabel->setStyleSheet(QString("color:#FF8DA1;font-weight:bold;font-size:%1px;").arg(fs));
        positionNearPet();
    }

    // Reload author.png — the override may have changed via the file manager
    void reloadAuthorPix()
    {
        m_authorPix = QPixmap(m_pet->resolveResourcePath(":/drawing/author.png"));
        if (m_authorPix.isNull())
        {
            m_imgLabel->clear();
            return;
        }
        updateScaleAndPosition(m_scale);
    }

    private:
    void closeAuthorWindow()
    {
        m_pet->m_authorWindow = nullptr;
        close();
    }

    void positionNearPet()
    {
        if (m_pet)
        {
            QRect pr = m_pet->geometry();
            const QRect avail = WindowBounds::availableFor(pr, m_pet);
            move(WindowBounds::beside(size(), pr, avail));
        }
    }

    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QRectF r(2.0, 2.0, width() - 4.0, height() - 4.0);
        p.setBrush(QBrush(QColor(255, 255, 255, 255)));
        p.setPen(QPen(PINK, 4));
        p.drawRoundedRect(r, 10, 10);
    }

    DesktopPet *m_pet;
    float m_scale;
    QVBoxLayout *m_mainLayout = nullptr;
    QPushButton *m_closeBtn = nullptr;
    QLabel *m_imgLabel = nullptr;
    QLabel *m_textLabel = nullptr;
    QPixmap m_authorPix;
};

// ========== DesktopPet ==========

DesktopPet::DesktopPet(QWidget *parent) : QLabel(parent)
{
#ifdef Q_OS_MACOS
    // Qt::Tool on macOS causes transparent frameless windows to disappear when
    // mouse transparency is enabled. Qt::Dialog avoids this issue.
    setWindowFlags(Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Dialog);
#else
    setWindowFlags(Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool);
#endif
    setAttribute(Qt::WA_TranslucentBackground);

    m_audioDir = QApplication::applicationDirPath() + "/../audio/";
    m_cardsDir = ":/cards/";
    m_drawingDir = ":/drawing/";
    m_resourceDir = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/RemiliaPet/resources/";

    m_fontFamily = QSettings().value("fontFamily").toString();
    m_fontSize = QSettings().value("fontSize", -1).toInt();
    m_fontBold = QSettings().value("fontBold", true).toBool();
    auto readAppearanceInt = [](const char *key, int fallback)
    {
        bool ok = false;
        const int value = QSettings().value(QString::fromLatin1(key), fallback).toInt(&ok);
        return ok ? value : fallback;
    };
    m_petOpacity = qBound(20, readAppearanceInt("appearance/opacity", 100), 100);
    m_colorHue = qBound(-180, readAppearanceInt("appearance/hue", 0), 180);
    m_colorSaturation = qBound(0, readAppearanceInt("appearance/saturation", 100), 200);
    m_colorBrightness = qBound(50, readAppearanceInt("appearance/brightness", 100), 150);
    m_colorAffectsPet = QSettings().value("appearance/colorPet", false).toBool();
    qApp->installEventFilter(this);
    m_systemDefaultFont = QApplication::font();
    applyFontPreference();

    // Overrides must load before native sizes/sounds/initial state so they apply at startup
    loadOverrides();
    startResourceWatcher();

    preloadNativeSizes();
    setMinimumSize(100, 72);

    preloadSounds();

    m_idleTimer = new QTimer(this);
    connect(m_idleTimer, &QTimer::timeout, this, &DesktopPet::checkIdle);
    m_idleTimer->start(1000);

    m_autoSaveTimer = new QTimer(this);
    m_autoSaveTimer->setInterval(30000);
    connect(m_autoSaveTimer, &QTimer::timeout, this, &DesktopPet::saveSettings);
    m_autoSaveTimer->start();

    // 滚轮缩放防抖保存：快速滚动时每个事件 sync QSettings 会在非 Windows 平台卡死 UI
    m_scaleSaveTimer = new QTimer(this);
    m_scaleSaveTimer->setSingleShot(true);
    m_scaleSaveTimer->setInterval(500);
    connect(m_scaleSaveTimer, &QTimer::timeout, this, &DesktopPet::saveSettings);

    m_musicPauseTimer = new QTimer(this);
    m_musicPauseTimer->setSingleShot(true);
    m_musicPauseTimer->setTimerType(Qt::PreciseTimer);
    m_musicPauseTimer->setInterval(kMusicPauseHideMs);
    connect(m_musicPauseTimer, &QTimer::timeout, this, [this]()
            {
        m_musicPauseExpired = true;
        if (m_musicWindow)
            m_musicWindow->hide(); });

    setState(Idle);

    connect(qApp, &QApplication::aboutToQuit, this, &DesktopPet::saveSettings);

    refreshAutoStartState();
    setupTrayIcon();
    s_keyPet = this;

    playSound("start.wav");
    applyGlobalOpacity();
    applyGlobalColor();
    show();

    startScreenTracking();
    loadSettings();
}

DesktopPet::~DesktopPet()
{
    m_closing = true;
    if (qApp)
        qApp->removeEventFilter(this);
    if (m_appearanceWindow)
    {
        m_appearanceWindow->close();
        m_appearanceWindow = nullptr;
    }
    if (m_movie)
    {
        disconnect(m_movie, &QMovie::frameChanged, this, &DesktopPet::manualPaintFrame);
        m_movie->stop();
    }
#ifdef Q_OS_WIN
    // 实验性功能后端清理：线程 join 与设备释放必须在进程退出前完成
    shutdownGamepad();
    stopMediaInfo();
#endif
}

void DesktopPet::preloadNativeSizes()
{
    QStringList files = {
        resolveResourcePath(":/gif/idle.gif"),
        resolveResourcePath(":/gif/click.gif"),
        resolveResourcePath(":/gif/drag.gif"),
        resolveResourcePath(":/gif/sleep.gif"),
        resolveResourcePath(":/gif/draw.gif"),
        resolveResourcePath(":/gif/result.gif")};
    State stateEnums[] = {Idle, Click, Drag, Sleep, Result, Result};
    int maxW = 0, maxH = 0, maxArea = 0;
    for (int i = 0; i < 6; i++)
    {
        QMovie temp(files[i]);
        temp.jumpToFrame(0);
        QSize sz = temp.frameRect().size();
        if (sz.isValid() && sz.width() > 0)
        {
            m_nativeSizes[stateEnums[i]] = sz;
            int area = sz.width() * sz.height();
            if (area > maxArea)
            {
                maxArea = area;
                maxW = sz.width();
                maxH = sz.height();
            }
        }
    }
    m_maxNativeSize = QSize(maxW, maxH);
    if (maxW <= 0)
        m_maxNativeSize = QSize(300, 300);
}

void DesktopPet::setState(State state)
{
    if (m_state == state && m_movie && m_movie->state() == QMovie::Running)
        return;

    QString gifPath;
    switch (state)
    {
    case Idle:
        gifPath = resolveResourcePath(":/gif/idle.gif");
        break;
    case Click:
        gifPath = resolveResourcePath(":/gif/click.gif");
        break;
    case Drag:
        gifPath = resolveResourcePath(":/gif/drag.gif");
        break;
    case Sleep:
        gifPath = resolveResourcePath(":/gif/sleep.gif");
        break;
    case Result:
        gifPath = resolveResourcePath(":/gif/result.gif");
        break;
    }

    if (m_movie)
    {
        disconnect(m_movie, &QMovie::frameChanged, this, &DesktopPet::manualPaintFrame);
        m_movie->stop();
        delete m_movie;
        m_movie = nullptr;
    }

    QSize orig = m_nativeSizes.value(state, m_maxNativeSize);
    // Window and painted content always share the SAME clamped size, so the
    // content fills the window at any scale (never drifts apart from it).
    int cw = qMax(100, qMax(20, (int)(orig.width() * m_scale)));
    int ch = qMax(72, qMax(20, (int)(orig.height() * m_scale)));
    if (width() != cw || height() != ch)
    {
        int oldRight = x() + width();
        setFixedSize(cw, ch);
        move(oldRight - cw, y());
        // Pet window size changed: open side windows must follow (re-scale + stick)
        updateSideWindowPositions();
    }
    if (orig.isValid() && orig.width() > 0)
        m_currentTargetSize = QSize(cw, ch);

    m_movie = new QMovie(gifPath, QByteArray(), this);
    m_state = state;
    connect(m_movie, &QMovie::frameChanged, this, &DesktopPet::manualPaintFrame);
    m_movie->start();
}

void DesktopPet::manualPaintFrame(int)
{
    if (!m_movie || m_currentTargetSize.isEmpty())
        return;
    int cw = width(), ch = height();
    if (cw <= 0 || ch <= 0)
        return;
    QPixmap curr = m_movie->currentPixmap();
    if (curr.isNull())
        return;
    QPixmap scaled = curr.scaled(m_currentTargetSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QPixmap canvas(cw, ch);
    canvas.fill(Qt::transparent);
    QPainter p(&canvas);
    p.setRenderHint(QPainter::Antialiasing);
    const bool adjustColor = m_colorAffectsPet && (m_colorHue != 0 || m_colorSaturation != 100 || m_colorBrightness != 100);
    if (adjustColor)
    {
        QImage img = scaled.toImage().convertToFormat(QImage::Format_ARGB32);
        applyColorAdjustment(img, m_colorHue, m_colorSaturation, m_colorBrightness);
        p.drawImage(cw - scaled.width(), ch - scaled.height(), img);
    }
    else
    {
        p.drawPixmap(cw - scaled.width(), ch - scaled.height(), scaled);
    }
    p.end();
    setPixmap(canvas);
}

void DesktopPet::setPetOpacity(int percent)
{
    const int value = qBound(20, percent, 100);
    m_petOpacity = value;
    // 无条件重新套用：同值点击也刷新（托盘可勾选动作点击会先自行翻转勾选状态）
    applyGlobalOpacity();
    if (auto *w = dynamic_cast<AppearanceWindow *>(m_appearanceWindow.data()))
        w->syncOpacity(value);
    // 同一数值也重新同步勾选状态：托盘可勾选动作点击后会先自行翻转
    syncTrayOpacityActions();
}

void DesktopPet::applyWindowOpacity(QWidget *window) const
{
    if (!window)
        return;
    // 从托盘菜单打开的外观调节窗承担低透明度兜底：该次打开期间恒为不透明，
    // 避免全局透明度过低时找不到调节入口；右键入口仍按全局透明度显示。
    if (auto *aw = dynamic_cast<AppearanceWindow *>(window))
    {
        if (aw->isTrayFallback())
        {
            window->setWindowOpacity(1.0);
            return;
        }
    }
    window->setWindowOpacity(m_petOpacity / 100.0);
}

// 全局透明度：所有顶层功能窗口统一 setWindowOpacity（含子控件/文字/边框）。
// QMenu / QDialog / 弹层（托盘/右键菜单、文件/内嵌文件浏览器/消息框、tooltip）保持不透明，
// 既保证低透明度下仍可操作，也让托盘菜单成为可靠的调节兜底。
void DesktopPet::applyGlobalOpacity()
{
    for (QWidget *w : QApplication::topLevelWidgets())
    {
        if (!w || !w->isWindow())
            continue;
        const Qt::WindowType type = w->windowType();
        if (qobject_cast<QMenu *>(w) || qobject_cast<QDialog *>(w) || type == Qt::Popup || type == Qt::ToolTip)
            continue;
        applyWindowOpacity(w);
    }
}

bool DesktopPet::eventFilter(QObject *watched, QEvent *event)
{
    if (event && event->type() == QEvent::Show)
    {
        if (QWidget *w = qobject_cast<QWidget *>(watched))
        {
            const Qt::WindowType type = w->windowType();
            if (w->isWindow() && !qobject_cast<QMenu *>(w) && !qobject_cast<QDialog *>(w) && type != Qt::Popup && type != Qt::ToolTip)
            {
                applyWindowOpacity(w);
                applyColorToWindow(w);
            }
        }
    }
    return QLabel::eventFilter(watched, event);
}

void DesktopPet::syncTrayOpacityActions()
{
    if (!m_trayOpacityMenu)
        return;
    m_trayOpacityMenu->setTitle(QString::fromUtf8("\u900F\u660E\u5EA6") + QString(" (%1%)").arg(m_petOpacity));
    for (QAction *action : m_trayOpacityMenu->actions())
    {
        bool ok = false;
        const int value = action->data().toInt(&ok);
        if (ok)
            action->setChecked(value == m_petOpacity);
    }
}

void DesktopPet::setGlobalColor(int hue, int saturation, int brightness)
{
    m_colorHue = qBound(-180, hue, 180);
    m_colorSaturation = qBound(0, saturation, 200);
    m_colorBrightness = qBound(50, brightness, 150);
    applyGlobalColor();
    if (m_movie)
        manualPaintFrame(m_movie->currentFrameNumber());
}

void DesktopPet::setColorAffectsPet(bool on)
{
    if (m_colorAffectsPet == on)
        return;
    m_colorAffectsPet = on;
    if (m_movie)
        manualPaintFrame(m_movie->currentFrameNumber());
}

// 全局颜色默认作用于全部功能侧窗（整窗颜色矩阵效果），不包含桌宠；
// 桌宠仅在「颜色调节包含桌宠」开启时由 manualPaintFrame 调色。
void DesktopPet::applyColorToWindow(QWidget *window)
{
    if (!window || !window->isWindow() || window == this)
        return;
    const Qt::WindowType type = window->windowType();
    if (qobject_cast<QMenu *>(window) || qobject_cast<QDialog *>(window) || type == Qt::Popup || type == Qt::ToolTip)
        return;
    const bool identity = (m_colorHue == 0 && m_colorSaturation == 100 && m_colorBrightness == 100);
    if (auto *effect = dynamic_cast<ColorMatrixEffect *>(window->graphicsEffect()))
    {
        if (identity)
            window->setGraphicsEffect(nullptr);
        else
            effect->setColor(m_colorHue, m_colorSaturation, m_colorBrightness);
        return;
    }
    if (identity || window->graphicsEffect())
        return; // 恒等变换不挂效果；不覆盖其他顶层效果
    window->setGraphicsEffect(new ColorMatrixEffect(m_colorHue, m_colorSaturation, m_colorBrightness));
}

void DesktopPet::applyGlobalColor()
{
    for (QWidget *w : QApplication::topLevelWidgets())
        applyColorToWindow(w);
}

void DesktopPet::applyScale()
{
    QSize orig = m_nativeSizes.value(m_state, m_maxNativeSize);
    if (!orig.isValid() || orig.width() <= 0)
        return;
    int oldRight = x() + width();
    // Window and content share ONE clamped size. Using m_maxNativeSize here
    // (old behavior) makes reset/startup size the window by the biggest GIF
    // while the content stays state-sized — the next wheel zoom then jumps the
    // window in the opposite direction of the zoom.
    int cw = qMax(100, qMax(20, (int)(orig.width() * m_scale)));
    int ch = qMax(72, qMax(20, (int)(orig.height() * m_scale)));
    setFixedSize(cw, ch);
    move(oldRight - cw, y());
    m_currentTargetSize = QSize(cw, ch);
    if (m_movie)
        manualPaintFrame(m_movie->currentFrameNumber());
    updateSideWindowPositions();
}
void DesktopPet::applyScaleGeometry()
{
    if (!m_maxNativeSize.isValid())
        return;
    int cx = x() + width() / 2;
    int cy = y() + height() / 2;
    QSize orig = m_nativeSizes.value(m_state, m_maxNativeSize);
    int cw = qMax(60, (int)(orig.width() * m_scale));
    int ch = qMax(60, (int)(cw * orig.height() / orig.width()));
    cw = qMax(100, cw);
    ch = qMax(72, ch);
    setFixedSize(cw, ch);
    move(cx - cw / 2, cy - ch / 2);
    if (orig.isValid() && orig.width() > 0)
    {
        m_currentTargetSize = QSize(cw, ch);
    }
}

void DesktopPet::applyScaleRender()
{
    if (m_movie)
        manualPaintFrame(m_movie->currentFrameNumber());
    updateSideWindowPositions();
}

void DesktopPet::resetScale()
{
    playSound("reset.wav");
    setScalePercent(100);
}

void DesktopPet::setScalePercent(int percent)
{
    m_scale = qBound(m_minScale, percent / 100.0f, m_maxScale);
    applyScale();
    saveSettings();
}

void DesktopPet::updateSideWindowPositions()
{
    if (auto *w = dynamic_cast<DrawEffectWindow *>(m_effectWindow.data()))
        if (w->isVisible())
            w->updateScaleAndPosition(m_scale);
    if (auto *w = dynamic_cast<TimerWindow *>(m_timerWindow.data()))
        if (w->isVisible())
            w->updateScaleAndPosition(m_scale);
    if (auto *w = dynamic_cast<DrawingEffectWindow *>(m_drawingWindow.data()))
        if (w->isVisible())
            w->updateScaleAndPosition(m_scale);
    if (auto *w = dynamic_cast<VolumeSliderWindow *>(m_volumeWindow.data()))
        if (w->isVisible())
            w->updateScaleAndPosition(m_scale);
    if (auto *w = dynamic_cast<AppearanceWindow *>(m_appearanceWindow.data()))
        if (w->isVisible())
            w->updateScaleAndPosition(m_scale);
    if (auto *w = dynamic_cast<AuthorWindow *>(m_authorWindow.data()))
        if (w->isVisible())
            w->updateScaleAndPosition(m_scale);
    if (auto *w = dynamic_cast<ResourceWindow *>(m_resourceWindow.data()))
        if (w->isVisible())
            w->updateScaleAndPosition(m_scale);
    if (auto *w = dynamic_cast<KeyDisplayWindow *>(m_keyWindow.data()))
        if (w->isVisible())
            w->updateScaleAndPosition(m_scale);
    if (auto *w = dynamic_cast<GamepadWindow *>(m_gamepadWindow.data()))
        if (w->isVisible())
            w->updateScaleAndPosition(m_scale);
    if (auto *w = dynamic_cast<GamepadKeyWindow *>(m_gamepadKeyWindow.data()))
        if (w->isVisible())
            w->updateScaleAndPosition(m_scale);
    if (auto *w = dynamic_cast<MusicWindow *>(m_musicWindow.data()))
        if (w->isVisible())
            w->updateScaleAndPosition(m_scale);
}

// Unified entry to re-apply overrides after files changed in the in-app file manager:
// re-scan overrides, refresh native sizes, re-source audio, recreate the current GIF,
// adapt open side windows, and sync ResourceWindow/AuthorWindow contents.
// Defined here (not near refreshOverrides) so AuthorWindow is a complete type.
void DesktopPet::applyResourceChanges()
{
    refreshOverrides();
    preloadNativeSizes();
    reloadSounds();
    // Force recreate: destroy current movie so setState always reloads
    if (m_movie)
    {
        disconnect(m_movie, &QMovie::frameChanged, this, &DesktopPet::manualPaintFrame);
        m_movie->stop();
        delete m_movie;
        m_movie = nullptr;
    }
    setState(m_state);           // pet window adapts to the new GIF native size
    updateSideWindowPositions(); // open side windows re-scale and stick to the pet
    if (auto *rw = dynamic_cast<ResourceWindow *>(m_resourceWindow.data()))
        rw->refreshAllRows();
    if (auto *aw = dynamic_cast<AuthorWindow *>(m_authorWindow.data()))
        aw->reloadAuthorPix();
    syncResourceWatcher(); // watched override files may have changed
}

// ---------- Idle ----------

void DesktopPet::checkIdle()
{
    bool anyWindowOpen = m_isDrawingCard || (m_timerWindow && m_timerWindow->isVisible()) || (m_volumeWindow && m_volumeWindow->isVisible()) || (m_appearanceWindow && m_appearanceWindow->isVisible()) || (m_authorWindow && m_authorWindow->isVisible()) || (m_resourceWindow && m_resourceWindow->isVisible()) || (m_effectWindow && m_effectWindow->isVisible()) || (m_drawingWindow && m_drawingWindow->isVisible());
    if (!m_dragging && !anyWindowOpen)
    {
        m_idleCounter++;
        if (m_idleCounter >= 4)
            setState(Sleep);
    }
}

// ---------- Mouse Events ----------

void DesktopPet::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton)
    {
        m_dragging = true;
        m_idleCounter = 0;
        m_dragStart = event->globalPosition().toPoint();
        if (!m_isDrawingCard)
        {
            bool timerActive = m_timerWindow && m_timerWindow->isVisible();
            if (!timerActive)
                setState(Drag);
        }
    }
}

void DesktopPet::mouseMoveEvent(QMouseEvent *event)
{
    if (m_dragging && (event->buttons() & Qt::LeftButton))
    {
        QPoint delta = event->globalPosition().toPoint() - m_dragStart;
        m_dragStart = event->globalPosition().toPoint();
        move(x() + delta.x(), y() + delta.y());
        updateSideWindowPositions();
    }
}

void DesktopPet::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && m_dragging)
    {
        m_dragging = false;
        m_idleCounter = 0;
        if (!m_pinnedScreen.isEmpty())
        {
            QScreen *pinned = pinnedScreenOrNull();
            if (pinned && QGuiApplication::screenAt(geometry().center()) != pinned)
                applyRelativePosition();
        }
        saveSettings();
        if (!m_isDrawingCard)
        {
            bool timerActive = m_timerWindow && m_timerWindow->isVisible();
            if (!timerActive && m_state == Drag)
            {
                setState(Click);
                QTimer::singleShot(2000, this, [this]()
                                   {
                    if (!m_isDrawingCard) {
                        bool ta = m_timerWindow && m_timerWindow->isVisible();
                        if (!ta) setState(Idle);
                    } });
            }
        }
    }
}

void DesktopPet::wheelEvent(QWheelEvent *event)
{
    // 高分辨率触控板/惯性滚动（macOS/Linux）快速滚动时 angleDelta 可能为 0、
    // 只有 pixelDelta —— 必须兜底换算，否则快速滚轮缩放会突然失效。
    float delta = 0.0f;
    if (event->angleDelta().y() != 0)
        delta = event->angleDelta().y() / 1200.0f;
    else if (!event->pixelDelta().isNull())
        delta = event->pixelDelta().y() / 1000.0f; // 100px ≈ 120°，与角度灵敏度一致
    if (delta == 0.0f)
    {
        event->accept();
        return;
    }
    m_scale = qBound(m_minScale, m_scale + delta, m_maxScale);
    event->accept();
    applyScaleGeometry();
    if (!m_scaleTimer)
    {
        m_scaleTimer = new QTimer(this);
        m_scaleTimer->setSingleShot(true);
        m_scaleTimer->setInterval(0);
        connect(m_scaleTimer, &QTimer::timeout, this, &DesktopPet::applyScaleRender);
    }
    m_scaleTimer->start();
    // 防抖保存：缩放停止 500ms 后再落盘（退出时 aboutToQuit 也会保存）
    m_scaleSaveTimer->start();
}

void DesktopPet::contextMenuEvent(QContextMenuEvent *)
{
    QMenu menu(this);
    refreshAutoStartState();
    // 菜单字号/间距随桌宠缩放，但倍率封顶 1.5：高缩放时顶层菜单仍保持紧凑，
    // 避免在 768p/900p 等屏幕上被 Qt 拆成多列。
    const float menuScale = qMin(m_scale, 1.5f);
    int fs = qMax(9, (int)(15 * menuScale));
    int pv = qMax(4, (int)(8 * menuScale));
    int ph = qMax(12, (int)(24 * menuScale));
    int mv = qMax(1, (int)(3 * menuScale));
    int mh = qMax(3, (int)(6 * menuScale));
    int br = qMax(5, (int)(10 * menuScale));
    int ibr = qMax(2, (int)(5 * menuScale));
    int mp = qMax(2, (int)(6 * menuScale));
    int bw = qMax(1, (int)(2 * menuScale));
    int smv = qMax(2, (int)(5 * menuScale));
    int smh = qMax(5, (int)(10 * menuScale));
    menu.setStyleSheet(menuStylesheet(fs, pv, ph, mv, mh, br, ibr, mp, bw, smv, smh));

    QMenu *interactMenu = menu.addMenu(QString::fromUtf8("\u4E92\u52A8"));
    QAction *drawAction = interactMenu->addAction(QString::fromUtf8("\u2728 \u5E78\u8FD0\u62BD\u5361"));
    QAction *timerAction = interactMenu->addAction(QString::fromUtf8("\u23F0 \u95F9\u949F\u8BA1\u65F6"));
    QAction *drawingAction = interactMenu->addAction(QString::fromUtf8("\U0001F3A8 \u968F\u673A\u753B\u753B"));
    QAction *volumeAction = interactMenu->addAction(QString::fromUtf8("\U0001F50A \u97F3\u91CF\u8C03\u8282"));

    if (m_isDrawingCard)
    {
        drawAction->setEnabled(false);
        drawingAction->setEnabled(false);
    }

    QMenu *lookMenu = menu.addMenu(QString::fromUtf8("\u5916\u89C2\u4E0E\u5185\u5BB9"));
    QAction *appearanceAction = lookMenu->addAction(QString::fromUtf8("\U0001F3A8 \u5916\u89C2\u8C03\u8282"));
    QMenu *fontMenu = lookMenu->addMenu("字体");
    QAction *fontDefault = fontMenu->addAction("系统默认");
    fontDefault->setCheckable(true);
    if (m_fontFamily.isEmpty())
        fontDefault->setChecked(true);
    fontMenu->addSeparator();
    QWidgetAction *fontListAction = new QWidgetAction(fontMenu);
    QListWidget *fontList = new QListWidget();
    fontList->setMaximumHeight(qMax(150, (int)(350 * menuScale)));
    fontList->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    fontList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    fontList->setStyleSheet(
        QString("QListWidget{background:#FF8DA1;border:none;outline:none;}"
                "QListWidget::item{color:#fff;font-weight:bold;font-size:%1px;"
                "padding:%2px %3px;margin:%4px %5px;border-radius:%6px;}"
                "QListWidget::item:hover{background:#FF6B8B;}"
                "QScrollBar:vertical{width:6px;background:transparent;}"
                "QScrollBar::handle:vertical{background:#fff;border-radius:3px;min-height:20px;}"
                "QScrollBar::add-line:vertical,QScrollBar::sub-line:vertical{height:0;}")
            .arg(fs)
            .arg(pv)
            .arg(ph)
            .arg(mv)
            .arg(mh)
            .arg(ibr));
    QStringList commonCN = {"微软雅黑", "宋体", "黑体", "楷体", "仿宋", "等线", "新宋体", "幼圆", "隶书", "华文楷体", "华文宋体", "华文仿宋", "华文细黑", "华文新魏", "华文行楷", "华文中宋", "方正黑体", "方正书宋", "方正仿宋", "方正楷体", "方正隶书", "方正姚体", "方正舒体", "思源黑体", "思源宋体", "Microsoft YaHei", "SimSun", "SimHei", "KaiTi", "FangSong", "DengXian", "NSimSun", "YouYuan", "LiSu", "Noto Sans CJK SC", "Noto Serif CJK SC"};
    QStringList cjkCommon, cjkRest, other;
    // Qt 6：用静态函数替代已弃用的 QFontDatabase 实例构造
    for (const QString &f : QFontDatabase::families())
    {
        if (commonCN.contains(f))
        {
            cjkCommon << f;
            continue;
        }
        QList<QFontDatabase::WritingSystem> ws = QFontDatabase::writingSystems(f);
        bool isCJK = false;
        for (auto w : ws)
        {
            if (w == QFontDatabase::SimplifiedChinese || w == QFontDatabase::TraditionalChinese ||
                w == QFontDatabase::Japanese || w == QFontDatabase::Korean)
            {
                isCJK = true;
                break;
            }
        }
        if (isCJK)
            cjkRest << f;
        else
            other << f;
    }
    auto addHeader = [&](const QString &title)
    {
        QListWidgetItem *h = new QListWidgetItem(title);
        h->setFlags(Qt::NoItemFlags);
        h->setForeground(QColor("#FFD0D8"));
        h->setTextAlignment(Qt::AlignCenter);
        fontList->addItem(h);
    };
    if (!cjkCommon.isEmpty())
    {
        addHeader(QString::fromUtf8("\u2501\u2501 \u5E38\u7528\u4E2D\u6587\u5B57\u4F53 \u2501\u2501"));
        fontList->addItems(cjkCommon);
    }
    if (!cjkRest.isEmpty())
    {
        addHeader(QString::fromUtf8("\u2501\u2501 \u5176\u4ED6CJK\u5B57\u4F53 \u2501\u2501"));
        fontList->addItems(cjkRest);
    }
    if (!other.isEmpty())
    {
        addHeader(QString::fromUtf8("\u2501\u2501 \u5176\u4ED6\u5B57\u4F53 \u2501\u2501"));
        fontList->addItems(other);
    }
    if (!m_fontFamily.isEmpty())
    {
        for (int i = 0; i < fontList->count(); i++)
        {
            QListWidgetItem *it = fontList->item(i);
            if ((it->flags() & Qt::ItemIsSelectable) && it->text() == m_fontFamily)
            {
                it->setSelected(true);
                break;
            }
        } //
    }
    connect(fontList, &QListWidget::itemClicked, fontMenu, [fontMenu, this](QListWidgetItem *item)
            {
        if (!(item->flags() & Qt::ItemIsSelectable)) return; m_fontFamily = item->text();
        QSettings().setValue("fontFamily", m_fontFamily);
        applyFontPreference();
        fontMenu->close(); });
    fontListAction->setDefaultWidget(fontList);
    fontMenu->addAction(fontListAction);
    QMenu *sizeSubMenu = lookMenu->addMenu(QString::fromUtf8("\u5B57\u4F53\u5927\u5C0F"));
    QWidgetAction *sizeSliderAction = new QWidgetAction(sizeSubMenu);
    QWidget *sizeWidget = new QWidget();
    QHBoxLayout *sizeLayout = new QHBoxLayout(sizeWidget);
    int sm = qMax(2, (int)(6 * menuScale));
    sizeLayout->setContentsMargins(qMax(4, (int)(8 * menuScale)), 2, qMax(4, (int)(8 * menuScale)), 2);
    sizeLayout->setSpacing(sm);
    QSlider *sizeSlider = new QSlider(Qt::Horizontal);
    sizeSlider->setRange(8, 36);
    int initSize = (m_fontSize > 0) ? m_fontSize : fs;
    sizeSlider->setValue(initSize);
    sizeSlider->setStyleSheet(QString("QSlider::groove:horizontal{height:4px;background:#222;border:1px solid #FF8DA1;border-radius:2px;}QSlider::handle:horizontal{background:#FF8DA1;border:1px solid #fff;width:12px;margin:-4px 0;border-radius:6px;}"));
    QLabel *sizeValue = new QLabel(QString("%1px").arg(initSize));
    sizeValue->setStyleSheet(QString("color:#fff;font-weight:bold;font-size:%1px;min-width:32px;").arg(fs));
    sizeLayout->addWidget(sizeSlider, 1);
    sizeLayout->addWidget(sizeValue);
    connect(sizeSlider, &QSlider::valueChanged, sizeSubMenu, [&menu, sizeSubMenu, fs, pv, ph, mv, mh, br, ibr, mp, bw, smv, smh, sizeValue, sizeWidget, this](int val)
            {
        sizeValue->setText(QString("%1px").arg(val));
        sizeValue->setStyleSheet(QString("color:#fff;font-weight:bold;font-size:%1px;min-width:32px;").arg(val));
        m_fontSize = val;
        QString ss = menuStylesheet(val,pv,ph,mv,mh,br,ibr,mp,bw,smv,smh);
        menu.setStyleSheet(ss);
        sizeSubMenu->setStyleSheet(ss);
        applyFontPreference(); });
    sizeSliderAction->setDefaultWidget(sizeWidget);
    sizeSubMenu->addAction(sizeSliderAction);
    QMenu *weightMenu = lookMenu->addMenu(QString::fromUtf8("\u5B57\u4F53\u7C97\u7EC6"));
    QActionGroup *weightGroup = new QActionGroup(weightMenu);
    weightGroup->setExclusive(true);
    QAction *boldAct = weightMenu->addAction(QString::fromUtf8("\u7C97\u4F53"));
    boldAct->setCheckable(true);
    boldAct->setActionGroup(weightGroup);
    QAction *normalAct = weightMenu->addAction(QString::fromUtf8("\u6B63\u5E38"));
    normalAct->setCheckable(true);
    normalAct->setActionGroup(weightGroup);
    if (m_fontBold)
        boldAct->setChecked(true);
    else
        normalAct->setChecked(true);
    QAction *resourceAction = lookMenu->addAction(QString::fromUtf8("\U0001F4C1 \u8D44\u6E90\u66FF\u6362"));
    QAction *authorAction = lookMenu->addAction(QString::fromUtf8("\u2117 \u5236\u4F5C\u58F0\u660E"));

    QMenu *controlMenu = menu.addMenu(QString::fromUtf8("\u684C\u5BA0\u63A7\u5236"));
    QAction *topAction = controlMenu->addAction(QString::fromUtf8("\u7F6E\u9876\u663E\u793A"));
    topAction->setCheckable(true);
    topAction->setChecked(m_stayOnTop);
    QAction *mouseAction = controlMenu->addAction(QString::fromUtf8("\u9F20\u6807\u7A7F\u900F"));
    mouseAction->setCheckable(true);
    mouseAction->setChecked(m_mouseTransparent);
    QAction *resetAction = controlMenu->addAction(QString::fromUtf8("重置大小 (100%)"));

    QMenu *keyMusicMenu = menu.addMenu(QString::fromUtf8("\u952E\u4F4D\u4E0E\u97F3\u4E50"));
    QAction *keyAction = keyMusicMenu->addAction(QString::fromUtf8("\u2328 \u952E\u4F4D\u663E\u793A"));
    keyAction->setCheckable(true);
    keyAction->setChecked(m_keyDisplayEnabled);
    QAction *keyTopAction = keyMusicMenu->addAction(QString::fromUtf8("\u2328 \u952E\u4F4D\u663E\u793A\u7F6E\u9876"));
    keyTopAction->setCheckable(true);
    keyTopAction->setChecked(m_keyDisplayOnTop);
    keyTopAction->setEnabled(m_keyDisplayEnabled);
#ifdef Q_OS_WIN
    QAction *musicAction = keyMusicMenu->addAction(QString::fromUtf8("\U0001F3B5 \u97F3\u4E50\u4FE1\u606F\u663E\u793A"));
    musicAction->setCheckable(true);
    musicAction->setChecked(m_musicInfoEnabled);
    QAction *musicPersistAction = keyMusicMenu->addAction(QString::fromUtf8("\U0001F3B5 \u97F3\u4E50\u4FE1\u606F\u5E38\u9A7B"));
    musicPersistAction->setCheckable(true);
    musicPersistAction->setChecked(m_musicInfoPersistent);
    musicPersistAction->setEnabled(m_musicInfoEnabled);
#endif

    QMenu *systemMenu = menu.addMenu(QString::fromUtf8("\u7CFB\u7EDF"));
    QMenu *screenMenu = systemMenu->addMenu(QString::fromUtf8("\U0001F5A5 \u663E\u793A\u5668\u5E38\u9A7B"));
    populateScreenMenu(screenMenu);
    QAction *autoStartAction = systemMenu->addAction(QString::fromUtf8("\u767B\u5F55\u65F6\u81EA\u542F"));
    autoStartAction->setCheckable(true);
    autoStartAction->setChecked(m_autoStart);

    menu.addSeparator();
    QAction *hideAction = menu.addAction(QString::fromUtf8("隐藏桌宠"));
    QAction *quitAction = menu.addAction(QString::fromUtf8("退出程序"));

    QRect pr = geometry();
    QSize ms = menu.sizeHint();
    int mx = pr.x() + pr.width() + 10;
    int my = pr.y() + (pr.height() - ms.height()) / 2;
    QAction *chosen = menu.exec(QPoint(mx, my));

    if (!chosen)
        return;
    if (chosen == drawAction)
        startDrawCard();
    else if (chosen == timerAction)
        startTimerFeature();
    else if (chosen == drawingAction)
        startDrawingFeature();
    else if (chosen == volumeAction)
        startVolumeFeature();
    else if (chosen == authorAction)
        startAuthorFeature();
    else if (chosen == resourceAction)
        startResourceFeature();
    else if (chosen == appearanceAction)
        startAppearanceFeature();
    else if (chosen == topAction)
        toggleStayOnTop();
    else if (chosen == mouseAction)
        toggleMouseTransparent();
    else if (chosen == autoStartAction)
        toggleAutoStart();
    else if (chosen == keyAction)
        toggleKeyDisplay();
    else if (chosen == keyTopAction)
        toggleKeyDisplayOnTop();
#ifdef Q_OS_WIN
    else if (chosen == musicAction)
        toggleMusicInfo();
    else if (chosen == musicPersistAction)
        toggleMusicPersistent();
#endif
    else if (chosen == resetAction)
        resetScale();
    else if (chosen == fontDefault)
    {
        m_fontFamily.clear();
        QSettings().setValue("fontFamily", "");
        applyFontPreference();
    }
    else if (weightGroup->actions().contains(chosen))
    {
        m_fontBold = (chosen == boldAct);
        QSettings().setValue("fontBold", m_fontBold);
        applyFontPreference();
    }
    else if (chosen == hideAction)
        hide();
    else if (chosen == quitAction)
        qApp->exit(0);
    QSettings().setValue("fontSize", m_fontSize);
}

QString DesktopPet::menuStylesheet(int fs, int pv, int ph, int mv, int mh, int br, int ibr, int mp, int bw, int smv, int smh)
{
    QString ff = m_fontFamily.isEmpty() ? QString() : QString("font-family:'%1';").arg(m_fontFamily);
    return QString("QMenu{background:#FF8DA1;border:%1px solid #fff;border-radius:%2px;padding:%3px 0;}"
                   "QMenu::item{background:transparent;color:#fff;%4font-size:%5px;font-weight:%13;padding:%6px %7px;margin:%8px %9px;border-radius:%10px;}"
                   "QMenu::item:selected{background:#FF6B8B;}"
                   "QMenu::item:disabled{color:#FFC0CB;}"
                   "QMenu::separator{height:1px;background:#fff;margin:%11px %12px;}")
        .arg(bw)
        .arg(br)
        .arg(mp)
        .arg(ff)
        .arg(m_fontSize > 0 ? m_fontSize : fs)
        .arg(pv)
        .arg(ph)
        .arg(mv)
        .arg(mh)
        .arg(ibr)
        .arg(smv)
        .arg(smh)
        .arg(m_fontBold ? "bold" : "normal");
}

void DesktopPet::applyFontPreference()
{
    QFont f = m_fontFamily.isEmpty() ? m_systemDefaultFont : QFont(m_fontFamily);
    if (m_fontSize > 0)
        f.setPixelSize(m_fontSize);
    f.setBold(m_fontBold);
    f.setStyleStrategy(QFont::PreferAntialias);
    qApp->setFont(f);
}

// Resolve an audio file to a filesystem path (miniaudio cannot read QRC directly):
// override file if present, otherwise extract the QRC entry to a temp file.
QString DesktopPet::resolveSoundSource(const QString &fileName) const
{
    QString srcPath = resolveResourcePath("qrc:/audio/" + fileName);
    if (!srcPath.startsWith("qrc:") && !srcPath.startsWith(":"))
        return srcPath; // override file — usable directly
    QString tmpFile = QStandardPaths::writableLocation(QStandardPaths::TempLocation) + "/remilia_" + fileName;
    if (!QFile::exists(tmpFile))
    {
        QString qrcPath = srcPath;
        if (qrcPath.startsWith("qrc:"))
            qrcPath = qrcPath.mid(3);
        QFile qrcFile(qrcPath);
        if (qrcFile.open(QIODevice::ReadOnly))
        {
            QFile out(tmpFile);
            if (out.open(QIODevice::WriteOnly))
            {
                out.write(qrcFile.readAll());
                qDebug() << "resolveSoundSource: extracted" << fileName << "from QRC to" << tmpFile;
            }
            else
            {
                qWarning() << "resolveSoundSource: cannot write temp file" << tmpFile;
            }
        }
        else
        {
            qWarning() << "resolveSoundSource: QRC resource not found:" << qrcPath
                       << "\u2014 check resources.qrc, alias should match this path";
        }
    }
    if (QFile::exists(tmpFile))
        return tmpFile;
    qWarning() << "resolveSoundSource: temp file still missing for" << fileName;
    return srcPath;
}

void DesktopPet::preloadSounds()
{
    QStringList files = {"start.wav", "draw.wav", "drawing.wav", "result.wav", "reset.wav", "alarm.wav", "clock.wav"};
    for (const QString &f : files)
    {
        auto *player = new AudioPlayer;
        player->setSource(resolveSoundSource(f));
        player->setVolume(m_volume / 100.0f);
        m_sounds[f] = player;
    }
}

// Re-source existing players after override audio files changed on disk.
void DesktopPet::reloadSounds()
{
    for (auto it = m_sounds.begin(); it != m_sounds.end(); ++it)
    {
        it.value()->setSource(resolveSoundSource(it.key()));
        it.value()->setVolume(m_volume / 100.0f);
    }
}

void DesktopPet::playSound(const QString &file, bool override)
{
    if (!m_sounds.contains(file))
        return;
    if (override)
    {
        for (auto *s : m_sounds)
            s->stop();
    }
    m_sounds[file]->play();
}

void DesktopPet::setGlobalVolume(int vol)
{
    m_volume = vol;
    for (auto *s : m_sounds)
        s->setVolume(vol / 100.0f);
    saveSettings();
}

Cli::Result DesktopPet::executeCliCommand(const Cli::Command &command)
{
    using Cli::Action;
    switch (command.action)
    {
    case Action::Show:
        show();
        raise();
        activateWindow();
        return {true, QStringLiteral("已显示桌宠")};
    case Action::Hide:
        hide();
        return {true, QStringLiteral("已隐藏桌宠")};
    case Action::Toggle:
        if (isVisible())
        {
            hide();
            return {true, QStringLiteral("已隐藏桌宠")};
        }
        show();
        raise();
        activateWindow();
        return {true, QStringLiteral("已显示桌宠")};
    case Action::Status:
        refreshAutoStartState();
        return {true, QStringLiteral("运行中：%1，缩放 %2%，透明度 %3%，置顶 %4，鼠标穿透 %5，音量 %6%，登录时自启 %7").arg(isVisible() ? QStringLiteral("显示中") : QStringLiteral("已隐藏")).arg(qRound(m_scale * 100.0f)).arg(m_petOpacity).arg(m_stayOnTop ? QStringLiteral("开启") : QStringLiteral("关闭")).arg(m_mouseTransparent ? QStringLiteral("开启") : QStringLiteral("关闭")).arg(m_volume).arg(m_autoStart ? QStringLiteral("开启") : QStringLiteral("关闭"))};
    case Action::Quit:
        saveSettings();
        return {true, QStringLiteral("已退出蕾米埃尔桌宠")};
    case Action::ResetPosition:
        resetPosition();
        return {true, QStringLiteral("已重置桌宠位置")};
    case Action::ResetSize:
        resetScale();
        return {true, QStringLiteral("已重置大小为 100%")};
    case Action::Opacity:
        if (command.value.isEmpty())
            return {true, QStringLiteral("透明度：%1%").arg(m_petOpacity)};
        if (command.number < 20 || command.number > 100)
            return {false, QStringLiteral("透明度必须在 20 到 100 之间")};
        setPetOpacity(command.number);
        saveSettings();
        return {true, QStringLiteral("已设置透明度为 %1%").arg(m_petOpacity)};
    case Action::ResetOpacity:
        setPetOpacity(100);
        saveSettings();
        return {true, QStringLiteral("已重置透明度为 100%")};
    case Action::Scale:
        if (command.value.isEmpty())
            return {true, QStringLiteral("缩放：%1%").arg(qRound(m_scale * 100.0f))};
        if (command.number < 30 || command.number > 300)
            return {false, QStringLiteral("缩放必须在 30% 到 300% 之间")};
        setScalePercent(command.number);
        return {true, QStringLiteral("已设置缩放为 %1%").arg(qRound(m_scale * 100.0f))};
    case Action::ResetScale:
        resetScale();
        return {true, QStringLiteral("已重置大小为 100%")};
    case Action::Volume:
        if (command.value.isEmpty())
            return {true, QStringLiteral("音量：%1%").arg(m_volume)};
        if (command.number < 0 || command.number > 100)
            return {false, QStringLiteral("音量必须在 0 到 100 之间")};
        setGlobalVolume(command.number);
        return {true, QStringLiteral("已设置音量为 %1%").arg(m_volume)};
    case Action::Top:
        if (command.value.isEmpty())
            return {true, QStringLiteral("置顶显示：%1").arg(m_stayOnTop ? QStringLiteral("开启") : QStringLiteral("关闭"))};
        setStayOnTop(command.value == QStringLiteral("on"));
        return {true, m_stayOnTop ? QStringLiteral("已开启置顶显示") : QStringLiteral("已关闭置顶显示")};
    case Action::MouseThrough:
        if (command.value.isEmpty())
            return {true, QStringLiteral("鼠标穿透：%1").arg(m_mouseTransparent ? QStringLiteral("开启") : QStringLiteral("关闭"))};
        setMouseTransparent(command.value == QStringLiteral("on"));
        return {true, m_mouseTransparent ? QStringLiteral("已开启鼠标穿透") : QStringLiteral("已关闭鼠标穿透")};
    case Action::AutoStart:
        if (command.value.isEmpty())
        {
            refreshAutoStartState();
            return {true, QStringLiteral("登录时自启：%1").arg(m_autoStart ? QStringLiteral("开启") : QStringLiteral("关闭"))};
        }
        setAutoStart(command.value == QStringLiteral("on"));
        if (m_autoStart != (command.value == QStringLiteral("on")))
            return {false, QStringLiteral("设置登录时自启失败，请检查权限或系统配置")};
        return {true, m_autoStart ? QStringLiteral("已开启登录时自启") : QStringLiteral("已关闭登录时自启")};
    case Action::Launch:
    case Action::Help:
    case Action::Version:
    case Action::Dance:
        break;
    }
    return {false, QStringLiteral("该命令不支持在运行中的桌宠上执行")};
}

// ---------- Features ----------

void DesktopPet::startDrawCard()
{
    if (m_isDrawingCard)
        return;
    closeOtherSideWindows();
    m_isDrawingCard = true;
    m_idleCounter = 0;
    setState(Idle);
    QApplication::processEvents();
    playSound("draw.wav");
    m_effectWindow = new DrawEffectWindow(this, m_cardsDir, m_scale);
    static_cast<DrawEffectWindow *>(m_effectWindow.data())->startShow();
}

void DesktopPet::startTimerFeature()
{
    if (m_isDrawingCard)
        return;
    closeOtherSideWindows();
    setState(Click);
    playSound("clock.wav", false);
    m_idleCounter = 0;
    m_timerWindow = new TimerWindow(this, m_scale);
    m_timerWindow->show();
}

void DesktopPet::startDrawingFeature()
{
    if (m_isDrawingCard)
        return;
    closeOtherSideWindows();
    m_isDrawingCard = true;
    m_idleCounter = 0;
    playSound("drawing.wav", false);
    setState(Sleep);
    QTimer::singleShot(1000, this, &DesktopPet::drawingStep2Idle);
}

void DesktopPet::drawingStep2Idle()
{
    setState(Idle);
    QTimer::singleShot(2000, this, &DesktopPet::drawingStep3Result);
}

void DesktopPet::drawingStep3Result()
{
    setState(Result);
    QTimer::singleShot(1000, this, &DesktopPet::drawingStep4ShowWindow);
}

void DesktopPet::drawingStep4ShowWindow()
{
    m_drawingWindow = new DrawingEffectWindow(this, m_drawingDir, m_scale);
    static_cast<DrawingEffectWindow *>(m_drawingWindow.data())->startShow();
}

void DesktopPet::startVolumeFeature()
{
    if (m_isDrawingCard)
        return;
    closeOtherSideWindows();
    m_idleCounter = 0;
    m_volumeWindow = new VolumeSliderWindow(this, m_scale);
    m_volumeWindow->show();
}

void DesktopPet::startAppearanceFeature()
{
    if (m_isDrawingCard)
        return;
    closeOtherSideWindows();
    m_idleCounter = 0;
    m_appearanceWindow = new AppearanceWindow(this, m_scale);
    m_appearanceWindow->show();
}

void DesktopPet::startAppearanceFeatureAt(const QRect &trayAnchor)
{
    if (m_isDrawingCard)
        return;
    closeOtherSideWindows();
    m_idleCounter = 0;
    m_appearanceWindow = new AppearanceWindow(this, m_scale, trayAnchor, true);
    m_appearanceWindow->show();
}

void DesktopPet::startAuthorFeature()
{
    if (m_isDrawingCard)
        return;
    closeOtherSideWindows();
    m_idleCounter = 0;
    m_authorWindow = new AuthorWindow(this, m_scale);
    m_authorWindow->show();
}

void DesktopPet::startResourceFeature()
{
    if (m_isDrawingCard)
        return;
    closeOtherSideWindows();
    m_idleCounter = 0;
    m_resourceWindow = new ResourceWindow(this, m_scale);
    m_resourceWindow->show();
}

void DesktopPet::onDrawEffectFinished()
{
    setState(Result);
    playSound("result.wav");
    QTimer::singleShot(1000, this, [this]()
                       {
        m_isDrawingCard = false;
        m_idleCounter = 0;
        setState(Idle); });
}

void DesktopPet::closeOtherSideWindows()
{
    if (m_effectWindow && m_effectWindow->isVisible())
    {
        m_effectWindow->close();
        m_effectWindow = nullptr;
    }
    if (m_timerWindow)
    {
        if (m_timerWindow->isVisible())
        {
            auto *tw = static_cast<TimerWindow *>(m_timerWindow.data());
            tw->stopAndCleanup();
        }
        m_timerWindow = nullptr;
    }
    if (m_drawingWindow && m_drawingWindow->isVisible())
    {
        m_drawingWindow->close();
        m_drawingWindow = nullptr;
    }
    if (m_volumeWindow && m_volumeWindow->isVisible())
    {
        m_volumeWindow->close();
        m_volumeWindow = nullptr;
    }
    if (m_appearanceWindow && m_appearanceWindow->isVisible())
    {
        m_appearanceWindow->close();
        m_appearanceWindow = nullptr;
    }
    if (m_authorWindow && m_authorWindow->isVisible())
    {
        m_authorWindow->close();
        m_authorWindow = nullptr;
    }
    if (m_resourceWindow && m_resourceWindow->isVisible())
    {
        m_resourceWindow->close();
        m_resourceWindow = nullptr;
    }
}

void DesktopPet::closeEvent(QCloseEvent *event)
{
    saveSettings();
    hide();
    event->ignore();
}

void DesktopPet::saveSettings()
{
    QSettings s;
    // 位置按屏幕可用区域比例保存（右边缘比例 + 顶部比例 + 屏幕名），
    // 分辨率/屏幕大小变化后按比例重算，相对位置保持不变。
    const bool pinnedMissing = !m_pinnedScreen.isEmpty() && !pinnedScreenOrNull();
    QScreen *sc = pinnedScreenOrNull();
    if (!sc && !pinnedMissing)
    {
        // 自动模式：跨屏移动后 QWidget::screen() 可能尚未刷新，以宠物中心所在屏为准
        sc = QGuiApplication::screenAt(geometry().center());
        if (!sc)
            sc = screen();
        if (!sc)
            sc = QApplication::primaryScreen();
    }
    if (sc && !pinnedMissing)
    {
        QRect avail = sc->availableGeometry();
        if (avail.width() > 0 && avail.height() > 0)
        {
            m_rightRatio = qBound(0.0, (double)(x() + width() - avail.left()) / avail.width(), 1.0);
            m_yRatio = qBound(0.0, (double)(y() - avail.top()) / avail.height(), 1.0);
            m_screenName = screenKey(sc);
            s.setValue("window/rightRatio", m_rightRatio);
            s.setValue("window/yRatio", m_yRatio);
            s.setValue("window/screenName", m_screenName);
        }
    }
    s.setValue("window/scale", m_scale);
    s.setValue("window/pinnedScreen", m_pinnedScreen);
    s.setValue("globalVolume", m_volume);
    s.setValue("appearance/opacity", m_petOpacity);
    s.setValue("appearance/hue", m_colorHue);
    s.setValue("appearance/saturation", m_colorSaturation);
    s.setValue("appearance/brightness", m_colorBrightness);
    s.setValue("appearance/colorPet", m_colorAffectsPet);
    s.setValue("stayOnTop", m_stayOnTop);
    s.setValue("mouseTransparent", m_mouseTransparent);
    s.setValue("autoStart", m_autoStart);
    s.setValue("keyDisplay", m_keyDisplayEnabled);
    s.setValue("keyDisplayOnTop", m_keyDisplayOnTop);
    s.setValue("musicInfo", m_musicInfoEnabled);
    s.setValue("musicInfoPersistent", m_musicInfoPersistent);
    s.sync();
}

void DesktopPet::loadSettings()
{
    QSettings s;
    // 1. Scale first — applyScale() may resize & shift position
    float savedScale = s.value("window/scale", -1.0f).toFloat();
    if (savedScale > 0.1f)
    {
        m_scale = qBound(m_minScale, savedScale, m_maxScale);
        applyScale();
    }
    m_pinnedScreen = s.value("window/pinnedScreen", QString()).toString();
    // 2. Position after scale (avoids applyScale overwriting saved position).
    // Screen-relative: ratios against the screen's available area, so changing
    // resolution/screen size keeps the pet at the same relative spot.
    m_rightRatio = s.value("window/rightRatio", -1.0).toDouble();
    m_yRatio = s.value("window/yRatio", -1.0).toDouble();
    m_screenName = s.value("window/screenName").toString();
    if (m_rightRatio < 0.0)
    {
        // migrate old absolute settings (window/right = x + width)
        int sRight = s.value("window/right", -1).toInt();
        int sy = s.value("window/y", -1).toInt();
        QScreen *sc0 = QApplication::primaryScreen();
        if (sc0 && sRight >= 0)
        {
            QRect a0 = sc0->availableGeometry();
            if (a0.width() > 0)
                m_rightRatio = (double)(sRight - a0.left()) / a0.width();
            if (sy >= 0 && a0.height() > 0)
                m_yRatio = (double)(sy - a0.top()) / a0.height();
        }
    }
    if (m_rightRatio >= 0.0 || m_yRatio >= 0.0 || !m_pinnedScreen.isEmpty())
        applyRelativePosition();
    // 3. Volume
    m_volume = s.value("globalVolume", 80).toInt();
    for (auto *s : m_sounds)
        s->setVolume(m_volume / 100.0f);
    // 4. Stay on top — apply without toggling
    m_stayOnTop = s.value("stayOnTop", true).toBool();
    applyStayOnTop();
    // 5. Mouse transparent — apply without toggling (toggle would flip the value back!)
    m_mouseTransparent = s.value("mouseTransparent", false).toBool();
    applyMouseTransparent();
    // 6. Key display
    m_keyDisplayEnabled = s.value("keyDisplay", false).toBool();
    m_keyDisplayOnTop = s.value("keyDisplayOnTop", true).toBool();
    // 音乐信息独立开关：旧版并入 keyDisplay，首次升级时继承旧开关状态
    m_musicInfoEnabled = s.contains("musicInfo") ? s.value("musicInfo").toBool() : m_keyDisplayEnabled;
    m_musicInfoPersistent = s.value("musicInfoPersistent", false).toBool();
    applyKeyDisplay();
    applyMusicInfo();
}

// 监听所有屏幕的可用区域变化：分辨率/任务栏/缩放切换时实时按比例重算位置。
void DesktopPet::startScreenTracking()
{
    // qApp 是 QApplication*（QGuiApplication 子类），可直接连接基类信号 screenAdded
    connect(qApp, &QGuiApplication::screenAdded, this, [this](QScreen *sc)
            {
        connect(sc, &QScreen::availableGeometryChanged, this, &DesktopPet::onScreenGeometryChanged);
        onScreenGeometryChanged(); });
    // 显示器拔出：防抖后 applyRelativePosition() 会回退到现有同名屏或主屏。
    connect(qApp, &QGuiApplication::screenRemoved, this, &DesktopPet::onScreenGeometryChanged);
    connect(qApp, &QGuiApplication::primaryScreenChanged, this, &DesktopPet::onScreenGeometryChanged);
    for (QScreen *sc : QGuiApplication::screens())
        connect(sc, &QScreen::availableGeometryChanged, this, &DesktopPet::onScreenGeometryChanged);
    m_screenMoveTimer = new QTimer(this);
    m_screenMoveTimer->setSingleShot(true);
    m_screenMoveTimer->setInterval(300); // 分辨率切换过程中的事件风暴防抖
    connect(m_screenMoveTimer, &QTimer::timeout, this, &DesktopPet::applyRelativePosition);
}

void DesktopPet::onScreenGeometryChanged()
{
    m_screenMoveTimer->start();
}

// 按保存的比例与目标屏幕（优先保存的屏幕名，缺失回退主屏）重算绝对位置。
void DesktopPet::applyRelativePosition()
{
    QScreen *pinned = pinnedScreenOrNull();
    if (m_rightRatio < 0.0 && m_yRatio < 0.0)
    {
        if (pinned)
        {
            const QRect avail = pinned->availableGeometry();
            m_screenName = screenKey(pinned);
            move(qMax(avail.left(), avail.right() - width() - 30), qMax(avail.top(), avail.bottom() - height() - 30));
            updateSideWindowPositions();
        }
        return;
    }
    QScreen *sc = pinned;
    if (!sc && !m_screenName.isEmpty())
    {
        for (QScreen *s : QGuiApplication::screens())
        {
            if (s && screenKey(s) == m_screenName)
            {
                sc = s;
                break;
            }
        }
    }
    if (!sc)
        sc = QApplication::primaryScreen();
    if (!sc)
        return;
    QRect avail = sc->availableGeometry();
    if (avail.width() <= 0 || avail.height() <= 0)
        return;
    double rr = m_rightRatio >= 0.0 ? qBound(0.0, m_rightRatio, 1.0) : 1.0;
    double yr = m_yRatio >= 0.0 ? qBound(0.0, m_yRatio, 1.0) : 0.0;
    // 至少 50px 可见
    double minR = qMin(1.0, 50.0 / avail.width());
    double maxYr = qMax(0.0, 1.0 - 50.0 / avail.height());
    rr = qBound(minR, rr, 1.0);
    yr = qBound(0.0, yr, maxYr);
    move(avail.left() + (int)(rr * avail.width()) - width(),
         avail.top() + (int)(yr * avail.height()));
    updateSideWindowPositions();
}

QScreen *DesktopPet::pinnedScreenOrNull() const
{
    if (m_pinnedScreen.isEmpty())
        return nullptr;
    for (QScreen *screen : QGuiApplication::screens())
    {
        if (screen && screenKey(screen) == m_pinnedScreen)
            return screen;
    }
    return nullptr;
}

void DesktopPet::populateScreenMenu(QMenu *menu)
{
    if (!menu)
        return;
    for (QActionGroup *oldGroup : menu->findChildren<QActionGroup *>(QString(), Qt::FindDirectChildrenOnly))
        delete oldGroup;
    menu->clear();
    QActionGroup *group = new QActionGroup(menu);
    group->setExclusive(true);
    QAction *autoAction = menu->addAction(QString::fromUtf8("\u81EA\u52A8\uFF08\u8DDF\u968F\u5F53\u524D\u5C4F\u5E55\uFF09"));
    autoAction->setCheckable(true);
    autoAction->setChecked(m_pinnedScreen.isEmpty());
    group->addAction(autoAction);
    connect(autoAction, &QAction::triggered, this, [this]()
            { setPinnedScreen(QString()); });

    const QList<QScreen *> screens = QGuiApplication::screens();
    for (int i = 0; i < screens.size(); i++)
    {
        QScreen *screen = screens[i];
        if (!screen)
            continue;
        const QRect geo = screen->geometry();
        QString label = QString::fromUtf8("\u663E\u793A\u5668 %1\uFF1A%2\u00D7%3").arg(i + 1).arg(geo.width()).arg(geo.height());
        if (screen == QGuiApplication::primaryScreen())
            label += QString::fromUtf8("\uFF08\u4E3B\u5C4F\uFF09");
        QAction *action = menu->addAction(label);
        action->setCheckable(true);
        const QString key = screenKey(screen);
        action->setChecked(!m_pinnedScreen.isEmpty() && m_pinnedScreen == key);
        group->addAction(action);
        connect(action, &QAction::triggered, this, [this, key]()
                { setPinnedScreen(key); });
    }
}

void DesktopPet::setPinnedScreen(const QString &key)
{
    m_pinnedScreen = key;
    QScreen *target = pinnedScreenOrNull();
    if (target)
    {
        m_screenName = screenKey(target);
        if (m_rightRatio >= 0.0 && m_yRatio >= 0.0)
            applyRelativePosition();
        else
        {
            const QRect avail = target->availableGeometry();
            move(qMax(avail.left(), avail.right() - width() - 30), qMax(avail.top(), avail.bottom() - height() - 30));
            updateSideWindowPositions();
        }
    }
    saveSettings();
}

void DesktopPet::resetPosition()
{
    QScreen *sc = pinnedScreenOrNull();
    if (!sc)
        sc = QApplication::primaryScreen();
    if (!sc)
        return;
    const QRect avail = sc->availableGeometry();
    m_screenName = screenKey(sc);
    move(qMax(avail.left(), avail.right() - width() - 30), qMax(avail.top(), avail.bottom() - height() - 30));
    updateSideWindowPositions();
    saveSettings();
}

// ========== 键位显示 ==========

// 平台钩子回调入口（Windows/macOS 钩子线程即 Qt 主线程，直接调用）
void desktopPetHandleGlobalKey(const QString &text)
{
    if (s_keyPet)
        s_keyPet->onGlobalKey(text);
}

void DesktopPet::onGlobalKey(const QString &text)
{
    if (!m_keyDisplayEnabled)
        return;
    if (!m_keyWindow)
    {
        m_keyWindow = new KeyDisplayWindow(this, m_scale, m_stayOnTop || m_keyDisplayOnTop);
    }
    static_cast<KeyDisplayWindow *>(m_keyWindow.data())->showKey(text);
}

void DesktopPet::toggleKeyDisplay()
{
    m_keyDisplayEnabled = !m_keyDisplayEnabled;
    applyKeyDisplay();
    saveSettings();
}

void DesktopPet::toggleKeyDisplayOnTop()
{
    m_keyDisplayOnTop = !m_keyDisplayOnTop;
    applyKeyWindowTop();
    if (m_trayKeyTopAction)
        m_trayKeyTopAction->setChecked(m_keyDisplayOnTop);
    saveSettings();
}

// 键位窗口置顶规则：全局置顶开启时所有窗口置顶（开关自然失效，无冲突）；
// 全局置顶关闭时，置顶模式开关独立决定键位/手柄窗口是否仍保持置顶；
// 音乐信息已独立成功能，仅跟随全局置顶（applyStayOnTop 负责）。
void DesktopPet::applyKeyWindowTop()
{
    auto applyTop = [this](QPointer<QWidget> &win)
    {
        QWidget *w = win.data();
        if (!w)
            return;
        const bool wasVisible = w->isVisible();
        Qt::WindowFlags wf = w->windowFlags();
        const bool onTop = m_stayOnTop || m_keyDisplayOnTop;
        if (onTop)
            wf |= Qt::WindowStaysOnTopHint;
        else
            wf &= ~Qt::WindowStaysOnTopHint;
        w->setWindowFlags(wf);
        if (wasVisible)
            w->show();
    };
    applyTop(m_keyWindow);
    applyTop(m_gamepadWindow);
    applyTop(m_gamepadKeyWindow);
}

void DesktopPet::applyKeyDisplay()
{
    if (m_keyDisplayEnabled)
    {
        startGlobalKeyHook();
#ifdef Q_OS_WIN
        // Windows 扩展功能：手柄键位显示（30ms 轮询）；音乐信息由 applyMusicInfo 独立控制
        initGamepad();
        if (!m_gamepadPollTimer)
        {
            m_gamepadPollTimer = new QTimer(this);
            m_gamepadPollTimer->setInterval(30);
            connect(m_gamepadPollTimer, &QTimer::timeout, this, &DesktopPet::pollGamepadState);
        }
        m_gamepadPollTimer->start();
        m_gamepadAnnounceChecked = false; // 重新开启：无手柄时允许再提示一次"手柄未连接"
#endif
    }
    else
    {
        stopGlobalKeyListener();
        if (m_linuxKeyPollTimer)
            m_linuxKeyPollTimer->stop();
        if (m_keyWindow)
        {
            m_keyWindow->close();
            m_keyWindow = nullptr;
        }
#ifdef Q_OS_WIN
        shutdownGamepad();
        if (m_gamepadPollTimer)
            m_gamepadPollTimer->stop();
        if (m_gamepadWindow)
        {
            m_gamepadWindow->close();
            m_gamepadWindow = nullptr;
        }
        if (m_gamepadKeyWindow)
        {
            m_gamepadKeyWindow->close();
            m_gamepadKeyWindow = nullptr;
        }
#endif
    }
    if (m_trayKeyAction)
        m_trayKeyAction->setChecked(m_keyDisplayEnabled);
    if (m_trayKeyTopAction)
    {
        m_trayKeyTopAction->setChecked(m_keyDisplayOnTop);
        m_trayKeyTopAction->setEnabled(m_keyDisplayEnabled);
    }
}

// 音乐信息独立开关（仅 Windows）：启停 SMTC 轮询与音乐窗，不影响键盘/手柄
void DesktopPet::applyMusicInfo()
{
#ifdef Q_OS_WIN
    if (m_musicInfoEnabled)
    {
        if (m_musicPauseTimer)
            m_musicPauseTimer->stop();
        m_musicPauseExpired = false;
        startMediaInfo();
        if (!m_musicPollTimer)
        {
            m_musicPollTimer = new QTimer(this);
            m_musicPollTimer->setInterval(800);
            connect(m_musicPollTimer, &QTimer::timeout, this, &DesktopPet::pollMediaInfo);
        }
        m_musicPollTimer->start();
    }
    else
    {
        stopMediaInfo();
        if (m_musicPollTimer)
            m_musicPollTimer->stop();
        if (m_musicPauseTimer)
            m_musicPauseTimer->stop();
        m_musicPauseExpired = false;
        if (m_musicWindow)
        {
            m_musicWindow->close();
            m_musicWindow = nullptr;
        }
    }
#endif
    if (m_trayMusicAction)
        m_trayMusicAction->setChecked(m_musicInfoEnabled);
    if (m_trayMusicPersistentAction)
    {
        m_trayMusicPersistentAction->setChecked(m_musicInfoPersistent);
        m_trayMusicPersistentAction->setEnabled(m_musicInfoEnabled);
    }
}

void DesktopPet::toggleMusicInfo()
{
    m_musicInfoEnabled = !m_musicInfoEnabled;
    applyMusicInfo();
    saveSettings();
}

void DesktopPet::toggleMusicPersistent()
{
    m_musicInfoPersistent = !m_musicInfoPersistent;
    if (m_musicInfoPersistent)
    {
        if (m_musicPauseTimer)
            m_musicPauseTimer->stop();
        m_musicPauseExpired = false;
    }
    if (m_trayMusicPersistentAction)
        m_trayMusicPersistentAction->setChecked(m_musicInfoPersistent);
    if (m_musicInfoEnabled)
        pollMediaInfo();
    saveSettings();
}

// 手柄轮询（30ms）：有输入时驱动手柄图 + 文字气泡显示；断开事件显示"手柄未连接" 2 秒；
// 开启开关且始终无手柄时提示一次"手柄未连接"
void DesktopPet::pollGamepadState()
{
    if (!m_keyDisplayEnabled)
        return;
    GamepadState st;
    if (!pollGamepad(st))
    {
        if (!m_gamepadAnnounceChecked)
        {
            m_gamepadAnnounceChecked = true;
            if (!m_gamepadKeyWindow)
                m_gamepadKeyWindow = new GamepadKeyWindow(this, m_scale, m_stayOnTop || m_keyDisplayOnTop);
            static_cast<GamepadKeyWindow *>(m_gamepadKeyWindow.data())->showDisconnectedNotice();
        }
        return;
    }
    m_gamepadAnnounceChecked = true;
    if (st.pending)
        return; // DI 候选存在但尚未产生输入：不显示 UI、不当作断开（保留提示气泡等待计时）
    if (!m_gamepadWindow)
        m_gamepadWindow = new GamepadWindow(this, m_scale, m_stayOnTop || m_keyDisplayOnTop);
    if (!m_gamepadKeyWindow)
        m_gamepadKeyWindow = new GamepadKeyWindow(this, m_scale, m_stayOnTop || m_keyDisplayOnTop);
    static_cast<GamepadWindow *>(m_gamepadWindow.data())->showState(st);
    static_cast<GamepadKeyWindow *>(m_gamepadKeyWindow.data())->showState(st);
}

// 音乐信息轮询（800ms）：
// - 无媒体会话/标题为空：立即隐藏；
// - 播放中或常驻模式：显示并清除暂停倒计时；
// - 非常驻（默认）：暂停后最多保留 2.5 秒，超时隐藏；叠加两级 800ms 轮询，
//   最坏约 4.1 秒内隐藏（严格 ≤5 秒）；恢复播放后重新显示。
void DesktopPet::pollMediaInfo()
{
    if (!m_musicInfoEnabled)
        return;
    const MediaInfoSnapshot snap = mediaInfoSnapshot();
    if (!snap.hasSession || snap.title.trimmed().isEmpty())
    {
        if (m_musicPauseTimer)
            m_musicPauseTimer->stop();
        m_musicPauseExpired = false;
        if (m_musicWindow)
            m_musicWindow->hide();
        return;
    }
    if (!m_musicWindow)
        m_musicWindow = new MusicWindow(this, m_scale, m_stayOnTop);
    auto *w = static_cast<MusicWindow *>(m_musicWindow.data());
    if (!snap.isPlaying && !m_musicInfoPersistent && m_musicPauseExpired)
    {
        // 超时隐藏期间不做布局/更新；恢复播放或切常驻后再刷新并显示
        if (w->isVisible())
            w->hide();
        return;
    }
    w->updateInfo(snap);
    if (snap.isPlaying || m_musicInfoPersistent)
    {
        if (m_musicPauseTimer)
            m_musicPauseTimer->stop();
        m_musicPauseExpired = false;
    }
    else if (m_musicPauseTimer && !m_musicPauseTimer->isActive())
    {
        m_musicPauseTimer->start();
    }
    if (!w->isVisible())
    {
        w->show();
        w->raise();
    }
}

void DesktopPet::startGlobalKeyHook()
{
#ifdef Q_OS_LINUX
    startGlobalKeyListener(nullptr); // 仅初始化 X display，轮询由 QTimer 驱动
    if (!m_linuxKeyPollTimer)
    {
        m_linuxKeyPollTimer = new QTimer(this);
        m_linuxKeyPollTimer->setInterval(40);
        connect(m_linuxKeyPollTimer, &QTimer::timeout, this, [this]()
                {
            QString t = pollLinuxGlobalKey();
            if (!t.isEmpty()) onGlobalKey(t); });
    }
    m_linuxKeyPollTimer->start();
#else
    startGlobalKeyListener([](const QString &t)
                           { desktopPetHandleGlobalKey(t); });
#endif
}

void DesktopPet::setupTrayIcon()
{
    m_trayIcon = new QSystemTrayIcon(this);
    m_trayIcon->setIcon(QIcon(":/icon.png"));
    m_trayIcon->setToolTip(QString::fromUtf8("蕾米埃尔桌宠"));

    m_trayMenu = new QMenu();
    m_trayMenu->setStyleSheet(
        "QMenu{background:#FF8DA1;border:2px solid #fff;border-radius:10px;padding:6px 0;}"
        "QMenu::item{background:transparent;color:#fff;font-size:15px;font-weight:bold;padding:8px 24px;margin:3px 6px;border-radius:5px;}"
        "QMenu::item:selected{background:#FF6B8B;}"
        "QMenu::item:disabled{color:#FFC0CB;}");
    QMenu *trayControlMenu = m_trayMenu->addMenu(QString::fromUtf8("\u684C\u5BA0\u63A7\u5236"));
    QAction *showAction = trayControlMenu->addAction(QString::fromUtf8("显示桌宠"));
    connect(showAction, &QAction::triggered, this, [this]()
            { show(); });
    QAction *hideAction = trayControlMenu->addAction(QString::fromUtf8("隐藏桌宠"));
    connect(hideAction, &QAction::triggered, this, &DesktopPet::hide);
    m_trayMouseAction = trayControlMenu->addAction(QString::fromUtf8("鼠标穿透"));
    m_trayMouseAction->setCheckable(true);
    connect(m_trayMouseAction, &QAction::triggered, this, &DesktopPet::toggleMouseTransparent);

    QMenu *trayLookMenu = m_trayMenu->addMenu(QString::fromUtf8("\u5916\u89C2\u4E0E\u5185\u5BB9"));
    connect(trayLookMenu, &QMenu::aboutToShow, this, [this]()
            { m_trayLookMenuRect = QRect(); });
    connect(trayLookMenu, &QMenu::aboutToHide, this, [this, trayLookMenu]()
            { m_trayLookMenuRect = trayLookMenu->geometry(); });
    QAction *appearanceAction = trayLookMenu->addAction(QString::fromUtf8("\U0001F3A8 \u5916\u89C2\u8C03\u8282"));
    connect(appearanceAction, &QAction::triggered, this, [this, trayLookMenu]()
            {
        // 托盘菜单入口：QAction::triggered 发出前菜单已隐藏，因此优先用菜单
        // aboutToHide 时缓存的几何；仍拿不到时退回托盘图标/光标点。
        QRect anchor;
        bool usedCached = false;
        if (trayLookMenu && trayLookMenu->isVisible())
            anchor = trayLookMenu->geometry();
        else if (m_trayMenu && m_trayMenu->isVisible())
            anchor = m_trayMenu->geometry();
        else if (m_trayLookMenuRect.isValid())
        {
            anchor = m_trayLookMenuRect;
            usedCached = true;
        }
        else if (m_trayMenuRect.isValid())
        {
            anchor = m_trayMenuRect;
            usedCached = true;
        }
        if (!anchor.isValid())
        {
            const QRect iconRect = m_trayIcon ? m_trayIcon->geometry() : QRect();
            anchor = iconRect.isValid() ? iconRect : QRect(QCursor::pos(), QSize(1, 1));
        }
        if (usedCached)
            m_trayMenuRect = m_trayLookMenuRect = QRect();
        startAppearanceFeatureAt(anchor); });
    // 托盘兜底：全局透明度可通过托盘菜单直接调节；即使外观侧窗本身已淡出仍可操作。
    // 百分比为 10% 步进，勾选当前值；「重置透明度」只恢复透明度（100%），不改颜色。
    m_trayOpacityMenu = trayLookMenu->addMenu(QString::fromUtf8("\u900F\u660E\u5EA6"));
    for (int percent = 20; percent <= 100; percent += 10)
    {
        QAction *opacityAction = m_trayOpacityMenu->addAction(QString("%1%").arg(percent));
        opacityAction->setCheckable(true);
        opacityAction->setData(percent);
        connect(opacityAction, &QAction::triggered, this, [this, percent]()
                {
            setPetOpacity(percent);
            saveSettings(); });
    }
    m_trayOpacityMenu->addSeparator();
    QAction *resetOpacityAction = m_trayOpacityMenu->addAction(QString::fromUtf8("\u91CD\u7F6E\u900F\u660E\u5EA6"));
    connect(resetOpacityAction, &QAction::triggered, this, [this]()
            {
        setPetOpacity(100);
        saveSettings(); });
    connect(m_trayOpacityMenu, &QMenu::aboutToShow, this, &DesktopPet::syncTrayOpacityActions);
    syncTrayOpacityActions();

    QMenu *trayKeyMusicMenu = m_trayMenu->addMenu(QString::fromUtf8("\u952E\u4F4D\u4E0E\u97F3\u4E50"));
    m_trayKeyAction = trayKeyMusicMenu->addAction(QString::fromUtf8("\u2328 \u952E\u4F4D\u663E\u793A"));
    m_trayKeyAction->setCheckable(true);
    m_trayKeyAction->setChecked(m_keyDisplayEnabled);
    connect(m_trayKeyAction, &QAction::triggered, this, &DesktopPet::toggleKeyDisplay);
    m_trayKeyTopAction = trayKeyMusicMenu->addAction(QString::fromUtf8("\u2328 \u952E\u4F4D\u663E\u793A\u7F6E\u9876"));
    m_trayKeyTopAction->setCheckable(true);
    m_trayKeyTopAction->setChecked(m_keyDisplayOnTop);
    m_trayKeyTopAction->setEnabled(m_keyDisplayEnabled);
    connect(m_trayKeyTopAction, &QAction::triggered, this, &DesktopPet::toggleKeyDisplayOnTop);
#ifdef Q_OS_WIN
    m_trayMusicAction = trayKeyMusicMenu->addAction(QString::fromUtf8("\U0001F3B5 \u97F3\u4E50\u4FE1\u606F\u663E\u793A"));
    m_trayMusicAction->setCheckable(true);
    m_trayMusicAction->setChecked(m_musicInfoEnabled);
    connect(m_trayMusicAction, &QAction::triggered, this, &DesktopPet::toggleMusicInfo);
    m_trayMusicPersistentAction = trayKeyMusicMenu->addAction(QString::fromUtf8("\U0001F3B5 \u97F3\u4E50\u4FE1\u606F\u5E38\u9A7B"));
    m_trayMusicPersistentAction->setCheckable(true);
    m_trayMusicPersistentAction->setChecked(m_musicInfoPersistent);
    m_trayMusicPersistentAction->setEnabled(m_musicInfoEnabled);
    connect(m_trayMusicPersistentAction, &QAction::triggered, this, &DesktopPet::toggleMusicPersistent);
#endif

    QMenu *traySystemMenu = m_trayMenu->addMenu(QString::fromUtf8("\u7CFB\u7EDF"));
    m_trayScreenMenu = traySystemMenu->addMenu(QString::fromUtf8("\U0001F5A5 \u663E\u793A\u5668\u5E38\u9A7B"));
    populateScreenMenu(m_trayScreenMenu);
    connect(m_trayScreenMenu, &QMenu::aboutToShow, this, [this]()
            { populateScreenMenu(m_trayScreenMenu); });
    QAction *resetPosAction = traySystemMenu->addAction(QString::fromUtf8("重置位置"));
    connect(resetPosAction, &QAction::triggered, this, &DesktopPet::resetPosition);
    m_trayAutoStartAction = traySystemMenu->addAction(QString::fromUtf8("\u767B\u5F55\u65F6\u81EA\u542F"));
    m_trayAutoStartAction->setCheckable(true);
    m_trayAutoStartAction->setChecked(m_autoStart);
    connect(m_trayAutoStartAction, &QAction::triggered, this, &DesktopPet::toggleAutoStart);

    m_trayMenu->addSeparator();
    QAction *quitAction = m_trayMenu->addAction(QString::fromUtf8("退出程序"));
    connect(quitAction, &QAction::triggered, qApp, []()
            { qApp->exit(0); });
    m_trayIcon->setContextMenu(m_trayMenu);

    connect(m_trayIcon, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason)
            {
        if (reason == QSystemTrayIcon::Trigger) {
            if (isVisible()) hide(); else show();
        } });
    connect(m_trayMenu, &QMenu::aboutToShow, this, [this]()
            {
        m_trayMenuRect = QRect();
        m_trayLookMenuRect = QRect();
        refreshAutoStartState(); });
    connect(m_trayMenu, &QMenu::aboutToHide, this, [this]()
            { m_trayMenuRect = m_trayMenu->geometry(); });
    m_trayIcon->show();
}

// ========== 登录时自启（Windows HKCU Run / macOS LaunchAgent / Linux XDG autostart） ==========

void DesktopPet::refreshAutoStartState()
{
#ifdef Q_OS_WIN
    QSettings run(QString::fromLatin1("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run"), QSettings::NativeFormat);
    QSettings approved(QString::fromLatin1("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run"), QSettings::NativeFormat);
    const QString name = QString::fromUtf8("\u857E\u7C73\u57C3\u5C14\u684C\u5BA0");
    // 任务管理器/设置里的“启动”开关禁用时不会删除 Run 值，而是写 StartupApproved 二进制禁用标记
    // （首字节为奇数，如 0x03/0x07；偶数 0x02/0x06 为启用）。必须同时读取两者才是真实生效状态。
    const bool runPresent = !run.value(name).toString().trimmed().isEmpty();
    const QByteArray approvedValue = approved.value(name).toByteArray();
    const bool disabledByApproved = !approvedValue.isEmpty() && (static_cast<quint8>(approvedValue.at(0)) & 1) != 0;
    m_autoStart = runPresent && !disabledByApproved;
#elif defined(Q_OS_MACOS)
    const QString plistPath = QDir::homePath() + QStringLiteral("/Library/LaunchAgents/com.remilia.pet.autostart.plist");
    m_autoStart = QFile::exists(plistPath);
#elif defined(Q_OS_LINUX) || defined(Q_OS_FREEBSD)
    const QString userFile = QDir::homePath() + QStringLiteral("/.config/autostart/remilia-pet.desktop");
    if (QFile::exists(userFile))
    {
        bool enabled = true;
        QFile f(userFile);
        if (f.open(QIODevice::ReadOnly))
        {
            // 按行解析键值，避免注释/空格写法误判
            while (!f.atEnd())
            {
                const QString line = QString::fromUtf8(f.readLine()).trimmed();
                if (line.isEmpty() || line.startsWith('#') || !line.contains('='))
                    continue;
                const QString key = line.section('=', 0, 0).trimmed();
                const QString value = line.section('=', 1).trimmed();
                if ((key == QStringLiteral("Hidden") && value.compare(QStringLiteral("true"), Qt::CaseInsensitive) == 0) ||
                    (key == QStringLiteral("X-GNOME-Autostart-enabled") && value.compare(QStringLiteral("false"), Qt::CaseInsensitive) == 0))
                    enabled = false;
            }
        }
        m_autoStart = enabled;
    }
    else
    {
        // 包安装默认写入系统级 XDG autostart（用户登录时启动）
        m_autoStart = QFile::exists(QStringLiteral("/etc/xdg/autostart/remilia-pet.desktop"));
    }
#else
    m_autoStart = false;
#endif
    if (m_trayAutoStartAction)
        m_trayAutoStartAction->setChecked(m_autoStart);
}

void DesktopPet::applyAutoStart()
{
#ifdef Q_OS_WIN
    const QString name = QString::fromUtf8("\u857E\u7C73\u57C3\u5C14\u684C\u5BA0");
    QSettings run(QString::fromLatin1("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run"), QSettings::NativeFormat);
    QSettings approved(QString::fromLatin1("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run"), QSettings::NativeFormat);
    if (m_autoStart)
    {
        const QString exe = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
        run.setValue(name, QString("\"%1\"").arg(exe));
        run.sync();
        // Run 写入成功后再清任务管理器「启动应用」里可能存在的“已禁用”标记，确保下次登录真的启动
        approved.remove(name);
        approved.sync();
    }
    else
    {
        run.remove(name);
        run.sync();
        approved.remove(name);
        approved.sync();
    }
#elif defined(Q_OS_MACOS)
    const QString plistPath = QDir::homePath() + QStringLiteral("/Library/LaunchAgents/com.remilia.pet.autostart.plist");
    if (m_autoStart)
    {
        QDir().mkpath(QDir::homePath() + QStringLiteral("/Library/LaunchAgents"));
        auto xmlEscape = [](QString value)
        {
            value.replace('&', QStringLiteral("&amp;"));
            value.replace('<', QStringLiteral("&lt;"));
            value.replace('>', QStringLiteral("&gt;"));
            value.replace('"', QStringLiteral("&quot;"));
            value.replace('\'', QStringLiteral("&apos;"));
            return value;
        };
        // 正式版是 .app bundle：用 open -a 完整路径，避免依赖 LaunchServices 按名称解析；
        // 开发目录里的裸可执行文件则直接以自身路径启动。
        const QString bundlePath = QDir::cleanPath(QDir(QCoreApplication::applicationDirPath()).absoluteFilePath(QStringLiteral("../..")));
        QString programArguments;
        if (bundlePath.endsWith(QStringLiteral(".app"), Qt::CaseInsensitive) && QDir(bundlePath).exists())
            programArguments = QStringLiteral("        <string>/usr/bin/open</string>\n        <string>-a</string>\n        <string>%1</string>\n").arg(xmlEscape(bundlePath));
        else
            programArguments = QStringLiteral("        <string>%1</string>\n").arg(xmlEscape(QCoreApplication::applicationFilePath()));
        const QString content = QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                                               "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
                                               "<plist version=\"1.0\">\n<dict>\n"
                                               "    <key>Label</key>\n    <string>com.remilia.pet.autostart</string>\n"
                                               "    <key>ProgramArguments</key>\n    <array>\n%1    </array>\n"
                                               "    <key>RunAtLoad</key>\n    <true/>\n"
                                               "    <key>LimitLoadToSessionType</key>\n    <string>Aqua</string>\n"
                                               "</dict>\n</plist>\n")
                                    .arg(programArguments);
        QSaveFile f(plistPath);
        if (f.open(QIODevice::WriteOnly))
        {
            f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
            f.write(content.toUtf8());
            f.commit();
        }
    }
    else
    {
        QFile::remove(plistPath);
    }
#elif defined(Q_OS_LINUX) || defined(Q_OS_FREEBSD)
    const QString userDir = QDir::homePath() + QStringLiteral("/.config/autostart");
    const QString userFile = userDir + QStringLiteral("/remilia-pet.desktop");
    const bool systemFile = QFile::exists(QStringLiteral("/etc/xdg/autostart/remilia-pet.desktop"));
    QString execPath = qEnvironmentVariable("APPIMAGE");
    if (execPath.isEmpty())
        execPath = QCoreApplication::applicationFilePath();
    // Desktop Entry Exec: 引号内 " ` $ \ 需反斜杠转义，% 需写为 %%
    auto execQuote = [](QString value)
    {
        value.replace('%', QStringLiteral("%%"));
        value.replace('\\', QStringLiteral("\\\\"));
        value.replace('"', QStringLiteral("\\\""));
        value.replace('`', QStringLiteral("\\`"));
        value.replace('$', QStringLiteral("\\$"));
        return QStringLiteral("\"%1\"").arg(value);
    };
    if (m_autoStart)
    {
        QDir().mkpath(userDir);
        const QString content = QStringLiteral("[Desktop Entry]\n"
                                               "Type=Application\n"
                                               "Name=%1\n"
                                               "Exec=%2\n"
                                               "Icon=remilia-pet\n"
                                               "Terminal=false\n"
                                               "X-GNOME-Autostart-enabled=true\n")
                                    .arg(QString::fromUtf8("\u857E\u7C73\u57C3\u5C14\u684C\u5BA0"), execQuote(execPath));
        QSaveFile f(userFile);
        if (f.open(QIODevice::WriteOnly))
        {
            f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ReadGroup | QFileDevice::ReadOther);
            f.write(content.toUtf8());
            f.commit();
        }
    }
    else if (systemFile)
    {
        // 用户级同名单文件优先级高于 /etc/xdg，Hidden=true 可覆盖并禁用系统级自启
        QDir().mkpath(userDir);
        QSaveFile f(userFile);
        if (f.open(QIODevice::WriteOnly))
        {
            f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ReadGroup | QFileDevice::ReadOther);
            // Hidden=true 覆盖项仍写入有效 Exec，兼容会校验必需键的实现
            f.write(QStringLiteral("[Desktop Entry]\nType=Application\nName=%1\nExec=%2\nHidden=true\n")
                        .arg(QString::fromUtf8("\u857E\u7C73\u57C3\u5C14\u684C\u5BA0"), execQuote(execPath))
                        .toUtf8());
            f.commit();
        }
    }
    else
    {
        QFile::remove(userFile);
    }
#endif
}

void DesktopPet::toggleAutoStart()
{
    setAutoStart(!m_autoStart);
}

void DesktopPet::setAutoStart(bool on)
{
    m_autoStart = on;
    applyAutoStart();
    // 写后回读：注册表写入失败时界面勾选状态不会假装成功
    refreshAutoStartState();
    saveSettings();
}

void DesktopPet::toggleMouseTransparent()
{
    setMouseTransparent(!m_mouseTransparent);
}

void DesktopPet::setMouseTransparent(bool on)
{
    m_mouseTransparent = on;
    applyMouseTransparent();
    saveSettings();
}

void DesktopPet::applyMouseTransparent()
{
    if (m_trayMouseAction)
        m_trayMouseAction->setChecked(m_mouseTransparent);

    // Mouse transparency: cross-platform Qt + platform-native enhancement
    setAttribute(Qt::WA_TransparentForMouseEvents, m_mouseTransparent);

#ifdef Q_OS_WIN
    HWND hwnd = reinterpret_cast<HWND>(winId());
    LONG exStyle = GetWindowLong(hwnd, GWL_EXSTYLE);
    if (m_mouseTransparent)
        SetWindowLong(hwnd, GWL_EXSTYLE, exStyle | WS_EX_TRANSPARENT | WS_EX_LAYERED);
    else
        SetWindowLong(hwnd, GWL_EXSTYLE, exStyle & ~WS_EX_TRANSPARENT);
    SetWindowPos(hwnd, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
#elif defined(Q_OS_MACOS)
    {
        QWindow *win = windowHandle();
        if (win)
        {
            win->setFlag(Qt::WindowTransparentForInput, m_mouseTransparent);
            bool wasVisible = isVisible();
            if (wasVisible)
            {
                hide();
                show();
            }
        }
    }
#elif defined(Q_OS_LINUX)
    {
        QWindow *win = windowHandle();
        if (win)
        {
            win->setFlags(m_mouseTransparent ? (win->flags() | Qt::WindowTransparentForInput) : (win->flags() & ~Qt::WindowTransparentForInput));
        }
    }
#endif
    if (m_trayIcon)
        m_trayIcon->setToolTip(QString::fromUtf8("\u857E\u7C73\u57C3\u5C14\u684C\u5BA0"));
}

void DesktopPet::toggleStayOnTop()
{
    setStayOnTop(!m_stayOnTop);
}

void DesktopPet::setStayOnTop(bool on)
{
    m_stayOnTop = on;
    applyStayOnTop();
    saveSettings();
}

void DesktopPet::applyStayOnTop()
{
#ifdef Q_OS_WIN
    HWND hwnd = reinterpret_cast<HWND>(winId());
    SetWindowPos(hwnd, m_stayOnTop ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
#elif defined(Q_OS_MACOS)
    {
        void *nsview = reinterpret_cast<void *>(winId());
        if (nsview)
        {
            id window = ((id (*)(id, SEL))objc_msgSend)((id)nsview, sel_registerName("window"));
            if (window)
            {
                long level = m_stayOnTop ? (long)CGWindowLevelForKey(kCGOverlayWindowLevelKey) : (long)CGWindowLevelForKey(kCGNormalWindowLevelKey);
                ((void (*)(id, SEL, long))objc_msgSend)(window, sel_registerName("setLevel:"), level);
            }
        }
    }
#else
    const bool wasVisible = isVisible();
    Qt::WindowFlags flags = windowFlags();
    if (m_stayOnTop)
        flags |= Qt::WindowStaysOnTopHint;
    else
        flags &= ~Qt::WindowStaysOnTopHint;
    setWindowFlags(flags);
    if (wasVisible)
        show();
#endif

    auto updateWindowFlag = [this](QWidget *w)
    {
        if (w)
        {
            const bool wasVisible = w->isVisible();
            Qt::WindowFlags wf = w->windowFlags();
            if (m_stayOnTop)
                wf |= Qt::WindowStaysOnTopHint;
            else
                wf &= ~Qt::WindowStaysOnTopHint;
            w->setWindowFlags(wf);
            if (wasVisible)
                w->show();
        }
    };
    updateWindowFlag(m_effectWindow);
    updateWindowFlag(m_timerWindow);
    updateWindowFlag(m_drawingWindow);
    updateWindowFlag(m_volumeWindow);
    updateWindowFlag(m_appearanceWindow);
    updateWindowFlag(m_authorWindow);
    updateWindowFlag(m_resourceWindow);
    updateWindowFlag(m_musicWindow); // 音乐窗独立成功能，仅跟随全局置顶
    applyKeyWindowTop();             // 键位窗口按「置顶模式」规则跟随
}
