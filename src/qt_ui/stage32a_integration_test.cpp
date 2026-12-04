#include "viewmodels/document_vm.h"
#include "viewmodels/hotkey_vm.h"
#include "viewmodels/preferences_vm.h"
#include "viewmodels/styles_vm.h"
#include "viewmodels/undo_manager.h"
#include "stage17a_attachments_test.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTemporaryDir>

#include <cmath>

namespace {
using namespace stage17a_attachments_test;

#define CHECK(condition, message) do { if (!(condition)) { \
    qCritical() << "Stage 32A:" << __LINE__ << message; return 1; \
} } while (false)

bool approxEq(double a, double b, double eps = 1e-3) {
    return std::abs(a - b) <= eps;
}
} // namespace

int runStage32AIntegrationTest(QQmlApplicationEngine &engine) {
    auto *context = engine.rootContext();
    const auto vm = [&](const char *name) { return object(context->contextProperty(QLatin1String(name))); };
    auto *prefs = qobject_cast<PreferencesViewModel *>(vm("preferencesVM"));
    auto *docVM = qobject_cast<DocumentViewModel *>(vm("documentVM"));
    auto *styles = qobject_cast<StylesViewModel *>(vm("stylesVM"));
    auto *undo = qobject_cast<UndoManager *>(vm("undoVM"));
    auto *hotkeys = qobject_cast<HotkeyViewModel *>(vm("hotkeyVM"));
    CHECK(prefs && docVM && styles && undo && hotkeys, "missing production VMs");
    CHECK(prefs->setOption(QStringLiteral("App/Auto/Load Linked Files"), 0), "cannot disable linked-file prompt");

    QTemporaryDir root;
    CHECK(root.isValid(), "cannot create temp dir");
    const QString assPath = QDir(root.path()).filePath(QStringLiteral("test32a.ass"));
    const QByteArray assContent =
        "[Script Info]\n"
        "ScriptType: v4.00+\n"
        "[V4+ Styles]\n"
        "Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\n"
        "Style: Default,Arial,24,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,125.5,85.25,2.5,-15.5,1,2,1,2,10,10,10,134\n"
        "[Events]\n"
        "Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n"
        "Dialogue: 0,0:00:00.00,0:00:02.00,Default,,0,0,0,,Line 1\n";
    CHECK(writeBytes(assPath, assContent), "cannot write test ASS file");

    CHECK(docVM->openLocalPath(assPath), "cannot open test ASS file");
    QCoreApplication::processEvents();

    CHECK(styles->encodingOptions().size() == 20, "expected 20 encoding options");
    CHECK(approxEq(styles->scaleX(), 125.5) && approxEq(styles->scaleY(), 85.25) &&
          approxEq(styles->spacing(), 2.5) && approxEq(styles->angle(), -15.5) &&
          styles->encoding() == 134,
          "loaded style fields mismatch");

    auto *mainWin = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
    CHECK(mainWin, "missing main window");
    CHECK(hotkeys->dispatch(QStringLiteral("tool/style/manager")), "cannot open Styles Manager");
    QCoreApplication::processEvents();

    auto *stylesWin = qobject_cast<QQuickWindow *>(mainWin->property("stylesWindow").value<QObject *>());
    CHECK(stylesWin && stylesWin->isVisible(), "StylesWindow not visible");
    auto *content = stylesWin->contentItem();
    auto *scaleXField = visualItem(content, "styleScaleXField");
    auto *scaleYField = visualItem(content, "styleScaleYField");
    auto *angleField = visualItem(content, "styleAngleField");
    auto *spacingField = visualItem(content, "styleSpacingField");
    auto *encodingCombo = visualItem(content, "styleEncodingCombo");
    CHECK(scaleXField && scaleYField && angleField && spacingField && encodingCombo,
          "missing new QML style fields");

    CHECK(scaleXField->property("text").toString() == QStringLiteral("125.5") &&
          scaleYField->property("text").toString() == QStringLiteral("85.25") &&
          angleField->property("text").toString() == QStringLiteral("-15.5") &&
          spacingField->property("text").toString() == QStringLiteral("2.5") &&
          encodingCombo->property("currentIndex").toInt() == 8,
          "QML fields did not reflect loaded values");

    // Edit script style via beginEdit/applyEdit and test clamping, Undo/Redo, and save/reload.
    CHECK(styles->beginEdit(false, 0), "beginEdit(script) failed");
    styles->setScaleX(-10.0);
    CHECK(approxEq(styles->scaleX(), 0.0), "scaleX lower clamp failed");
    styles->setScaleY(20000.0);
    CHECK(approxEq(styles->scaleY(), 10000.0), "scaleY upper clamp failed");
    styles->setSpacing(-5.0);
    CHECK(approxEq(styles->spacing(), 0.0), "spacing lower clamp failed");
    styles->setAngle(-500.0);
    CHECK(approxEq(styles->angle(), -360.0), "angle lower clamp failed");
    styles->setAngle(500.0);
    CHECK(approxEq(styles->angle(), 360.0), "angle upper clamp failed");

    styles->setScaleX(110.25);
    styles->setScaleY(95.5);
    styles->setSpacing(1.25);
    styles->setAngle(30.5);
    styles->setEncoding(128);
    CHECK(styles->applyEdit(), "applyEdit(script) failed");
    QCoreApplication::processEvents();

    CHECK(approxEq(styles->scaleX(), 110.25) && approxEq(styles->scaleY(), 95.5) &&
          approxEq(styles->spacing(), 1.25) && approxEq(styles->angle(), 30.5) &&
          styles->encoding() == 128,
          "applied script style fields mismatch");

    CHECK(undo->canUndo(), "expected undo available after applyEdit");
    undo->undo();
    QCoreApplication::processEvents();
    CHECK(approxEq(styles->scaleX(), 125.5) && approxEq(styles->scaleY(), 85.25) &&
          approxEq(styles->spacing(), 2.5) && approxEq(styles->angle(), -15.5) &&
          styles->encoding() == 134,
          "undo did not restore original style fields");

    CHECK(undo->canRedo(), "expected redo available");
    undo->redo();
    QCoreApplication::processEvents();
    CHECK(approxEq(styles->scaleX(), 110.25) && approxEq(styles->scaleY(), 95.5) &&
          approxEq(styles->spacing(), 1.25) && approxEq(styles->angle(), 30.5) &&
          styles->encoding() == 128,
          "redo did not reapply style fields");

    CHECK(docVM->saveFile(), "saveFile failed");
    CHECK(docVM->openLocalPath(assPath), "reopen saved ASS failed");
    QCoreApplication::processEvents();
    CHECK(approxEq(styles->scaleX(), 110.25) && approxEq(styles->scaleY(), 95.5) &&
          approxEq(styles->spacing(), 1.25) && approxEq(styles->angle(), 30.5) &&
          styles->encoding() == 128,
          "ASS round-trip lost style fields");

    // Edit catalog storage style and verify .sty persistence.
    CHECK(styles->openCatalogs(), "openCatalogs failed");
    CHECK(styles->beginEdit(true, 0), "beginEdit(storage) failed");
    styles->setScaleX(90.0);
    styles->setScaleY(105.0);
    styles->setSpacing(3.75);
    styles->setAngle(-45.0);
    styles->setEncoding(204);
    CHECK(styles->applyEdit(), "applyEdit(storage) failed");

    CHECK(styles->openCatalogs(), "reload catalogs failed");
    CHECK(styles->beginEdit(true, 0), "beginEdit(storage) after reload failed");
    CHECK(approxEq(styles->scaleX(), 90.0) && approxEq(styles->scaleY(), 105.0) &&
          approxEq(styles->spacing(), 3.75) && approxEq(styles->angle(), -45.0) &&
          styles->encoding() == 204,
          "catalog storage round-trip lost style fields");
    styles->cancelEdit();
    stylesWin->close();

    qInfo() << "Stage 32A passed";
    return 0;
}
