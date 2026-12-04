#ifdef _WIN32
#ifdef WINVER
#undef WINVER
#endif
#define WINVER 0x0A00
#ifdef _WIN32_WINNT
#undef _WIN32_WINNT
#endif
#define _WIN32_WINNT 0x0A00
#endif

#include "windows_frameless_helper.h"

#include <QAbstractNativeEventFilter>
#include <QCoreApplication>
#include <QEvent>
#include <QGuiApplication>
#include <QPlatformSurfaceEvent>
#include <QQuickItem>
#include <QQuickWindow>
#include <QWindow>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <shellapi.h>
#endif

namespace {

bool isEligibleTopLevelWindow(const QWindow *win) {
    if (!win || !win->isTopLevel())
        return false;
    const Qt::WindowType t = win->type();
    return t == Qt::Window || t == Qt::Dialog;
}

bool hasVisibleInteractiveOverlayItem(const QQuickItem *item) {
    if (!item || !item->isVisible() || item->width() <= 0.0 || item->height() <= 0.0)
        return false;
    if (item->acceptedMouseButtons() != Qt::NoButton)
        return true;
    for (const auto *child : item->childItems()) {
        if (hasVisibleInteractiveOverlayItem(child))
            return true;
    }
    return false;
}

} // namespace

#ifdef Q_OS_WIN
class WindowsFramelessHelper::NativeFilter final : public QAbstractNativeEventFilter {
public:
    explicit NativeFilter(WindowsFramelessHelper &owner) : owner_(owner) {}

    bool nativeEventFilter(const QByteArray &eventType, void *message, qintptr *result) override {
        if (eventType != "windows_generic_MSG" || !message || !result)
            return false;

        auto *msg = static_cast<MSG *>(message);
        const auto hwnd = reinterpret_cast<HWND>(msg->hwnd);
        if (!hwnd || !owner_.mainWindow_ || !owner_.mainWindow_->handle())
            return false;

        const auto mainHwnd = reinterpret_cast<HWND>(owner_.mainWindow_->winId());
        if (hwnd != mainHwnd)
            return false;

        switch (msg->message) {
        case WM_NCCALCSIZE: {
            if (msg->wParam != TRUE) {
                *result = 0;
                return true;
            }

            auto *params = reinterpret_cast<NCCALCSIZE_PARAMS *>(msg->lParam);
            RECT &clientRect = params->rgrc[0];

            if (IsZoomed(hwnd)) {
                const UINT dpi = GetDpiForWindow(hwnd);
                const int frameX = GetSystemMetricsForDpi(SM_CXFRAME, dpi)
                                 + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
                const int frameY = GetSystemMetricsForDpi(SM_CYFRAME, dpi)
                                 + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
                clientRect.left += frameX;
                clientRect.right -= frameX;
                clientRect.top += frameY;
                clientRect.bottom -= frameY;

                HMONITOR monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
                MONITORINFO mi{};
                mi.cbSize = sizeof(mi);
                if (monitor && GetMonitorInfoW(monitor, &mi) && EqualRect(&mi.rcMonitor, &mi.rcWork)) {
                    APPBARDATA abd{};
                    abd.cbSize = sizeof(abd);
                    const UINT state = static_cast<UINT>(SHAppBarMessage(ABM_GETSTATE, &abd));
                    if (state & ABS_AUTOHIDE) {
                        for (const UINT edge : {UINT(ABE_LEFT), UINT(ABE_TOP), UINT(ABE_RIGHT), UINT(ABE_BOTTOM)}) {
                            abd.uEdge = edge;
                            if (SHAppBarMessage(ABM_GETAUTOHIDEBAR, &abd)) {
                                if (edge == ABE_LEFT) clientRect.left += 1;
                                else if (edge == ABE_TOP) clientRect.top += 1;
                                else if (edge == ABE_RIGHT) clientRect.right -= 1;
                                else if (edge == ABE_BOTTOM) clientRect.bottom -= 1;
                            }
                        }
                    }
                }
            }
            *result = 0;
            return true;
        }

        case WM_NCHITTEST: {
            const int screenX = GET_X_LPARAM(msg->lParam);
            const int screenY = GET_Y_LPARAM(msg->lParam);

            RECT winRect{};
            if (!GetWindowRect(hwnd, &winRect))
                return false;
            if (screenX < winRect.left || screenX >= winRect.right ||
                screenY < winRect.top || screenY >= winRect.bottom) {
                return false;
            }

            const bool maximized = IsZoomed(hwnd) != FALSE;
            const UINT dpi = GetDpiForWindow(hwnd);
            const double scale = dpi > 0 ? (dpi / 96.0) : 1.0;

            if (!maximized) {
                const int borderX = qMax(4, qRound(6.0 * scale));
                const int borderTop = qMax(3, qRound(4.0 * scale));
                const int borderBottom = qMax(4, qRound(6.0 * scale));

                const bool onLeft = (screenX - winRect.left) < borderX;
                const bool onRight = (winRect.right - screenX) <= borderX;
                const bool onTop = (screenY - winRect.top) < borderTop;
                const bool onBottom = (winRect.bottom - screenY) <= borderBottom;

                if (onTop && onLeft) { *result = HTTOPLEFT; return true; }
                if (onTop && onRight) { *result = HTTOPRIGHT; return true; }
                if (onBottom && onLeft) { *result = HTBOTTOMLEFT; return true; }
                if (onBottom && onRight) { *result = HTBOTTOMRIGHT; return true; }
                if (onLeft) { *result = HTLEFT; return true; }
                if (onRight) { *result = HTRIGHT; return true; }
                if (onTop) { *result = HTTOP; return true; }
                if (onBottom) { *result = HTBOTTOM; return true; }
            }

            POINT clientOrigin{0, 0};
            ClientToScreen(hwnd, &clientOrigin);
            RECT clientRect{};
            GetClientRect(hwnd, &clientRect);
            const qreal dpr = owner_.mainWindow_->devicePixelRatio() > 0.0
                ? owner_.mainWindow_->devicePixelRatio() : scale;
            const qreal scaleX = (owner_.mainWindow_->width() > 0 && clientRect.right > 0)
                ? (static_cast<qreal>(owner_.mainWindow_->width()) / clientRect.right)
                : (1.0 / dpr);
            const qreal scaleY = (owner_.mainWindow_->height() > 0 && clientRect.bottom > 0)
                ? (static_cast<qreal>(owner_.mainWindow_->height()) / clientRect.bottom)
                : (1.0 / dpr);

            const qreal sceneX = (screenX - clientOrigin.x) * scaleX;
            const qreal sceneY = (screenY - clientOrigin.y) * scaleY;

            const int hit = owner_.hitTestScenePoint(sceneX, sceneY);
            *result = (hit == WindowsFramelessHelper::HitCaption) ? HTCAPTION : HTCLIENT;
            return true;
        }

        default:
            return false;
        }
    }

private:
    WindowsFramelessHelper &owner_;
};
#else
class WindowsFramelessHelper::NativeFilter final : public QAbstractNativeEventFilter {
public:
    explicit NativeFilter(WindowsFramelessHelper &) {}
    bool nativeEventFilter(const QByteArray &, void *, qintptr *) override { return false; }
};
#endif

WindowsFramelessHelper::WindowsFramelessHelper(QObject *parent)
    : QObject(parent) {
#ifdef Q_OS_WIN
    if (QGuiApplication::platformName() == QStringLiteral("windows")) {
        active_ = true;
        nativeFilter_ = std::make_unique<NativeFilter>(*this);
        if (auto *app = QGuiApplication::instance()) {
            app->installEventFilter(this);
            app->installNativeEventFilter(nativeFilter_.get());
        }
    }
#endif
}

WindowsFramelessHelper::~WindowsFramelessHelper() {
#ifdef Q_OS_WIN
    if (active_) {
        if (auto *app = QGuiApplication::instance()) {
            if (nativeFilter_)
                app->removeNativeEventFilter(nativeFilter_.get());
            app->removeEventFilter(this);
        }
    }
#endif
}

void WindowsFramelessHelper::attachMainWindow(QQuickWindow *window, QQuickItem *titleBar) {
    mainWindow_ = window;
    titleBar_ = titleBar;

    if (!active_ || !mainWindow_)
        return;

    if (mainWindow_->handle()) {
        applyFramelessToWindow(mainWindow_);
        applyDarkModeToWindow(mainWindow_);
    }
}

void WindowsFramelessHelper::setDarkMode(bool dark) {
    darkMode_ = dark;
    if (active_)
        applyDarkModeAllWindows();
}

bool WindowsFramelessHelper::eventFilter(QObject *watched, QEvent *event) {
    if (!active_)
        return QObject::eventFilter(watched, event);

    auto *win = qobject_cast<QWindow *>(watched);
    if (!win || !isEligibleTopLevelWindow(win))
        return QObject::eventFilter(watched, event);

    bool surfaceCreated = false;
    if (event->type() == QEvent::PlatformSurface) {
        const auto *surfaceEvent = static_cast<QPlatformSurfaceEvent *>(event);
        surfaceCreated = (surfaceEvent->surfaceEventType() == QPlatformSurfaceEvent::SurfaceCreated);
    }

    if (surfaceCreated || event->type() == QEvent::WinIdChange || event->type() == QEvent::Show) {
        if (win->handle()) {
            applyDarkModeToWindow(win);
            if (win == mainWindow_ || (mainWindow_.isNull() && win->objectName() == QStringLiteral("mainWindow"))) {
                if (mainWindow_.isNull()) {
                    if (auto *qw = qobject_cast<QQuickWindow *>(win))
                        mainWindow_ = qw;
                }
                applyFramelessToWindow(win);
            }
        }
    }
    return QObject::eventFilter(watched, event);
}

void WindowsFramelessHelper::applyFramelessToWindow(QWindow *window) {
#ifdef Q_OS_WIN
    if (!active_ || !window || !window->handle())
        return;

    const auto hwnd = reinterpret_cast<HWND>(window->winId());
    if (!hwnd)
        return;

    const auto hwndKey = reinterpret_cast<quintptr>(hwnd);
    LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    constexpr LONG_PTR kRequiredStyle =
        WS_THICKFRAME | WS_CAPTION | WS_MAXIMIZEBOX | WS_MINIMIZEBOX | WS_SYSMENU;

    RECT wr{};
    POINT clientOrigin{0, 0};
    const bool hasRect = !IsZoomed(hwnd) && GetWindowRect(hwnd, &wr) && ClientToScreen(hwnd, &clientOrigin);
    const bool hasNativeTopFrame = hasRect && (clientOrigin.y - wr.top > 1);
    if (styledHwnd_ == hwndKey && (style & kRequiredStyle) == kRequiredStyle && !hasNativeTopFrame)
        return;
    styledHwnd_ = hwndKey;

    style |= kRequiredStyle;
    SetWindowLongPtrW(hwnd, GWL_STYLE, style);

    const MARGINS margins{0, 0, 1, 0};
    DwmExtendFrameIntoClientArea(hwnd, &margins);

    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                 SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
#else
    Q_UNUSED(window)
#endif
}

void WindowsFramelessHelper::applyDarkModeToWindow(QWindow *window) const {
#ifdef Q_OS_WIN
    if (!active_ || !window || !window->handle() || !isEligibleTopLevelWindow(window))
        return;

    const auto hwnd = reinterpret_cast<HWND>(window->winId());
    if (!hwnd)
        return;

    BOOL useDark = darkMode_ ? TRUE : FALSE;
    constexpr DWORD kDwmwaUseImmersiveDarkMode = 20;
    constexpr DWORD kDwmwaUseImmersiveDarkModeBefore20H1 = 19;
    if (FAILED(DwmSetWindowAttribute(hwnd, kDwmwaUseImmersiveDarkMode, &useDark, sizeof(useDark)))) {
        DwmSetWindowAttribute(hwnd, kDwmwaUseImmersiveDarkModeBefore20H1, &useDark, sizeof(useDark));
    }
#else
    Q_UNUSED(window)
#endif
}

void WindowsFramelessHelper::applyDarkModeAllWindows() const {
    for (QWindow *win : QGuiApplication::topLevelWindows()) {
        if (win && win->handle())
            applyDarkModeToWindow(win);
    }
}

bool WindowsFramelessHelper::hasBlockingOverlay() const {
    if (titleBar_ && titleBar_->property("hasOpenPopup").toBool())
        return true;

    if (!mainWindow_ || !mainWindow_->contentItem())
        return false;

    const QQuickItem *rootItem = mainWindow_->contentItem()->parentItem();
    if (!rootItem)
        return false;

    for (const auto *sibling : rootItem->childItems()) {
        if (!sibling->inherits("QQuickOverlay"))
            continue;
        for (const auto *overlayChild : sibling->childItems()) {
            if (hasVisibleInteractiveOverlayItem(overlayChild))
                return true;
        }
    }
    return false;
}

bool WindowsFramelessHelper::isInteractiveItemAt(const QQuickItem *item, const QPointF &scenePos) const {
    if (!item || !item->isVisible() || !item->isEnabled())
        return false;
    if (item->width() <= 0.0 || item->height() <= 0.0)
        return false;

    const QPointF localPos = item->mapFromScene(scenePos);
    const bool inside = localPos.x() >= 0.0 && localPos.x() < item->width()
                     && localPos.y() >= 0.0 && localPos.y() < item->height();

    // Check children in reverse order (front-most first).
    const auto children = item->childItems();
    for (int i = children.size() - 1; i >= 0; --i) {
        if (isInteractiveItemAt(children.at(i), scenePos))
            return true;
    }

    if (!inside)
        return false;

    if (item == titleBar_.data())
        return false;

    if (item->property("framelessNonInteractive").toBool())
        return false;

    if (item->property("framelessInteractive").toBool())
        return true;

    // Interactive controls (MenuBarItem, Button, MouseArea, etc.) accept mouse buttons.
    if (item->acceptedMouseButtons() != Qt::NoButton)
        return true;

    return false;
}

bool WindowsFramelessHelper::isInteractiveAt(qreal sceneX, qreal sceneY) const {
    if (!titleBar_)
        return false;
    return isInteractiveItemAt(titleBar_, QPointF(sceneX, sceneY));
}

int WindowsFramelessHelper::hitTestScenePoint(qreal sceneX, qreal sceneY) const {
    if (!mainWindow_ || !titleBar_ || !titleBar_->isVisible())
        return HitClient;

    if (hasBlockingOverlay())
        return HitClient;

    const QPointF scenePos(sceneX, sceneY);
    const QPointF local = titleBar_->mapFromScene(scenePos);
    if (local.x() < 0.0 || local.x() >= titleBar_->width()
        || local.y() < 0.0 || local.y() >= titleBar_->height()) {
        return HitClient;
    }

    if (isInteractiveItemAt(titleBar_, scenePos))
        return HitClient;

    return HitCaption;
}
