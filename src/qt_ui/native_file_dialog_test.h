#pragma once

#include <QGuiApplication>
#include <QDebug>
#include <QDir>
#include <QUrl>
#include <QtTest/QTest>
#include <iterator>
#include <string>
#include <string_view>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace qt_test {

inline bool usesNativeFileDialogs() {
#ifdef Q_OS_WIN
    return QGuiApplication::platformName() == QStringLiteral("windows");
#else
    return false;
#endif
}

// Qt's Windows file dialog has its own thread. Exercise its actual buttons so
// the native modal loop exits before the QML helper or its parent is destroyed.
inline bool finishNativeFileDialog(QObject *dialog, const QUrl &selection = {}, bool multiple = false) {
#ifdef Q_OS_WIN
    struct Search {
        std::wstring title;
        HWND window = nullptr;
        HWND filename = nullptr;
        HWND button = nullptr;
        int buttonId;
    } search{dialog->property("title").toString().toStdWString(), nullptr, nullptr, nullptr,
             selection.isEmpty() ? IDCANCEL : IDOK};
    if (!QTest::qWaitFor([&] {
        EnumWindows([](HWND hwnd, LPARAM state) -> BOOL {
            DWORD process = 0;
            GetWindowThreadProcessId(hwnd, &process);
            if (process != GetCurrentProcessId() || !IsWindowVisible(hwnd)) return TRUE;
            wchar_t windowClass[32]{}, title[512]{};
            GetClassNameW(hwnd, windowClass, int(std::size(windowClass)));
            GetWindowTextW(hwnd, title, int(std::size(title)));
            auto &search = *reinterpret_cast<Search *>(state);
            if (std::wstring_view(windowClass) != L"#32770" || search.title != title) return TRUE;
            search.window = hwnd;
            EnumChildWindows(hwnd, [](HWND child, LPARAM state) -> BOOL {
                if (!IsWindowVisible(child)) return TRUE;
                auto &search = *reinterpret_cast<Search *>(state);
                const int id = GetDlgCtrlID(child);
                wchar_t windowClass[32]{};
                GetClassNameW(child, windowClass, int(std::size(windowClass)));
                const std::wstring_view kind(windowClass);
                if (id == search.buttonId && kind == L"Button") search.button = child;
                if ((id == 1001 || id == 1148) && kind == L"Edit") search.filename = child;
                return TRUE;
            }, state);
            return FALSE;
        }, reinterpret_cast<LPARAM>(&search));
        return search.button && (selection.isEmpty() || search.filename);
    }, 5000)) {
        qWarning() << "Native file dialog controls unavailable:" << dialog->property("title")
                   << bool(search.window) << bool(search.filename) << bool(search.button);
        return false;
    }

    if (!selection.isEmpty()) {
        auto path = QDir::toNativeSeparators(selection.toLocalFile()).toStdWString();
        if (multiple) path = L'"' + path + L'"';
        DWORD_PTR accepted = 0;
        if (!SendMessageTimeoutW(search.filename, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(path.c_str()),
                                 SMTO_ABORTIFHUNG, 1000, &accepted) || !accepted)
            return false;
    }
    SetForegroundWindow(search.window);
    if (!PostMessageW(search.window, WM_COMMAND, MAKEWPARAM(search.buttonId, BN_CLICKED),
                      reinterpret_cast<LPARAM>(search.button))) return false;
    const bool closed = QTest::qWaitFor([&] {
        return !IsWindowVisible(search.window) && !dialog->property("visible").toBool();
    }, 5000);
    if (!closed) qWarning() << "Native file dialog did not close:" << dialog->property("title");
    return closed;
#else
    Q_UNUSED(dialog);
    Q_UNUSED(selection);
    Q_UNUSED(multiple);
    return false;
#endif
}

inline bool rejectFileDialog(QObject *dialog) {
    if (!dialog->property("visible").toBool()) return true;
    if (usesNativeFileDialogs()) return finishNativeFileDialog(dialog);
    return QMetaObject::invokeMethod(dialog, "reject") &&
           QTest::qWaitFor([&] { return !dialog->property("visible").toBool(); });
}

} // namespace qt_test
