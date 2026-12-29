// windowbounds.h — 功能侧窗的显示器可用区约束工具
// 所有贴靠/兜底窗口先按锚点（托盘菜单、桌宠中心等）选屏，再把窗口钳位到该屏
// 的 availableGeometry（不含任务栏/停靠栏），避免窗口越界、跨屏或落到不可见区域。
#pragma once

#include <QGuiApplication>
#include <QPoint>
#include <QRect>
#include <QScreen>
#include <QSize>
#include <QWidget>

namespace WindowBounds
{
// 选择锚点所在屏幕；锚点无对应屏幕时回退 fallback 所在屏 / 主屏。
inline QScreen *screenFor(const QRect &anchor, const QWidget *fallback = nullptr)
{
    if (anchor.isValid())
    {
        if (QScreen *sc = QGuiApplication::screenAt(anchor.center()))
            return sc;
    }
    if (fallback)
    {
        if (QScreen *sc = fallback->screen())
            return sc;
    }
    return QGuiApplication::primaryScreen();
}

inline QRect availableFor(const QRect &anchor, const QWidget *fallback = nullptr)
{
    if (QScreen *sc = screenFor(anchor, fallback))
        return sc->availableGeometry();
    return QRect();
}

// 把窗口左上角钳位到可用区；窗口比可用区更大时贴住可用区左上角，不产生负坐标。
inline QPoint clampedTopLeft(const QSize &size, const QPoint &desired, const QRect &avail)
{
    if (!avail.isValid())
        return desired;
    const int maxX = avail.x() + qMax(0, avail.width() - size.width());
    const int maxY = avail.y() + qMax(0, avail.height() - size.height());
    return QPoint(qBound(avail.x(), desired.x(), maxX), qBound(avail.y(), desired.y(), maxY));
}

inline QPoint clampedTopLeft(const QSize &size, const QPoint &desired, const QRect &anchor, const QWidget *fallback)
{
    return clampedTopLeft(size, desired, availableFor(anchor, fallback));
}

// 放在锚点右侧、垂直居中；右侧放不下改放左侧；最终按可用区钳位。
inline QPoint beside(const QSize &size, const QRect &anchor, const QRect &avail, int gap = 10)
{
    int x = anchor.x() + anchor.width() + gap;
    int y = anchor.y() + (anchor.height() - size.height()) / 2;
    if (avail.isValid() && x + size.width() > avail.x() + avail.width())
        x = anchor.x() - size.width() - gap;
    return clampedTopLeft(size, QPoint(x, y), avail);
}

// 居中放在锚点上方；上方放不下改放下方；最终按可用区钳位。
inline QPoint centeredAbove(const QSize &size, const QRect &anchor, const QRect &avail, int gap = 10)
{
    int x = anchor.x() + (anchor.width() - size.width()) / 2;
    int y = anchor.y() - size.height() - gap;
    if (avail.isValid() && y < avail.y())
        y = anchor.y() + anchor.height() + gap;
    return clampedTopLeft(size, QPoint(x, y), avail);
}

// 等比缩小布局倍率，使 baseW×baseH 按倍率缩放后的窗口不超出可用区（预留 margin 边距）。
inline float fitScale(float requested, float baseW, float baseH, const QRect &avail, int margin = 16, float minScale = 0.3f)
{
    if (!avail.isValid() || baseW <= 0.0f || baseH <= 0.0f)
        return requested;
    const float maxByW = static_cast<float>(qMax(1, avail.width() - margin * 2)) / baseW;
    const float maxByH = static_cast<float>(qMax(1, avail.height() - margin * 2)) / baseH;
    return qMax(minScale, qMin(requested, qMin(maxByW, maxByH)));
}

// 按原生宽高比缩放图片；先受 desiredWidth 约束，再受 maxBox（可为空）的宽/高约束。
inline QSize fitAspect(const QSize &native, int desiredWidth, const QSize &maxBox, int minSide = 20)
{
    if (native.width() <= 0 || native.height() <= 0)
        return QSize(minSide, minSide);
    int sw = qMax(minSide, desiredWidth);
    int sh = qMax(minSide, static_cast<int>(sw * native.height() / native.width()));
    if (maxBox.width() > 0 && sw > maxBox.width())
    {
        sw = maxBox.width();
        sh = qMax(minSide, static_cast<int>(sw * native.height() / native.width()));
    }
    if (maxBox.height() > 0 && sh > maxBox.height())
    {
        sh = maxBox.height();
        sw = qMax(minSide, static_cast<int>(sh * native.width() / native.height()));
    }
    return QSize(sw, sh);
}

// 图片窗中可用于图片本身的最大宽高（扣除窗口 padding 与屏幕边距）。
inline QSize imageBox(const QRect &avail, int pad, int margin = 12)
{
    if (!avail.isValid())
        return QSize();
    return QSize(qMax(20, avail.width() - pad * 2 - margin * 2), qMax(20, avail.height() - pad * 2 - margin * 2));
}
} // namespace WindowBounds
