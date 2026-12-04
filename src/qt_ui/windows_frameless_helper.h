#pragma once

#include <QObject>
#include <QPointF>
#include <QPointer>

#include <memory>

class QEvent;
class QQuickItem;
class QQuickWindow;
class QWindow;

/// Provides native Windows 10/11 frameless window chrome (preserving
/// WS_THICKFRAME | WS_CAPTION | WS_MAXIMIZEBOX | WS_MINIMIZEBOX | WS_SYSMENU
/// for drop shadows, rounded corners, Aero Snap, and animations) and
/// synchronizes DWMWA_USE_IMMERSIVE_DARK_MODE across all top-level windows.
///
/// Only activates when running on Windows with the "windows" platform plugin;
/// safely no-ops on "offscreen" and non-Windows platforms.
class WindowsFramelessHelper final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool active READ isActive CONSTANT)

public:
    enum HitResult {
        HitClient = 0,
        HitCaption = 1,
        HitLeft = 10,
        HitRight = 11,
        HitTop = 12,
        HitTopLeft = 13,
        HitTopRight = 14,
        HitBottom = 15,
        HitBottomLeft = 16,
        HitBottomRight = 17,
    };
    Q_ENUM(HitResult)

    explicit WindowsFramelessHelper(QObject *parent = nullptr);
    ~WindowsFramelessHelper() override;

    bool isActive() const { return active_; }

    void attachMainWindow(QQuickWindow *window, QQuickItem *titleBar);
    void setDarkMode(bool dark);

    Q_INVOKABLE int hitTestScenePoint(qreal sceneX, qreal sceneY) const;
    Q_INVOKABLE bool isInteractiveAt(qreal sceneX, qreal sceneY) const;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    class NativeFilter;
    friend class NativeFilter;

    void applyFramelessToWindow(QWindow *window);
    void applyDarkModeToWindow(QWindow *window) const;
    void applyDarkModeAllWindows() const;
    bool isInteractiveItemAt(const QQuickItem *item, const QPointF &scenePos) const;
    bool hasBlockingOverlay() const;

    bool active_ = false;
    bool darkMode_ = true;
    QPointer<QQuickWindow> mainWindow_;
    QPointer<QQuickItem> titleBar_;
    std::unique_ptr<NativeFilter> nativeFilter_;
    quintptr styledHwnd_ = 0;
};
