// petwindow.h — 桌面宠物主窗口 DesktopPet
// 核心：GIF 状态机（idle/click/drag/sleep/result）、托盘菜单、设置保存、
// 抽卡/计时/画画/音量/作者声明/资源替换等功能入口，以及资源覆盖目录的加载、文件监听与即时重载。
// 各功能侧窗类（DrawEffectWindow/DrawingEffectWindow/TimerWindow 等）定义在对应 cpp 中。
#pragma once

#include <QLabel>
#include <QMovie>
#include <QTimer>
#include "audioplayer.h"
#include <QSystemTrayIcon>
#include <QMap>
#include <QPoint>
#include <QRect>
#include <QSize>
#include <QPointer>

// Forward declarations
class DrawEffectWindow;
class DrawingEffectWindow;
class TimerWindow;
class VolumeSliderWindow;
class AppearanceWindow;
class AuthorWindow;
class ResourceWindow;
class KeyDisplayWindow;
class GamepadWindow;
class GamepadKeyWindow;
class MusicWindow;
class QFileSystemWatcher;
class QMenu;
class QScreen;
class QEvent;

namespace Cli
{
struct Command;
struct Result;
} // namespace Cli

class DesktopPet : public QLabel
{
    Q_OBJECT

    friend class DrawEffectWindow;
    friend class DrawingEffectWindow;
    friend class TimerWindow;
    friend class VolumeSliderWindow;
    friend class AppearanceWindow;
    friend class AuthorWindow;
    friend class ResourceWindow;
    friend class KeyDisplayWindow;
    friend class GamepadWindow;
    friend class GamepadKeyWindow;
    friend class MusicWindow;

    public:
    enum State
    {
        Idle,
        Click,
        Drag,
        Sleep,
        Result
    };

    explicit DesktopPet(QWidget *parent = nullptr);
    ~DesktopPet() override;

    // Called by side windows
    void onDrawEffectFinished();
    void setGlobalVolume(int vol);

    float scaleFactor() const
    {
        return m_scale;
    }
    int globalVolume() const
    {
        return m_volume;
    }
    int petOpacity() const
    {
        return m_petOpacity;
    }
    int colorHue() const
    {
        return m_colorHue;
    }
    int colorSaturation() const
    {
        return m_colorSaturation;
    }
    int colorBrightness() const
    {
        return m_colorBrightness;
    }
    bool colorAffectsPet() const
    {
        return m_colorAffectsPet;
    }
    // 外观调节（实时生效；取值范围在实现内钳位）
    // 透明度为全局透明度：作用于桌宠与全部功能侧窗（菜单/对话框除外）
    void setPetOpacity(int percent);
    void setGlobalColor(int hue, int saturation, int brightness);
    // 颜色调节默认作用于功能侧窗；开启后额外作用于桌宠
    void setColorAffectsPet(bool on);
    void updateSideWindowPositions();

    // Re-apply resource overrides after files changed in the in-app file manager
    void applyResourceChanges();
    // Debounced entry: file-manager signals and external watcher events both route here,
    // so bursts of changes coalesce into a single applyResourceChanges().
    void scheduleResourceReload();
    // 编号资源数量（1..N 连续）：内置 QRC + 覆盖目录都算，新增编号文件即可被抽到
    int numberedResourceCount(const QString &dir, const QString &base, const QString &ext) const;
    // 键位显示：全局键盘钩子回调入口（由 petwindow.cpp 的自由函数 desktopPetHandleGlobalKey 调用）
    void onGlobalKey(const QString &text);
    // 终端命令入口：由主实例的本地命令服务调用
    Cli::Result executeCliCommand(const Cli::Command &command);

    protected:
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

    private slots:
    void checkIdle();
    void onResourceWatchChanged(const QString &path);
    void onScreenGeometryChanged();
    void pollGamepadState();
    void pollMediaInfo();

    private:
    void setState(State state);
    void manualPaintFrame(int frame);
    void applyScale();
    void applyScaleGeometry();
    void applyScaleRender();
    void resetScale();
    void playSound(const QString &file, bool override = true);
    void closeOtherSideWindows();
    void preloadNativeSizes();

    // Feature starters
    void startDrawCard();
    void startTimerFeature();
    void startDrawingFeature();
    void startVolumeFeature();
    void startAppearanceFeature();
    void startAppearanceFeatureAt(const QRect &trayAnchor);
    void startAuthorFeature();
    void startResourceFeature();
    void toggleStayOnTop();
    void setStayOnTop(bool on);
    void resetPosition();
    void setScalePercent(int percent);
    void setMouseTransparent(bool on);
    void setAutoStart(bool on);
    void saveSettings();
    void loadSettings();
    void loadOverrides();
    void refreshOverrides();
    void setupTrayIcon();
    // 全局透明度：托盘菜单与功能侧窗/菜单的兜底调节
    void applyWindowOpacity(QWidget *window) const;
    void applyGlobalOpacity();
    void syncTrayOpacityActions();
    // 全局颜色：默认作用于功能侧窗；桌宠由 m_colorAffectsPet 单独控制
    void applyColorToWindow(QWidget *window);
    void applyGlobalColor();

    // Drawing feature steps
    void drawingStep2Idle();
    void drawingStep3Result();
    void drawingStep4ShowWindow();

    // Resource override
    QString resolveResourcePath(const QString &qrcPath) const;

    // State
    State m_state = Idle;
    float m_scale = 1.0f;
    float m_minScale = 0.3f; // 最小可见缩放
    float m_maxScale = 3.0f;
    QSize m_maxNativeSize;
    QMap<State, QSize> m_nativeSizes;
    QSize m_currentTargetSize;

    // GIF
    QMovie *m_movie = nullptr;

    // Interaction
    bool m_dragging = false;
    QPoint m_dragStart;
    int m_idleCounter = 0;
    bool m_isDrawingCard = false;

    // Audio — miniaudio directly uses WASAPI/PulseAudio/ALSA/CoreAudio
    int m_volume = 80;
    QMap<QString, AudioPlayer *> m_sounds;
    void preloadSounds();
    void reloadSounds();
    QString resolveSoundSource(const QString &fileName) const;

    // 外观调节：全局透明度（20–100，作用于桌宠与全部功能侧窗）+ 全局颜色（作用于所有宠物帧）
    int m_petOpacity = 100;
    int m_colorHue = 0;
    int m_colorSaturation = 100;
    int m_colorBrightness = 100;
    bool m_colorAffectsPet = false; // 默认不包含桌宠；可在外观侧窗勾选

    // Idle timer
    QTimer *m_idleTimer = nullptr;
    QTimer *m_scaleTimer = nullptr;
    QTimer *m_scaleSaveTimer = nullptr; // 滚轮缩放防抖保存（500ms，避免每事件 sync QSettings）
    QTimer *m_autoSaveTimer = nullptr;

    // Tray
    QSystemTrayIcon *m_trayIcon = nullptr;
    QMenu *m_trayMenu = nullptr;
    QMenu *m_trayOpacityMenu = nullptr;
    QRect m_trayMenuRect;     // 托盘一级菜单隐藏前缓存的几何（triggered 时菜单已隐藏）
    QRect m_trayLookMenuRect; // 托盘「外观与内容」二级菜单隐藏前缓存的几何

    // Stay on top
    bool m_stayOnTop = true;
    bool m_mouseTransparent = false;
    void toggleMouseTransparent();
    void applyMouseTransparent();
    void applyStayOnTop();
    // 登录时自启（Windows：HKCU Run，用户级，无需管理员）
    bool m_autoStart = false;
    QAction *m_trayAutoStartAction = nullptr;
    void refreshAutoStartState();
    void applyAutoStart();
    void toggleAutoStart();
    QAction *m_trayMouseAction = nullptr;
    QString m_fontFamily;
    int m_fontSize = -1;
    bool m_fontBold = true;
    QFont m_systemDefaultFont;
    void applyFontPreference();
    QString menuStylesheet(int fs, int pv, int ph, int mv, int mh, int br, int ibr, int mp, int bw, int smv, int smh);

    // Side windows (QPointer auto-nulls when widget is deleted)
    QPointer<QWidget> m_effectWindow;
    QPointer<QWidget> m_timerWindow;
    QPointer<QWidget> m_drawingWindow;
    QPointer<QWidget> m_volumeWindow;
    QPointer<QWidget> m_appearanceWindow;
    bool m_closing = false;
    QPointer<QWidget> m_authorWindow;
    QPointer<QWidget> m_resourceWindow;

    // Paths
    QString m_audioDir;
    QString m_cardsDir;
    QString m_drawingDir;

    // Resource overrides (directory-based): resourceKey -> absoluteFilePath
    QString m_resourceDir;
    QMap<QString, QString> m_resourceOverrides;

    // 键位显示
    bool m_keyDisplayEnabled = false;
    bool m_keyDisplayOnTop = true; // 独立置顶开关：仅全局置顶关闭时生效，开启时键位窗口单独保持置顶
    QPointer<QWidget> m_keyWindow;
    QAction *m_trayKeyAction = nullptr;
    QAction *m_trayKeyTopAction = nullptr;
    QTimer *m_linuxKeyPollTimer = nullptr;
    void toggleKeyDisplay();
    void toggleKeyDisplayOnTop();
    void applyKeyDisplay();
    void applyKeyWindowTop();
    void startGlobalKeyHook();

    // Windows 扩展功能：手柄键位显示跟随「键位显示」；音乐信息显示为独立开关
    QPointer<QWidget> m_gamepadWindow;    // 手柄图
    QPointer<QWidget> m_gamepadKeyWindow; // 手柄按键文字气泡（独立窗口）
    QPointer<QWidget> m_musicWindow;
    QTimer *m_gamepadPollTimer = nullptr;  // 手柄轮询 30ms（XInput/DI 均轻量）
    QTimer *m_musicPollTimer = nullptr;    // SMTC 音乐信息轮询 800ms
    bool m_gamepadAnnounceChecked = false; // 开启后无手柄时是否已提示过"手柄未连接"
    bool m_musicInfoEnabled = false;       // 音乐信息显示独立开关
    bool m_musicInfoPersistent = false;    // true=常驻（暂停也显示）；false=非常驻（暂停超时隐藏）
    QAction *m_trayMusicAction = nullptr;
    QAction *m_trayMusicPersistentAction = nullptr;
    QTimer *m_musicPauseTimer = nullptr; // 非常驻：暂停后的隐藏倒计时
    bool m_musicPauseExpired = false;
    void toggleMusicInfo();
    void toggleMusicPersistent();
    void applyMusicInfo();

    // 相对位置：按屏幕可用区域的比例保存/恢复，分辨率变化时实时重算保持相对位置不变
    double m_rightRatio = -1.0;
    double m_yRatio = -1.0;
    QString m_screenName;
    QTimer *m_screenMoveTimer = nullptr;
    void startScreenTracking();
    void applyRelativePosition();

    // 显示器常驻：空 = 自动跟随当前屏幕；否则为 QScreen::name()（无名屏为 #序号）
    QString m_pinnedScreen;
    QMenu *m_trayScreenMenu = nullptr;
    QScreen *pinnedScreenOrNull() const;
    void populateScreenMenu(QMenu *menu);
    void setPinnedScreen(const QString &key);

    // Watches the resource directories so external changes apply immediately too
    QFileSystemWatcher *m_resourceWatcher = nullptr;
    QTimer *m_resourceWatchTimer = nullptr;
    void startResourceWatcher();
    void syncResourceWatcher();
};
