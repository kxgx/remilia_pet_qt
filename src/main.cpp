// main.cpp — 程序入口
// 初始化 QApplication（组织名/应用名/图标），创建并显示桌面宠物主窗口，进入事件循环。
#include <QApplication>
#include <QIcon>
#include "petwindow.h"
#ifdef Q_OS_MACOS
#include <objc/objc.h>
#include <objc/message.h>
#endif

int main(int argc, char *argv[])
{
    qputenv("QT_ENABLE_HIGHDPI_SCALING", "0");
    QApplication app(argc, argv);
    app.setOrganizationName("RemiliaPet");
    app.setApplicationName("RemiliaPet");
    qputenv("QT_QPA_PLATFORM_PLUGIN_PATH",
            (QCoreApplication::applicationDirPath() + "/platforms").toUtf8());
    app.addLibraryPath(QApplication::applicationDirPath());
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

    DesktopPet pet;
    return app.exec();
}
