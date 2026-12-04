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

#include "viewmodels/document_vm.h"
#include "viewmodels/edit_box_vm.h"
#include "viewmodels/preferences_vm.h"
#include "viewmodels/theme_vm.h"
#include "viewmodels/translation_service.h"
#include "viewmodels/undo_manager.h"
#include "viewmodels/video_vm.h"
#include "windows_frameless_helper.h"
#include "stage17a_attachments_test.h"

#include <QColor>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QIcon>
#include <QImage>
#include <QMetaObject>
#include <QMetaProperty>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlExpression>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScreen>
#include <QSvgRenderer>
#include <QUrl>
#include <QtTest/QTest>

#include <cmath>
#include <vector>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>
#endif

namespace {
using namespace stage17a_attachments_test;

#define CHECK(condition, message) do { if (!(condition)) { \
    qCritical() << "Stage 34:" << __LINE__ << message; return 1; \
} } while (false)

double luminance(const QColor &color) {
    const auto linear = [](double channel) {
        return channel <= 0.04045 ? channel / 12.92 : std::pow((channel + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * linear(color.redF()) + 0.7152 * linear(color.greenF()) + 0.0722 * linear(color.blueF());
}

double contrast(const QColor &a, const QColor &b) {
    const double first = luminance(a), second = luminance(b);
    return (qMax(first, second) + 0.05) / (qMin(first, second) + 0.05);
}

QString iconSourceString(const QQuickItem *btn) {
    if (!btn) return {};
    const QVariant iconVar = btn->property("icon");
    const auto *mo = QMetaType(iconVar.metaType()).metaObject();
    if (!mo) return {};
    const int propIdx = mo->indexOfProperty("source");
    if (propIdx < 0) return {};
    return mo->property(propIdx).readOnGadget(iconVar.constData()).toUrl().toString();
}

bool hasNonTransparentPixels(const QImage &img) {
    if (img.isNull()) return false;
    const QImage rgba = img.convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < rgba.height(); ++y) {
        const auto *row = reinterpret_cast<const QRgb *>(rgba.constScanLine(y));
        for (int x = 0; x < rgba.width(); ++x) {
            if (qAlpha(row[x]) > 0)
                return true;
        }
    }
    return false;
}

void collectMenuBarItems(QQuickItem *root, QList<QQuickItem *> &out) {
    if (!root) return;
    for (auto *child : root->childItems()) {
        if (child->isVisible() && child->width() > 0 && child->height() > 0 &&
            child->inherits("QQuickMenuBarItem")) {
            out.append(child);
        } else {
            collectMenuBarItems(child, out);
        }
    }
}

#ifdef Q_OS_WIN
struct PeIconAudit {
    int groupIcons = 0;
    int icons = 0;
};

BOOL CALLBACK enumGroupIconProc(HMODULE, LPCWSTR, LPWSTR, LONG_PTR lParam) {
    auto *audit = reinterpret_cast<PeIconAudit *>(lParam);
    ++audit->groupIcons;
    return TRUE;
}

BOOL CALLBACK enumIconProc(HMODULE, LPCWSTR, LPWSTR, LONG_PTR lParam) {
    auto *audit = reinterpret_cast<PeIconAudit *>(lParam);
    ++audit->icons;
    return TRUE;
}

bool verifyExeIconResource(const QString &exePath, PeIconAudit &audit) {
    const std::wstring wpath = QDir::toNativeSeparators(exePath).toStdWString();
    HMODULE mod = LoadLibraryExW(wpath.c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (!mod)
        return false;
    EnumResourceNamesW(mod, RT_GROUP_ICON, enumGroupIconProc, reinterpret_cast<LONG_PTR>(&audit));
    EnumResourceNamesW(mod, RT_ICON, enumIconProc, reinterpret_cast<LONG_PTR>(&audit));
    FreeLibrary(mod);
    return true;
}

LRESULT sendNcHitTest(HWND hwnd, QQuickWindow *win, const QPointF &scenePt) {
    POINT origin{0, 0};
    ClientToScreen(hwnd, &origin);
    RECT clientRect{};
    GetClientRect(hwnd, &clientRect);
    const qreal scaleX = (win->width() > 0 && clientRect.right > 0)
        ? (static_cast<qreal>(clientRect.right) / win->width()) : win->devicePixelRatio();
    const qreal scaleY = (win->height() > 0 && clientRect.bottom > 0)
        ? (static_cast<qreal>(clientRect.bottom) / win->height()) : win->devicePixelRatio();
    const int sx = origin.x + qRound(scenePt.x() * scaleX);
    const int sy = origin.y + qRound(scenePt.y() * scaleY);
    return SendMessageW(hwnd, WM_NCHITTEST, 0, MAKELPARAM(sx, sy));
}

bool checkFramelessNonClientMetrics(HWND hwnd, const char *phase, int &outTopInset, int &outLeftInset) {
    RECT wr{};
    POINT pt{0, 0};
    if (!GetWindowRect(hwnd, &wr) || !ClientToScreen(hwnd, &pt))
        return false;
    outTopInset = pt.y - wr.top;
    outLeftInset = pt.x - wr.left;
    const bool zoomed = IsZoomed(hwnd) != FALSE;
    qInfo() << "Stage 34 Win32 frame" << phase << "zoomed=" << zoomed
            << "wr=(" << wr.left << wr.top << wr.right << wr.bottom << ")"
            << "clientOrigin=(" << pt.x << pt.y << ")"
            << "topInset=" << outTopInset << "leftInset=" << outLeftInset;
    if (!zoomed)
        return outTopInset >= 0 && outTopInset <= 1;

    // When maximized, wr extends off-screen by SM_CYFRAME + SM_CXPADDEDBORDER,
    // while WM_NCCALCSIZE insets clientOrigin to the monitor work-area top.
    HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!mon || !GetMonitorInfoW(mon, &mi))
        return false;
    const UINT dpi = GetDpiForWindow(hwnd);
    const int expectedFrameY = GetSystemMetricsForDpi(SM_CYFRAME, dpi)
                             + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
    return qAbs(pt.y - mi.rcWork.top) <= 2 && qAbs(outTopInset - expectedFrameY) <= 2;
}

bool saveFullWindowScreenGrab(QQuickWindow *win, HWND hwnd, const QString &path) {
    QScreen *scr = win->screen() ? win->screen() : QGuiApplication::primaryScreen();
    if (!scr) return false;
    RECT wr{};
    if (!GetWindowRect(hwnd, &wr)) return false;
    const qreal dpr = scr->devicePixelRatio() > 0.0 ? scr->devicePixelRatio() : 1.0;
    const QPixmap full = scr->grabWindow(0);
    if (full.isNull()) return false;
    const QRect scrGeo = scr->geometry();
    const int scrPhysX = qRound(scrGeo.x() * dpr);
    const int scrPhysY = qRound(scrGeo.y() * dpr);
    const QRect cropRect(wr.left - scrPhysX, wr.top - scrPhysY,
                         wr.right - wr.left, wr.bottom - wr.top);
    const QRect bounded = cropRect.intersected(QRect(0, 0, full.width(), full.height()));
    if (bounded.isEmpty()) return false;
    return full.copy(bounded).save(path);
}
#endif

} // namespace

int runStage34IntegrationTest(QQmlApplicationEngine &engine) {
    auto *ctx = engine.rootContext();
    const auto vm = [&](const char *name) { return object(ctx->contextProperty(QLatin1String(name))); };
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
    auto *prefs = qobject_cast<PreferencesViewModel *>(vm("preferencesVM"));
    auto *i18n = qobject_cast<TranslationService *>(vm("i18n"));
    auto *theme = qobject_cast<ThemeViewModel *>(vm("themeVM"));
    auto *document = qobject_cast<DocumentViewModel *>(vm("documentVM"));
    auto *editBox = qobject_cast<EditBoxViewModel *>(vm("editBoxVM"));
    auto *undo = qobject_cast<UndoManager *>(vm("undoVM"));
    auto *video = qobject_cast<VideoViewModel *>(vm("videoVM"));
    auto *frameless = qobject_cast<WindowsFramelessHelper *>(vm("framelessHelper"));
    CHECK(window && prefs && i18n && theme && document && editBox && undo && video && frameless,
          "missing VMs, framelessHelper, or main window");
    CHECK(prefs->setOption(QStringLiteral("App/Auto/Load Linked Files"), 0), "cannot disable linked-file prompt");

    // 1. Verify SVG resource & multi-size QGuiApplication::windowIcon().
    QSvgRenderer appSvg(QStringLiteral(":/icons/aegisub_app_icon.svg"));
    CHECK(appSvg.isValid(), ":/icons/aegisub_app_icon.svg failed to load in QSvgRenderer");
    const QIcon appIcon = QGuiApplication::windowIcon();
    CHECK(!appIcon.isNull(), "QGuiApplication::windowIcon() is null");
    const QList<QSize> availSizes = appIcon.availableSizes();
    for (const int sz : {16, 24, 32, 48, 64, 128, 256}) {
        CHECK(availSizes.contains(QSize(sz, sz)),
              "windowIcon missing exact size in availableSizes:" << sz << availSizes);
        const QPixmap pm = appIcon.pixmap(QSize(sz, sz), 1.0);
        CHECK(!pm.isNull() && pm.width() == sz && pm.height() == sz,
              "windowIcon missing or wrong size for:" << sz << pm.size());
        CHECK(hasNonTransparentPixels(pm.toImage()),
              "windowIcon rendered blank image for size:" << sz);
    }

    // Verify official Material Symbols window control icons exist in qrc.
    for (const char *iconPath : {":/icons/minimize.svg", ":/icons/check_box_outline_blank.svg",
                                 ":/icons/filter_none.svg", ":/icons/close.svg"}) {
        QFile f(QString::fromLatin1(iconPath));
        CHECK(f.open(QIODevice::ReadOnly), "missing control icon:" << iconPath);
        const QByteArray svg = f.readAll();
        CHECK(svg.contains("<svg") && svg.contains("0 -960 960 960"), "unexpected SVG:" << iconPath);
    }

#ifdef Q_OS_WIN
    // Verify aegisub-qt.exe embeds RT_GROUP_ICON + 7 RT_ICON resources.
    const QString qtExePath = QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("aegisub-qt.exe"));
    if (QFileInfo::exists(qtExePath)) {
        PeIconAudit audit;
        CHECK(verifyExeIconResource(qtExePath, audit), "failed to inspect PE icon resources in:" << qtExePath);
        qInfo() << "Stage 34 PE icon audit:" << qtExePath << "groups=" << audit.groupIcons << "icons=" << audit.icons;
        CHECK(audit.groupIcons >= 1 && audit.icons >= 7,
              "aegisub-qt.exe missing embedded multi-resolution icon resources:" << audit.groupIcons << audit.icons);
    }
#endif

    // Ensure window is visible and sized to 1000x700.
    window->resize(1000, 700);
    window->show();
    window->requestActivate();
    QTest::qWait(80);
    QCoreApplication::processEvents();

    // 2. Verify MainTitleBar structure, order, icon, MenuBar, title, and buttons.
    auto *titleBar = qobject_cast<QQuickItem *>(object(window->property("menuBar")));
    auto *toolbar = visualItem(window->contentItem(), QStringLiteral("mainToolbar"));
    if (!toolbar) toolbar = qobject_cast<QQuickItem *>(object(window->property("header")));
    CHECK(titleBar && titleBar->objectName() == QStringLiteral("mainTitleBar"),
          "MainTitleBar is not mounted as mainWindow.menuBar");
    CHECK(toolbar, "mainToolbar missing");
    CHECK(titleBar->isVisible() && titleBar->height() >= 30.0 && titleBar->height() <= 36.0,
          "unexpected MainTitleBar height:" << titleBar->height());

    const qreal titleBarBottom = titleBar->mapToScene(QPointF(0, titleBar->height())).y();
    const qreal toolbarTop = toolbar->mapToScene(QPointF(0, 0)).y();
    CHECK(titleBarBottom <= toolbarTop + 1.0,
          "MainTitleBar must sit above MainToolbar:" << titleBarBottom << toolbarTop);

    auto *appIconItem = visualItem(titleBar, QStringLiteral("titleBarAppIcon"));
    auto *menuBar = visualItem(titleBar, QStringLiteral("mainMenuBar"));
    auto *dragArea = visualItem(titleBar, QStringLiteral("titleBarDragArea"));
    auto *titleLabel = visualItem(titleBar, QStringLiteral("titleBarTitleLabel"));
    auto *minBtn = visualItem(titleBar, QStringLiteral("titleBarMinimizeButton"));
    auto *maxBtn = visualItem(titleBar, QStringLiteral("titleBarMaximizeButton"));
    auto *closeBtn = visualItem(titleBar, QStringLiteral("titleBarCloseButton"));
    CHECK(appIconItem && menuBar && dragArea && titleLabel && minBtn && maxBtn && closeBtn,
          "missing required MainTitleBar children");

    CHECK(appIconItem->width() == 18.0 && appIconItem->height() == 18.0,
          "unexpected title bar icon size:" << appIconItem->size());
    CHECK(appIconItem->property("source").toUrl().toString() == QStringLiteral("qrc:/icons/aegisub_app_icon.svg"),
          "unexpected title bar icon source:" << appIconItem->property("source"));
    CHECK(menuBar->property("count").toInt() == 9,
          "expected 9 top-level menus in titleBar menuBar, got:" << menuBar->property("count"));

    // Verify strict horizontal ordering: [Icon] < [MenuBar] < [DragArea] < [Min] < [Max] < [Close]
    const auto leftX = [](QQuickItem *it) { return it->mapToScene(QPointF(0, 0)).x(); };
    const auto rightX = [](QQuickItem *it) { return it->mapToScene(QPointF(it->width(), 0)).x(); };
    CHECK(rightX(appIconItem) < leftX(menuBar), "icon should precede menuBar");
    CHECK(rightX(menuBar) <= leftX(dragArea) + 1.0, "menuBar should precede dragArea");
    CHECK(rightX(dragArea) <= leftX(minBtn) + 1.0, "dragArea should precede minimize button");
    CHECK(rightX(minBtn) <= leftX(maxBtn) + 1.0 && rightX(maxBtn) <= leftX(closeBtn) + 1.0,
          "window control buttons out of order");
    CHECK(qAbs(minBtn->width() - maxBtn->width()) < 0.5 && qAbs(maxBtn->width() - closeBtn->width()) < 0.5,
          "window control buttons should share uniform width");

    // 3. Verify document title & dirty star updates live.
    const QString cleanTitle = titleLabel->property("text").toString();
    CHECK(!cleanTitle.contains(QStringLiteral(" *")) && cleanTitle.contains(QStringLiteral("Aegisub Qt6")),
          "unexpected clean title:" << cleanTitle);
    editBox->setText(QStringLiteral("Stage 34 dirty title check"));
    QCoreApplication::processEvents();
    const QString dirtyTitle = titleLabel->property("text").toString();
    CHECK(document->dirty() && dirtyTitle.contains(QStringLiteral(" *")),
          "dirty star missing from title bar:" << dirtyTitle);

    // 4. Verify close button triggers Main.qml Dirty Guard (never bypasses unsaved confirmation).
    auto *unsavedDialog = window->findChild<QObject *>(QStringLiteral("unsavedDialog"));
    auto *unsavedCancelBtn = window->findChild<QObject *>(QStringLiteral("unsavedCancelButton"));
    CHECK(unsavedDialog && unsavedCancelBtn, "unsavedDialog or cancel button not found");
    CHECK(click(closeBtn), "failed to click titleBarCloseButton");
    CHECK(QTest::qWaitFor([&] { return unsavedDialog->property("visible").toBool(); }, timeout),
          "close button did not trigger Dirty Guard unsavedDialog");
    CHECK(window->isVisible(), "mainWindow closed despite dirty document");

    // While unsavedDialog is open, interactive hit-test must treat the blank drag area as HTCLIENT.
    const QPointF dragCenter = dragArea->mapToScene(QPointF(dragArea->width() * 0.5, dragArea->height() * 0.5));
    CHECK(frameless->hitTestScenePoint(dragCenter.x(), dragCenter.y()) == WindowsFramelessHelper::HitClient,
          "drag area did not yield HitClient while modal dialog is open");

    QMetaObject::invokeMethod(unsavedCancelBtn, "clicked");
    CHECK(QTest::qWaitFor([&] { return !unsavedDialog->property("visible").toBool(); }, timeout),
          "cannot dismiss unsavedDialog");
    undo->undo();
    QCoreApplication::processEvents();
    CHECK(!document->dirty() && !titleLabel->property("text").toString().contains(QStringLiteral(" *")),
          "title star did not clear after undo");

    // 5. Verify hit-test exclusion for all MenuBarItems and window control buttons,
    // and HitCaption for blank draggable titlebar space.
    QList<QQuickItem *> menuItems;
    collectMenuBarItems(menuBar, menuItems);
    CHECK(menuItems.size() == 9, "expected 9 visible MenuBarItem controls, got:" << menuItems.size());
    for (auto *mItem : menuItems) {
        const QPointF pt = mItem->mapToScene(QPointF(mItem->width() * 0.5, mItem->height() * 0.5));
        CHECK(frameless->isInteractiveAt(pt.x(), pt.y()) &&
              frameless->hitTestScenePoint(pt.x(), pt.y()) == WindowsFramelessHelper::HitClient,
              "MenuBarItem misclassified as non-client:" << mItem->property("text"));
    }
    for (auto *ctrl : {minBtn, maxBtn, closeBtn}) {
        const QPointF pt = ctrl->mapToScene(QPointF(ctrl->width() * 0.5, ctrl->height() * 0.5));
        CHECK(frameless->isInteractiveAt(pt.x(), pt.y()) &&
              frameless->hitTestScenePoint(pt.x(), pt.y()) == WindowsFramelessHelper::HitClient,
              "control button misclassified as non-client:" << ctrl->objectName());
    }
    CHECK(!frameless->isInteractiveAt(dragCenter.x(), dragCenter.y()) &&
          frameless->hitTestScenePoint(dragCenter.x(), dragCenter.y()) == WindowsFramelessHelper::HitCaption,
          "blank dragArea was not classified as HitCaption");

    // 6. Verify Maximize / Restore button toggle & dynamic icon + Tooltip localization.
    CHECK(i18n->setLanguage(QStringLiteral("en_US")), "cannot set en_US");
    QCoreApplication::processEvents();
    CHECK(iconSourceString(minBtn) == QStringLiteral("qrc:/icons/minimize.svg"),
          "unexpected minimize icon:" << iconSourceString(minBtn));
    CHECK(iconSourceString(maxBtn) == QStringLiteral("qrc:/icons/check_box_outline_blank.svg"),
          "unexpected maximize icon:" << iconSourceString(maxBtn));
    CHECK(iconSourceString(closeBtn) == QStringLiteral("qrc:/icons/close.svg"),
          "unexpected close icon:" << iconSourceString(closeBtn));
    CHECK(minBtn->property("tooltipText").toString() == QStringLiteral("Minimize") &&
          maxBtn->property("tooltipText").toString() == QStringLiteral("Maximize") &&
          closeBtn->property("tooltipText").toString() == QStringLiteral("Close"),
          "unexpected English tooltips");

    CHECK(click(maxBtn), "failed to click maximize button");
    CHECK(QTest::qWaitFor([&] { return window->visibility() == QWindow::Maximized; }, timeout),
          "window did not transition to Maximized");
    QCoreApplication::processEvents();
    CHECK(iconSourceString(maxBtn) == QStringLiteral("qrc:/icons/filter_none.svg"),
          "maximize button did not switch to restore icon");
    CHECK(maxBtn->property("tooltipText").toString() == QStringLiteral("Restore"),
          "maximize tooltip did not switch to Restore");

    if (const QScreen *scr = window->screen()) {
        const QRect avail = scr->availableGeometry();
        if (frameless->isActive()) {
            const QRect geo = window->geometry();
            CHECK(geo.left() >= avail.left() - 1 && geo.top() >= avail.top() - 1 &&
                  geo.right() <= avail.right() + 1 && geo.bottom() <= avail.bottom() + 1,
                  "maximized window overflowed available screen area:" << geo << avail);
#ifdef Q_OS_WIN
            int topInset = -1, leftInset = -1;
            CHECK(checkFramelessNonClientMetrics(reinterpret_cast<HWND>(window->winId()),
                                                 "maximized", topInset, leftInset),
                  "maximized window still has native non-client top frame:" << topInset);
#endif
        }
    }

    // Restore back to normal windowed state.
    CHECK(click(maxBtn), "failed to click restore button");
    CHECK(QTest::qWaitFor([&] { return window->visibility() == QWindow::Windowed; }, timeout),
          "window did not restore to Windowed");
    QCoreApplication::processEvents();
    CHECK(iconSourceString(maxBtn) == QStringLiteral("qrc:/icons/check_box_outline_blank.svg"),
          "restore button did not switch back to maximize icon");

    // Verify Minimize button triggers WindowMinimized and restore afterwards.
    CHECK(click(minBtn), "failed to click minimize button");
    QTest::qWait(80);
    QCoreApplication::processEvents();
    CHECK((window->windowStates() & Qt::WindowMinimized) || window->visibility() == QWindow::Minimized,
          "minimize button did not minimize window");
    window->showNormal();
    window->requestActivate();
    QTest::qWait(80);
    QCoreApplication::processEvents();

    // 7. Verify 880px narrow-width fit without overflow or overlap.
    window->resize(880, 570);
    QTest::qWait(60);
    QCoreApplication::processEvents();
    CHECK(titleBar->width() <= 880.5 && dragArea->width() >= 24.0 &&
          rightX(menuBar) <= leftX(dragArea) + 1.0 &&
          rightX(dragArea) <= leftX(minBtn) + 1.0 &&
          rightX(closeBtn) <= titleBar->width() + 0.5,
          "titlebar overflowed or overlapped at 880px width:"
          << "titleBarW=" << titleBar->width()
          << "menuRight=" << rightX(menuBar)
          << "dragW=" << dragArea->width()
          << "closeRight=" << rightX(closeBtn));

    // 8. Verify zh_CN tooltip localization & AboutWindow app icon.
    CHECK(i18n->setLanguage(QStringLiteral("zh_CN")), "cannot switch to zh_CN");
    QCoreApplication::processEvents();
    CHECK(minBtn->property("tooltipText").toString() == QStringLiteral("最小化") &&
          maxBtn->property("tooltipText").toString() == QStringLiteral("最大化") &&
          closeBtn->property("tooltipText").toString() == QStringLiteral("关闭"),
          "unexpected zh_CN tooltips");

    QMetaObject::invokeMethod(window, "openWindow", Q_ARG(QVariant, QVariant(QStringLiteral("about"))));
    QTest::qWait(80);
    QCoreApplication::processEvents();
    auto *aboutWin = qobject_cast<QQuickWindow *>(object(window->property("aboutWindow")));
    CHECK(aboutWin && aboutWin->isVisible(), "AboutWindow did not open");
    auto *aboutIcon = visualItem(aboutWin->contentItem(), QStringLiteral("aboutAppIcon"));
    CHECK(aboutIcon && aboutIcon->isVisible() && aboutIcon->width() >= 48.0 &&
          aboutIcon->property("source").toUrl().toString() == QStringLiteral("qrc:/icons/aegisub_app_icon.svg"),
          "AboutWindow missing new app icon");

    // 9. Native Windows platform verification (when -platform windows is active).
#ifdef Q_OS_WIN
    if (QGuiApplication::platformName() == QStringLiteral("windows")) {
        CHECK(frameless->isActive(), "WindowsFramelessHelper should be active on -platform windows");
        const auto hwnd = reinterpret_cast<HWND>(window->winId());
        const LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
        const LONG_PTR requiredStyle = WS_THICKFRAME | WS_CAPTION | WS_MAXIMIZEBOX | WS_MINIMIZEBOX | WS_SYSMENU;
        CHECK((style & requiredStyle) == requiredStyle,
              "native window missing required Win32 styles for shadow/snap:" << Qt::hex << style);

        // Verify native non-client titlebar was completely removed in windowed state.
        window->resize(1000, 700);
        window->setPosition(80, 60);
        QTest::qWait(80);
        QCoreApplication::processEvents();
        int topInset = -1, leftInset = -1;
        CHECK(checkFramelessNonClientMetrics(hwnd, "windowed", topInset, leftInset),
              "native title bar still present (pt.y - wr.top > 1):" << topInset);
        CHECK(leftInset <= 1 && leftInset >= 0,
              "unexpected left non-client inset:" << leftInset);

        // Verify WM_NCHITTEST natively via SendMessageW.
        const QPointF nDragCenter = dragArea->mapToScene(QPointF(dragArea->width() * 0.5, dragArea->height() * 0.5));
        const QPointF nCloseCenter = closeBtn->mapToScene(QPointF(closeBtn->width() * 0.5, closeBtn->height() * 0.5));
        const QPointF nFileCenter = menuItems.first()->mapToScene(
            QPointF(menuItems.first()->width() * 0.5, menuItems.first()->height() * 0.5));
        CHECK(sendNcHitTest(hwnd, window, nDragCenter) == HTCAPTION,
              "WM_NCHITTEST on blank drag area did not return HTCAPTION");
        CHECK(sendNcHitTest(hwnd, window, nCloseCenter) == HTCLIENT,
              "WM_NCHITTEST on close button did not return HTCLIENT");
        CHECK(sendNcHitTest(hwnd, window, nFileCenter) == HTCLIENT,
              "WM_NCHITTEST on File menu item did not return HTCLIENT");
        CHECK(sendNcHitTest(hwnd, window, QPointF(1.0, window->height() * 0.5)) == HTLEFT,
              "WM_NCHITTEST on left border did not return HTLEFT");
        CHECK(sendNcHitTest(hwnd, window, QPointF(window->width() - 1.0, window->height() * 0.5)) == HTRIGHT,
              "WM_NCHITTEST on right border did not return HTRIGHT");
        CHECK(sendNcHitTest(hwnd, window, QPointF(window->width() * 0.5, window->height() - 1.0)) == HTBOTTOM,
              "WM_NCHITTEST on bottom border did not return HTBOTTOM");

        // Verify DWMWA_USE_IMMERSIVE_DARK_MODE switches cleanly on mainWindow and aboutWin.
        const auto aboutHwnd = reinterpret_cast<HWND>(aboutWin->winId());
        for (bool dark : {false, true}) {
            theme->setDarkMode(dark);
            QCoreApplication::processEvents();
            QTest::qWait(40);
            BOOL mainDark = !dark;
            BOOL aboutDark = !dark;
            DwmGetWindowAttribute(hwnd, 20, &mainDark, sizeof(mainDark));
            DwmGetWindowAttribute(aboutHwnd, 20, &aboutDark, sizeof(aboutDark));
            qInfo() << "Stage 34 native DWM dark mode" << dark << "main=" << mainDark << "about=" << aboutDark;
            CHECK(static_cast<bool>(mainDark) == dark && static_cast<bool>(aboutDark) == dark,
                  "DWMWA_USE_IMMERSIVE_DARK_MODE out of sync:" << dark << mainDark << aboutDark);
        }
    }
#endif

    // 10. Contrast verification + optional screenshots (EN/zh_CN x Light/Dark, Maximized, 880px, About).
    const QString screenshotDir = qEnvironmentVariable("AEGISUB_STAGE34_SCREENSHOTS");
    if (!screenshotDir.isEmpty())
        CHECK(QDir().mkpath(screenshotDir), "cannot create screenshot directory");

    if (!screenshotDir.isEmpty()) {
        theme->setDarkMode(true);
        QTest::qWait(100);
        CHECK(aboutWin->grabWindow().save(QDir(screenshotDir).filePath(QStringLiteral("about-icon-dark.png"))),
              "cannot save AboutWindow screenshot");
    }
    aboutWin->close();
    QCoreApplication::processEvents();

    window->resize(1000, 700);
    editBox->setText(QStringLiteral("{\\b1}Stage 34 titlebar preview"));
    QCoreApplication::processEvents();

    const double closeHoverContrast = contrast(QColor(QStringLiteral("#FFFFFF")), QColor(QStringLiteral("#C42B1C")));
    CHECK(closeHoverContrast >= 4.5, "close hover icon contrast below 4.5:" << closeHoverContrast);

    for (const auto &lang : {QStringLiteral("en_US"), QStringLiteral("zh_CN")}) {
        CHECK(i18n->setLanguage(lang), "cannot set language");
        for (bool dark : {false, true}) {
            theme->setDarkMode(dark);
            QCoreApplication::processEvents();
            QTest::qWait(100);
            const double textContrast = contrast(theme->onSurface(), theme->surfaceContainer());
            qInfo() << "Stage 34 contrast" << lang << (dark ? "dark" : "light")
                    << "text=" << textContrast << "closeHover=" << closeHoverContrast;
            CHECK(textContrast >= 4.5, "titlebar contrast below 4.5:" << textContrast);
            if (!screenshotDir.isEmpty()) {
                const QString name = QStringLiteral("titlebar-%1-%2.png")
                    .arg(lang, dark ? QStringLiteral("dark") : QStringLiteral("light"));
                CHECK(window->grabWindow().save(QDir(screenshotDir).filePath(name)),
                      "cannot save screenshot:" << name);
#ifdef Q_OS_WIN
                if (QGuiApplication::platformName() == QStringLiteral("windows")) {
                    window->raise();
                    window->requestActivate();
                    SetForegroundWindow(reinterpret_cast<HWND>(window->winId()));
                    QTest::qWait(150);
                    const QString fullName = QStringLiteral("fullwin-%1-%2.png")
                        .arg(lang, dark ? QStringLiteral("dark") : QStringLiteral("light"));
                    CHECK(saveFullWindowScreenGrab(window, reinterpret_cast<HWND>(window->winId()),
                                                   QDir(screenshotDir).filePath(fullName)),
                          "cannot save full-window screen grab:" << fullName);
                }
#endif
            }
        }
    }

    if (!screenshotDir.isEmpty()) {
        CHECK(i18n->setLanguage(QStringLiteral("en_US")), "cannot set en_US");
        theme->setDarkMode(true);
        window->resize(880, 570);
        QCoreApplication::processEvents();
        QTest::qWait(100);
        CHECK(window->grabWindow().save(QDir(screenshotDir).filePath(QStringLiteral("titlebar-880px-dark.png"))),
              "cannot save 880px screenshot");

        window->showMaximized();
        CHECK(QTest::qWaitFor([&] { return window->visibility() == QWindow::Maximized; }, timeout),
              "window did not maximize for screenshot");
        QCoreApplication::processEvents();
        QTest::qWait(120);
        CHECK(window->grabWindow().save(QDir(screenshotDir).filePath(QStringLiteral("titlebar-maximized-dark.png"))),
              "cannot save maximized screenshot");
#ifdef Q_OS_WIN
        if (QGuiApplication::platformName() == QStringLiteral("windows")) {
            int maxTopInset = -1, maxLeftInset = -1;
            CHECK(checkFramelessNonClientMetrics(reinterpret_cast<HWND>(window->winId()),
                                                 "maximized-capture", maxTopInset, maxLeftInset),
                  "maximized capture still has native non-client top frame:" << maxTopInset);
            CHECK(saveFullWindowScreenGrab(window, reinterpret_cast<HWND>(window->winId()),
                                           QDir(screenshotDir).filePath(QStringLiteral("fullwin-maximized-dark.png"))),
                  "cannot save full-window maximized screen grab");
        }
#endif
        window->showNormal();
        CHECK(QTest::qWaitFor([&] { return window->visibility() == QWindow::Windowed; }, timeout),
              "window did not restore after maximized screenshot");
    }

    undo->undo();
    CHECK(i18n->setLanguage(QStringLiteral("en_US")), "cannot reset language");
    qInfo() << "Stage 34 passed";
    return 0;
}
