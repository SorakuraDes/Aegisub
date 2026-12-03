// Stage 23 integration test: the five high-frequency dialogs that were still
// half-implemented -- Script Properties, Dummy Video options, Open Autosaved
// Subtitles, Video Details and the shared ColorPickerDialog.
//
// The test drives the real QML windows/components (not a reimplementation):
//   * Properties: every Info/Resolution/YCbCr/WrapStyle/ScaledBorderAndShadow
//     field, From Video, one COMMIT_SCRIPTINFO and one Ctrl+Z, ASS round-trip.
//   * Dummy video: custom width/height/FPS/frames/colour/pattern through the
//     configuration dialog, real provider parameters, option persistence.
//   * Autosave: newest-first scan of an isolated ?autosave directory with
//     Chinese file names, open as an unnamed recovered copy, empty-directory
//     disablement and the dirty guard.
//   * Video Details: VFR + external keyframes markers, duration, AR, provider
//     and colour space fields, and the Copy button.
//   * ColorPicker: SV/hue/alpha selection, RGB/HSV/hex linkage, recent-colour
//     persistence, and integration into Styles, Dummy Video and Preferences.
#include "../ass_dialogue.h"

#include "aegisub_core.h"
#include "viewmodels/color_picker_vm.h"
#include "viewmodels/document_vm.h"
#include "viewmodels/edit_box_vm.h"
#include "viewmodels/hotkey_vm.h"
#include "viewmodels/preferences_vm.h"
#include "viewmodels/properties_vm.h"
#include "viewmodels/styles_vm.h"
#include "viewmodels/subtitle_grid_model.h"
#include "viewmodels/theme_vm.h"
#include "viewmodels/undo_manager.h"
#include "viewmodels/video_vm.h"

#include <QClipboard>
#include <QColor>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QTest>
#include <QVariantList>
#include <QVariantMap>

#include <cmath>

namespace {

#define CHECK(condition, message) do { \
    if (!(condition)) { \
        qCritical() << "Stage 23:" << __LINE__ << message; \
        return 1; \
    } \
} while (false)

constexpr int kFrameCount = 240;

constexpr auto kAssFixture = R"ASS([Script Info]
Title: Original title
Original Script: Alice
Original Translation: Bob
Original Editing: Carol
Original Timing: Dave
Synch Point: Beginning
Script Updated By: Eve
Update Details: v1
PlayResX: 640
PlayResY: 360
LayoutResX: 640
LayoutResY: 360
WrapStyle: 0
ScaledBorderAndShadow: yes
YCbCr Matrix: TV.601
Custom Field: keepme
ScriptType: v4.00+
[V4+ Styles]
Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding
Style: Default,Arial,20,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,0,2,10,10,10,1
[Events]
Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text
Dialogue: 0,0:00:00.10,0:00:01.10,Default,,0,0,0,,First line
Dialogue: 0,0:00:02.00,0:00:03.00,Default,,0,0,0,,第二行
)ASS";

constexpr auto kAutosaveOld = R"ASS([Script Info]
Title: Old autosave
ScriptType: v4.00+
PlayResX: 640
PlayResY: 360
[V4+ Styles]
Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding
Style: Default,Arial,20,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,0,2,10,10,10,1
[Events]
Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text
Dialogue: 0,0:00:00.00,0:00:01.00,Default,,0,0,0,,自动保存旧版
)ASS";

constexpr auto kAutosaveNew = R"ASS([Script Info]
Title: New autosave
ScriptType: v4.00+
PlayResX: 640
PlayResY: 360
[V4+ Styles]
Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding
Style: Default,Arial,20,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,0,2,10,10,10,1
[Events]
Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text
Dialogue: 0,0:00:00.00,0:00:01.00,Default,,0,0,0,,自动保存最新
)ASS";

QObject *object(const QVariant &value) {
    return value.value<QObject *>();
}

template <typename T>
T *vm(QQmlApplicationEngine &engine, const char *name) {
    return qobject_cast<T *>(object(engine.rootContext()->contextProperty(QLatin1String(name))));
}

QObject *namedObject(QObject *window, const QString &name) {
    if (!window)
        return nullptr;
    if (window->objectName() == name)
        return window;
    if (auto *found = window->findChild<QObject *>(name))
        return found;
    for (auto *top : QGuiApplication::topLevelWindows()) {
        if (top->objectName() == name)
            return top;
        if (auto *found = top->findChild<QObject *>(name))
            return found;
    }
    return nullptr;
}

QQuickWindow *topLevelWindow(const QString &objectName) {
    for (auto *top : QGuiApplication::topLevelWindows()) {
        if (top->objectName() == objectName)
            return qobject_cast<QQuickWindow *>(top);
    }
    return nullptr;
}

/// Recursively search the visual item tree. Repeater delegates are visual
/// children of their layout but do not always have a QObject parent chain that
/// QObject::findChild can walk, so Preferences/VideoDetails rows need this.
QQuickItem *visualItem(QQuickItem *root, const QString &name) {
    if (!root)
        return nullptr;
    if (root->objectName() == name)
        return root;
    for (auto *child : root->childItems()) {
        if (auto *found = visualItem(child, name))
            return found;
    }
    return nullptr;
}

void settle(int ms = 40) {
    QCoreApplication::processEvents();
    QTest::qWait(ms);
    QCoreApplication::processEvents();
}

bool waitVisible(QObject *item, bool visible = true) {
    return QTest::qWaitFor([item, visible] {
        return item && item->property("visible").toBool() == visible;
    }, 3000);
}

bool writeAll(const QString &path, const QByteArray &data) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(data) == data.size();
}

QByteArray readAll(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
}

bool setText(QObject *control, const QString &text) {
    return control && control->setProperty("text", text);
}

QString textOf(QObject *control) {
    return control ? control->property("text").toString() : QString();
}

bool click(QObject *control) {
    return control && QMetaObject::invokeMethod(control, "clicked");
}

bool invokeText(QObject *target, const char *method, const QString &value) {
    return QMetaObject::invokeMethod(target, method, Q_ARG(QVariant, QVariant(value)));
}

bool invokeDouble1(QObject *target, const char *method, double value) {
    return QMetaObject::invokeMethod(target, method, Q_ARG(QVariant, QVariant(value)));
}

bool invokeDouble2(QObject *target, const char *method, double a, double b) {
    return QMetaObject::invokeMethod(target, method, Q_ARG(QVariant, QVariant(a)),
                                     Q_ARG(QVariant, QVariant(b)));
}

QImage grab(QQuickWindow *window) {
    return window ? window->grabWindow() : QImage();
}

void saveScreenshot(QQuickWindow *window, const QString &directory, const QString &name) {
    const QImage image = grab(window);
    if (!image.isNull())
        image.save(QDir(directory).filePath(name));
}

QString controlText(QQuickWindow *window, const QString &name) {
    return textOf(namedObject(window, name));
}

/// VFR v2 timecodes: 25 fps for the first 120 frames, then 20 fps.
QByteArray vfrTimecodes() {
    QByteArray data("# timecode format v2\n");
    int time = 0;
    for (int frame = 0; frame < kFrameCount; ++frame) {
        data += QByteArray::number(time);
        data += '\n';
        time += frame < 120 ? 40 : 50;
    }
    return data;
}

QByteArray keyframeFile(const QVector<int> &frames) {
    QByteArray data("# keyframe format v1\nfps 0\n");
    for (int frame : frames) {
        data += QByteArray::number(frame);
        data += '\n';
    }
    return data;
}

} // namespace

int runStage23IntegrationTest(QQmlApplicationEngine &engine) {
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
    CHECK(window, "no main window");
    auto *grid = vm<SubtitleGridModel>(engine, "gridModel");
    auto *document = vm<DocumentViewModel>(engine, "documentVM");
    auto *video = vm<VideoViewModel>(engine, "videoVM");
    auto *undo = vm<UndoManager>(engine, "undoVM");
    auto *theme = vm<ThemeViewModel>(engine, "themeVM");
    auto *hotkeys = vm<HotkeyViewModel>(engine, "hotkeyVM");
    auto *properties = vm<PropertiesViewModel>(engine, "propertiesVM");
    auto *styles = vm<StylesViewModel>(engine, "stylesVM");
    auto *preferences = vm<PreferencesViewModel>(engine, "preferencesVM");
    auto *colors = vm<ColorPickerViewModel>(engine, "colorPickerVM");
    CHECK(grid && document && video && undo && theme && hotkeys && properties && styles &&
          preferences && colors, "missing view model");
    CHECK(preferences->setOption(QStringLiteral("App/Auto/Load Linked Files"), 0),
          "cannot disable the linked media prompt");
    CHECK(preferences->setOption(QStringLiteral("App/Auto/Backup"), false),
          "cannot isolate the autosave source from backups of the stage fixtures");

    QTemporaryDir temp;
    CHECK(temp.isValid(), "cannot create the temporary directory");
    const QDir assets(temp.path());
    const QString assPath = assets.filePath(QStringLiteral("stage23.ass"));
    CHECK(writeAll(assPath, QByteArray(kAssFixture)), "cannot write the ASS fixture");
    CHECK(document->openLocalPath(assPath), "cannot open the ASS fixture: " << document->lastError());
    settle();
    CHECK(grid->lineCount() == 2, "unexpected line count" << grid->lineCount());

    // ---- 1. Script Properties --------------------------------------------
    const QVariantMap baseline = properties->scriptInfoValues();
    CHECK(baseline.value(QStringLiteral("Title")).toString() == QStringLiteral("Original title"),
          "baseline Title is missing");
    CHECK(baseline.value(QStringLiteral("Custom Field")).toString().isEmpty(),
          "unknown Script Info fields must not be exposed by the editor");

    CHECK(video->openDummyVideo(1024, 576, 25.0, 100), "cannot open the From Video source");
    settle();

    CHECK(hotkeys->dispatch(QStringLiteral("subtitle/properties")),
          "subtitle/properties is not registered");
    auto *propertiesWindow = qobject_cast<QQuickWindow *>(
        namedObject(window, QStringLiteral("propertiesWindow")));
    CHECK(propertiesWindow && waitVisible(propertiesWindow), "Properties window did not open");
    settle(80);
    CHECK(controlText(propertiesWindow, QStringLiteral("propertyTitle"))
              == QStringLiteral("Original title"), "Properties did not load Title");
    CHECK(controlText(propertiesWindow, QStringLiteral("propertyOriginalScript"))
              == QStringLiteral("Alice"), "Properties did not load Original Script");
    CHECK(controlText(propertiesWindow, QStringLiteral("propertyLayoutResX"))
              == QStringLiteral("640"), "Properties did not load LayoutResX");

    // From Video fills both resolutions with the video's display size.
    CHECK(click(namedObject(propertiesWindow, QStringLiteral("propertiesFromVideoButton"))),
          "From Video button is missing");
    CHECK(click(namedObject(propertiesWindow, QStringLiteral("propertiesLayoutFromVideoButton"))),
          "From video layout button is missing");
    settle();
    CHECK(controlText(propertiesWindow, QStringLiteral("propertyPlayResX")) == QStringLiteral("1024")
              && controlText(propertiesWindow, QStringLiteral("propertyPlayResY")) == QStringLiteral("576"),
          "From Video did not fill the script resolution"
              << controlText(propertiesWindow, QStringLiteral("propertyPlayResX"))
              << controlText(propertiesWindow, QStringLiteral("propertyPlayResY")));
    CHECK(controlText(propertiesWindow, QStringLiteral("propertyLayoutResX")) == QStringLiteral("1024"),
          "From video did not fill the layout resolution");

    setText(namedObject(propertiesWindow, QStringLiteral("propertyTitle")), QStringLiteral("New title"));
    setText(namedObject(propertiesWindow, QStringLiteral("propertyOriginalScript")), QStringLiteral("S1"));
    setText(namedObject(propertiesWindow, QStringLiteral("propertyOriginalTranslation")), QStringLiteral("T1"));
    setText(namedObject(propertiesWindow, QStringLiteral("propertyOriginalEditing")), QStringLiteral("E1"));
    setText(namedObject(propertiesWindow, QStringLiteral("propertyOriginalTiming")), QStringLiteral("Ti1"));
    setText(namedObject(propertiesWindow, QStringLiteral("propertySynchPoint")), QStringLiteral("Sync1"));
    setText(namedObject(propertiesWindow, QStringLiteral("propertyUpdatedBy")), QStringLiteral("U1"));
    setText(namedObject(propertiesWindow, QStringLiteral("propertyUpdateDetails")), QStringLiteral("D1"));
    setText(namedObject(propertiesWindow, QStringLiteral("propertyPlayResX")), QStringLiteral("800"));
    setText(namedObject(propertiesWindow, QStringLiteral("propertyPlayResY")), QStringLiteral("450"));

    auto *matrix = namedObject(propertiesWindow, QStringLiteral("propertyYCbCrMatrix"));
    CHECK(matrix, "YCbCr Matrix combo is missing");
    // The model is [None, TV.601, PC.601, TV.709, ...] (see MatrixNames()).
    matrix->setProperty("currentIndex", 3);

    auto *wrap = namedObject(propertiesWindow, QStringLiteral("propertyWrapStyle"));
    CHECK(wrap, "WrapStyle combo is missing");
    wrap->setProperty("currentIndex", 2);
    auto *scaleBorder = namedObject(propertiesWindow, QStringLiteral("propertyScaleBorder"));
    CHECK(scaleBorder, "ScaledBorderAndShadow checkbox is missing");
    scaleBorder->setProperty("checked", false);
    settle(40);

    CHECK(click(namedObject(propertiesWindow, QStringLiteral("propertiesOkButton"))),
          "OK button is missing");
    settle(80);
    CHECK(!propertiesWindow->isVisible(), "Properties window did not close on OK");
    CHECK(undo->canUndo(), "property changes did not create an undo step");
    CHECK(document->dirty(), "property changes did not mark the document dirty");

    QVariantMap edited = properties->scriptInfoValues();
    CHECK(edited.value(QStringLiteral("Title")).toString() == QStringLiteral("New title"),
          "Title was not applied");
    CHECK(edited.value(QStringLiteral("Original Script")).toString() == QStringLiteral("S1")
              && edited.value(QStringLiteral("Original Translation")).toString() == QStringLiteral("T1")
              && edited.value(QStringLiteral("Original Editing")).toString() == QStringLiteral("E1")
              && edited.value(QStringLiteral("Original Timing")).toString() == QStringLiteral("Ti1")
              && edited.value(QStringLiteral("Synch Point")).toString() == QStringLiteral("Sync1")
              && edited.value(QStringLiteral("Script Updated By")).toString() == QStringLiteral("U1")
              && edited.value(QStringLiteral("Update Details")).toString() == QStringLiteral("D1"),
          "one of the Script Info fields was not applied");
    CHECK(edited.value(QStringLiteral("PlayResX")).toString() == QStringLiteral("800")
              && edited.value(QStringLiteral("PlayResY")).toString() == QStringLiteral("450"),
          "script resolution was not applied");
    CHECK(edited.value(QStringLiteral("LayoutResX")).toString() == QStringLiteral("1024")
              && edited.value(QStringLiteral("LayoutResY")).toString() == QStringLiteral("576"),
          "layout resolution was not applied");
    CHECK(edited.value(QStringLiteral("WrapStyle")).toString() == QStringLiteral("2"),
          "WrapStyle was not applied");
    CHECK(edited.value(QStringLiteral("ScaledBorderAndShadow")).toString() == QStringLiteral("no"),
          "ScaledBorderAndShadow was not applied");
    CHECK(edited.value(QStringLiteral("YCbCr Matrix")).toString() == QStringLiteral("TV.709"),
          "YCbCr Matrix was not applied");

    // One Ctrl+Z restores the whole form, including the From Video fields.
    undo->undo();
    settle();
    const QVariantMap restored = properties->scriptInfoValues();
    CHECK(restored.value(QStringLiteral("Title")).toString() == QStringLiteral("Original title")
              && restored.value(QStringLiteral("PlayResX")).toString() == QStringLiteral("640")
              && restored.value(QStringLiteral("PlayResY")).toString() == QStringLiteral("360")
              && restored.value(QStringLiteral("LayoutResX")).toString() == QStringLiteral("640")
              && restored.value(QStringLiteral("WrapStyle")).toString() == QStringLiteral("0")
              && restored.value(QStringLiteral("ScaledBorderAndShadow")).toString() == QStringLiteral("yes")
              && restored.value(QStringLiteral("YCbCr Matrix")).toString() == QStringLiteral("TV.601"),
          "one undo did not restore the whole Script Properties form");
    CHECK(!document->dirty(), "undoing the property change did not restore the clean state");

    // Save + reopen: values survive and the untouched custom field is intact.
    CHECK(properties->applyScriptInfo(edited) > 0, "batched Script Info apply failed");
    const QString editedPath = assets.filePath(QStringLiteral("stage23-edited.ass"));
    CHECK(document->saveLocalPath(editedPath), "cannot save the edited ASS: " << document->lastError());
    const QByteArray saved = readAll(editedPath);
    CHECK(saved.contains("Custom Field: keepme"), "an unrelated [Script Info] field was dropped");
    CHECK(document->openLocalPath(editedPath), "cannot reopen the edited ASS");
    settle();
    const QVariantMap reopened = properties->scriptInfoValues();
    CHECK(reopened.value(QStringLiteral("Title")).toString() == QStringLiteral("New title")
              && reopened.value(QStringLiteral("Original Script")).toString() == QStringLiteral("S1")
              && reopened.value(QStringLiteral("PlayResX")).toString() == QStringLiteral("800")
              && reopened.value(QStringLiteral("LayoutResY")).toString() == QStringLiteral("576")
              && reopened.value(QStringLiteral("YCbCr Matrix")).toString() == QStringLiteral("TV.709")
              && reopened.value(QStringLiteral("ScaledBorderAndShadow")).toString() == QStringLiteral("no"),
          "Script Properties did not survive the ASS round-trip");

    // ---- 2. Dummy video options ------------------------------------------
    CHECK(hotkeys->dispatch(QStringLiteral("video/open/dummy")),
          "video/open/dummy is not registered");
    auto *dummyDialog = namedObject(window, QStringLiteral("dummyVideoDialog"));
    CHECK(dummyDialog && waitVisible(dummyDialog), "Dummy video dialog did not open");
    settle(60);

    auto *dummyWidth = namedObject(dummyDialog, QStringLiteral("dummyWidth"));
    auto *dummyHeight = namedObject(dummyDialog, QStringLiteral("dummyHeight"));
    auto *dummyFps = namedObject(dummyDialog, QStringLiteral("dummyFps"));
    auto *dummyLength = namedObject(dummyDialog, QStringLiteral("dummyLength"));
    auto *dummyPattern = namedObject(dummyDialog, QStringLiteral("dummyPattern"));
    CHECK(dummyWidth && dummyHeight && dummyFps && dummyLength && dummyPattern,
          "Dummy dialog controls are missing");
    dummyWidth->setProperty("value", 800);
    dummyHeight->setProperty("value", 600);
    dummyFps->setProperty("text", QStringLiteral("30000/1001"));
    dummyLength->setProperty("value", 100);
    dummyPattern->setProperty("checked", true);
    CHECK(invokeText(dummyDialog, "setChosenColor", QStringLiteral("#112233")),
          "cannot set the Dummy video colour");
    CHECK(QMetaObject::invokeMethod(dummyDialog, "updateDuration"), "cannot update the duration label");    settle(40);
    CHECK(controlText(window, QStringLiteral("dummyDurationLabel")).contains(QStringLiteral("0:00:03.34")),
          "Dummy duration is wrong"
              << controlText(window, QStringLiteral("dummyDurationLabel")));

    CHECK(click(namedObject(dummyDialog, QStringLiteral("dummyOkButton"))),
          "Dummy dialog OK is missing");
    CHECK(waitVisible(dummyDialog, false), "Dummy dialog did not close");
    CHECK(video->hasVideo() && video->isDummyVideo(), "the Dummy video was not opened");
    CHECK(video->videoWidth() == 800 && video->videoHeight() == 600,
          "Dummy resolution is wrong" << video->videoWidth() << video->videoHeight());
    CHECK(video->frameCount() == 100, "Dummy frame count is wrong" << video->frameCount());
    CHECK(std::abs(video->fps() - 30000.0 / 1001.0) < 0.01, "Dummy FPS is wrong" << video->fps());
    CHECK(video->dummyColor() == QStringLiteral("#112233"), "Dummy colour was not stored");
    CHECK(video->dummyPattern(), "Dummy checkerboard flag was not stored");

    const QVariantMap dummyDefaults = video->dummyVideoDefaults();
    CHECK(dummyDefaults.value(QStringLiteral("width")).toInt() == 800
              && dummyDefaults.value(QStringLiteral("height")).toInt() == 600
              && dummyDefaults.value(QStringLiteral("length")).toInt() == 100
              && dummyDefaults.value(QStringLiteral("fpsString")).toString() == QStringLiteral("30000/1001")
              && dummyDefaults.value(QStringLiteral("color")).toString() == QStringLiteral("#112233")
              && dummyDefaults.value(QStringLiteral("pattern")).toBool(),
          "Dummy video options were not persisted");

    CHECK(hotkeys->dispatch(QStringLiteral("video/open/dummy")),
          "cannot reopen the Dummy dialog");
    CHECK(waitVisible(dummyDialog), "reopened Dummy dialog is not visible");
    settle(40);
    CHECK(dummyWidth->property("value").toInt() == 800
              && dummyHeight->property("value").toInt() == 600
              && textOf(dummyFps) == QStringLiteral("30000/1001"),
          "Dummy dialog did not reload the persisted values");
    CHECK(click(namedObject(dummyDialog, QStringLiteral("dummyCancelButton"))),
          "Dummy Cancel is missing");
    CHECK(waitVisible(dummyDialog, false), "Dummy dialog did not close on Cancel");

    // ---- 3. Open Autosaved Subtitles -------------------------------------
    const QDir autosaveDir(assets.filePath(QStringLiteral("autosave")));
    const QDir emptyDir(assets.filePath(QStringLiteral("empty-autosave")));
    CHECK(QDir().mkpath(autosaveDir.path()) && QDir().mkpath(emptyDir.path()),
          "cannot create the autosave directories");
    CHECK(preferences->setOption(QStringLiteral("Path/Auto/Save"), autosaveDir.path()),
          "cannot point Path/Auto/Save at the fixture directory");

    const QString oldPath = autosaveDir.filePath(QStringLiteral("旧版.2026-01-01-10-00-00-000.AUTOSAVE.ass"));
    const QString newPath = autosaveDir.filePath(QStringLiteral("新版.2026-02-02-11-11-11-111.AUTOSAVE.ass"));
    CHECK(writeAll(oldPath, QByteArray(kAutosaveOld)) && writeAll(newPath, QByteArray(kAutosaveNew)),
          "cannot write the autosave fixtures");
    const QDateTime oldTime(QDate(2026, 1, 1), QTime(10, 0, 0));
    const QDateTime newTime(QDate(2026, 2, 2), QTime(11, 11, 11));
    {
        QFile oldFile(oldPath);
        QFile newFile(newPath);
        CHECK(oldFile.open(QIODevice::ReadWrite) && newFile.open(QIODevice::ReadWrite),
              "cannot open the autosave fixtures for timestamping");
        oldFile.setFileTime(oldTime, QFileDevice::FileModificationTime);
        newFile.setFileTime(newTime, QFileDevice::FileModificationTime);
    }
    const QByteArray newBefore = readAll(newPath);

    QVariantList autosaves = document->autosaveFiles();
    CHECK(autosaves.size() == 2, "unexpected autosave count" << autosaves.size());
    const QVariantMap newest = autosaves.at(0).toMap();
    const QVariantMap oldest = autosaves.at(1).toMap();
    CHECK(newest.value(QStringLiteral("path")).toString() == QFileInfo(newPath).absoluteFilePath(),
          "autosaves are not sorted newest-first");
    CHECK(newest.value(QStringLiteral("fileName")).toString().contains(QStringLiteral("新版")),
          "the Chinese autosave name was mangled");
    CHECK(newest.value(QStringLiteral("name")).toString().contains(QStringLiteral("新版"))
              && newest.value(QStringLiteral("name")).toString().endsWith(QStringLiteral(".ass")),
          "the autosave display name is wrong"
              << newest.value(QStringLiteral("name")).toString());
    CHECK(oldest.value(QStringLiteral("path")).toString() == QFileInfo(oldPath).absoluteFilePath(),
          "the older autosave is in the wrong position");
    CHECK(!newest.value(QStringLiteral("modified")).toString().isEmpty()
              && newest.value(QStringLiteral("size")).toString().contains(QStringLiteral("B")),
          "autosave metadata is incomplete");

    CHECK(hotkeys->dispatch(QStringLiteral("subtitle/open/autosave")),
          "subtitle/open/autosave is not registered");
    auto *autosaveDialog = namedObject(window, QStringLiteral("autosaveDialog"));
    CHECK(autosaveDialog && waitVisible(autosaveDialog), "Autosave dialog did not open");
    settle(60);
    CHECK(autosaveDialog->property("files").toList().size() == 2,
          "Autosave dialog did not list both files");
    auto *autosaveOpen = namedObject(autosaveDialog, QStringLiteral("autosaveOpenButton"));
    CHECK(autosaveOpen && autosaveOpen->property("enabled").toBool(),
          "Open is disabled with a non-empty autosave list");
    CHECK(click(autosaveOpen), "cannot click Open in the autosave dialog");
    settle(120);
    CHECK(grid->lineCount() == 1, "the autosave was not loaded" << grid->lineCount());
    CHECK(document->displayName().contains(QStringLiteral("新版")),
          "the recovered document lost its name" << document->displayName());
    CHECK(document->displayName().contains(QStringLiteral("Autosaved")),
          "the recovered document is not marked as an autosave" << document->displayName());
    CHECK(document->filePath().isEmpty(),
          "the autosave path became the Save target: " << document->filePath());
    CHECK(document->displayName() == QStringLiteral("新版.ass [Autosaved]"),
          "unexpected recovered display name" << document->displayName());
    CHECK(QString::fromStdString(grid->dialogueAt(0)->Text).contains(QStringLiteral("自动保存最新")),
          "the newest autosave content was not loaded");
    CHECK(readAll(newPath) == newBefore, "opening the autosave modified the original file");

    // Empty directory: friendly message and a disabled Open button.
    CHECK(preferences->setOption(QStringLiteral("Path/Auto/Save"), emptyDir.path()),
          "cannot point Path/Auto/Save at the empty fixture directory");
    CHECK(hotkeys->dispatch(QStringLiteral("subtitle/open/autosave")),
          "cannot reopen the autosave dialog");
    CHECK(waitVisible(autosaveDialog), "autosave dialog did not reopen");
    settle(40);
    CHECK(autosaveDialog->property("files").toList().isEmpty(),
          "the empty directory produced autosave entries");
    CHECK(!autosaveOpen->property("enabled").toBool(),
          "Open stays enabled when the autosave directory is empty");
    CHECK(namedObject(autosaveDialog, QStringLiteral("autosaveEmptyLabel"))->property("visible").toBool(),
          "the empty-directory hint is not visible");
    CHECK(click(namedObject(autosaveDialog, QStringLiteral("autosaveCancelButton"))),
          "autosave Cancel is missing");
    CHECK(waitVisible(autosaveDialog, false), "autosave dialog did not close");

    // Dirty guard: a dirty document asks before the autosave replaces it.
    CHECK(preferences->setOption(QStringLiteral("Path/Auto/Save"), autosaveDir.path()),
          "cannot restore the populated autosave directory");
    CHECK(grid->insertAfter(0) >= 0, "cannot dirty the document");
    settle();
    CHECK(document->dirty(), "the document is not dirty before the guard check");
    CHECK(hotkeys->dispatch(QStringLiteral("subtitle/open/autosave")) &&
              waitVisible(autosaveDialog), "cannot open the autosave dialog for the guard check");
    settle(40);
    CHECK(click(autosaveOpen), "cannot click Open for the guard check");
    settle(80);
    auto *unsaved = namedObject(window, QStringLiteral("unsavedDialog"));
    CHECK(unsaved && unsaved->property("visible").toBool(),
          "opening an autosave over a dirty document did not show the unsaved-changes guard");
    QMetaObject::invokeMethod(unsaved, "close");
    window->setProperty("pendingAction", QString());
    settle();

    // ---- 4. Video Details -------------------------------------------------
    CHECK(document->openLocalPath(assPath), "cannot reopen the fixture for Video Details");
    settle();
    CHECK(video->openDummyVideo(640, 360, 24.0, kFrameCount), "cannot open the details video");
    settle();
    const QString timecodesPath = assets.filePath(QStringLiteral("stage23-vfr.txt"));
    const QString keyframesPath = assets.filePath(QStringLiteral("stage23-keyframes.txt"));
    CHECK(writeAll(timecodesPath, vfrTimecodes()) && writeAll(keyframesPath, keyframeFile({0, 24, 120, 239})),
          "cannot write the timecodes/keyframes fixtures");
    CHECK(video->loadTimecodesFile(timecodesPath), "cannot load the VFR timecodes");
    CHECK(video->loadKeyframesFile(keyframesPath), "cannot load the external keyframes");
    settle(60);

    CHECK(video->videoDetailsText().contains(QStringLiteral("DummyVideoProvider")),
          "Video Details does not report the provider");
    CHECK(video->videoDetailsText().contains(QStringLiteral("VFR")),
          "Video Details does not report VFR");
    CHECK(video->videoDetailsText().contains(QStringLiteral("External")),
          "Video Details does not report the external keyframe source");
    CHECK(video->videoDetailsText().contains(QStringLiteral("16:9")),
          "Video Details does not report the native aspect ratio");
    CHECK(video->videoDetailsText().contains(QStringLiteral("0:00:10.80")),
          "Video Details does not report the VFR duration"
              << video->videoDetailsText());
    CHECK(video->videoDetailsText().contains(QStringLiteral("Color space")),
          "Video Details does not report the colour space");

    video->setAspectRatio(2);
    settle();
    CHECK(video->aspectRatioText().contains(QStringLiteral("Widescreen")),
          "Video Details does not report the AR mode");
    video->setCustomAspectRatio(QStringLiteral("2.35"));
    settle();
    CHECK(video->aspectRatioText().contains(QStringLiteral("Custom"))
              && video->displayWidth() == 846,
          "Video Details does not report the custom DAR" << video->displayWidth());

    CHECK(hotkeys->dispatch(QStringLiteral("video/details")),
          "video/details is not registered");
    auto *detailsDialog = namedObject(window, QStringLiteral("videoDetailsDialog"));
    CHECK(detailsDialog && waitVisible(detailsDialog), "Video Details dialog did not open");
    settle(80);
    CHECK(detailsDialog->property("detailRowCount").toInt() == 14,
          "Video Details does not display all fields"
              << detailsDialog->property("detailRowCount").toInt());
    const QString summary = detailsDialog->property("summaryText").toString();
    CHECK(summary.contains(QStringLiteral("VFR")) &&
              summary.contains(QStringLiteral("External")) &&
              summary.contains(QStringLiteral("0:00:10.80")) &&
              summary.contains(QStringLiteral("Custom")) &&
              summary.contains(QStringLiteral("Color space")),
          "Video Details summary is incomplete");
    CHECK(click(namedObject(window, QStringLiteral("videoDetailsCopyButton"))),
          "Video Details Copy is missing");
    CHECK(QGuiApplication::clipboard()->text() == video->videoDetailsText(),
          "Copy did not write the full details text to the clipboard");
    CHECK(click(namedObject(window, QStringLiteral("videoDetailsCloseButton"))),
          "Video Details Close is missing");
    CHECK(waitVisible(detailsDialog, false), "Video Details dialog did not close");
    video->setAspectRatio(0);
    settle();

    // ---- 5. ColorPicker ---------------------------------------------------
    // Start from a clean document so one undo proves the single-commit path.
    CHECK(document->openLocalPath(assPath), "cannot reopen the fixture for the colour tests");
    settle();
    CHECK(!document->dirty(), "the fixture did not reset to a clean state");
    const QString originalPrimary = styles->primaryColor();
    const int originalAlpha = styles->primaryAlpha();

    CHECK(hotkeys->dispatch(QStringLiteral("tool/style/manager")),
          "cannot open the Styles Manager");
    auto *stylesWindow = topLevelWindow(QStringLiteral("automationStylesWindow"));
    CHECK(stylesWindow && waitVisible(stylesWindow), "Styles Manager did not open");
    settle(60);
    auto *primarySwatch = namedObject(stylesWindow, QStringLiteral("stylePrimarySwatch"));
    CHECK(primarySwatch, "the primary colour swatch is missing");
    CHECK(QMetaObject::invokeMethod(stylesWindow, "pickStyleColor", Q_ARG(QVariant, QVariant(0))),
          "the swatch click handler is missing");
    auto *picker = namedObject(stylesWindow, QStringLiteral("colorPickerDialog"));
    CHECK(picker && waitVisible(picker), "ColorPickerDialog did not open from Styles");
    settle(60);
    CHECK(picker->property("red").toInt() == QColor(originalPrimary).red()
              && picker->property("green").toInt() == QColor(originalPrimary).green()
              && picker->property("blue").toInt() == QColor(originalPrimary).blue(),
          "the picker did not start from the style colour");
    CHECK(!document->dirty(), "opening the picker marked the document dirty");

    // RGB/HSV/hex linkage and the SV/hue/alpha mouse handlers.
    CHECK(QMetaObject::invokeMethod(picker, "setHex", Q_ARG(QVariant, QVariant(QStringLiteral("#FF0000")))),
          "setHex failed");
    settle(20);
    CHECK(picker->property("red").toInt() == 255 && picker->property("green").toInt() == 0
              && picker->property("blue").toInt() == 0,
          "hex input did not update RGB");
    CHECK(picker->property("hue").toInt() == 0, "hex input did not update HSV");
    CHECK(QMetaObject::invokeMethod(picker, "setHsvComponent",
                                    Q_ARG(QVariant, QVariant(0)), Q_ARG(QVariant, QVariant(120))),
          "setHsvComponent failed");
    settle(20);
    CHECK(picker->property("hue").toInt() == 120, "HSV hue input was not applied");
    CHECK(picker->property("green").toInt() > picker->property("red").toInt(),
          "HSV hue did not update RGB");
    CHECK(QMetaObject::invokeMethod(picker, "setRgbComponent",
                                    Q_ARG(QVariant, QVariant(2)), Q_ARG(QVariant, QVariant(64))),
          "setRgbComponent failed");
    settle(20);
    CHECK(picker->property("blue").toInt() == 64, "RGB input was not applied");
    CHECK(invokeDouble1(picker, "chooseHue", 0.5), "chooseHue failed");
    settle(20);
    CHECK(picker->property("hue").toInt() == 180, "the hue bar handler did not set hue"
              << picker->property("hue").toInt());
    CHECK(QMetaObject::invokeMethod(picker, "chooseSv",
                                    Q_ARG(QVariant, QVariant(1.0)), Q_ARG(QVariant, QVariant(0.0))),
          "chooseSv failed");
    settle(20);
    CHECK(picker->property("saturation").toInt() == 255
              && picker->property("hsvValue").toInt() == 255,
          "the SV square handler did not set saturation/value");
    CHECK(QMetaObject::invokeMethod(picker, "chooseAlpha", Q_ARG(QVariant, QVariant(0.8))),
          "chooseAlpha failed");
    settle(20);
    CHECK(picker->property("alphaValue").toInt() == 51, "the alpha slider handler is wrong"
              << picker->property("alphaValue").toInt());

    CHECK(QMetaObject::invokeMethod(picker, "setHex", Q_ARG(QVariant, QVariant(QStringLiteral("#112233")))),
          "final setHex failed");
    CHECK(QMetaObject::invokeMethod(picker, "chooseAlpha", Q_ARG(QVariant, QVariant(0.8))),
          "final chooseAlpha failed");
    CHECK(click(namedObject(picker, QStringLiteral("colorPickerOkButton"))),
          "ColorPicker OK is missing");
    CHECK(waitVisible(picker, false), "ColorPicker did not close on OK");
    CHECK(styles->primaryColor() == QStringLiteral("#112233"),
          "the picked colour was not written to the style" << styles->primaryColor());
    CHECK(styles->primaryAlpha() == 51, "the picked alpha was not written" << styles->primaryAlpha());
    CHECK(document->dirty(), "the picked colour did not dirty the document");
    undo->undo();
    settle();
    CHECK(styles->primaryColor() == originalPrimary && styles->primaryAlpha() == originalAlpha,
          "one undo did not restore both colour and alpha");
    CHECK(!document->dirty() && !undo->canUndo(),
          "picking a colour produced more than one undo step");

    // Recent colours are prepended, de-duplicated and persisted to the option.
    CHECK(colors->recentColors().contains(QStringLiteral("#112233")),
          "the recent colour list did not record the pick");
    {
        ColorPickerViewModel reread;
        CHECK(reread.recentColors().contains(QStringLiteral("#112233")),
              "the recent colour list was not persisted to the configuration");
    }

    // Cancel must not touch the style nor dirty the document.
    CHECK(QMetaObject::invokeMethod(stylesWindow, "pickStyleColor", Q_ARG(QVariant, QVariant(0))),
          "cannot reopen the picker from Styles");
    CHECK(waitVisible(picker), "the picker did not reopen");
    settle(40);
    CHECK(QMetaObject::invokeMethod(picker, "setHex", Q_ARG(QVariant, QVariant(QStringLiteral("#ABCDEF")))),
          "setHex on the reopened picker failed");
    CHECK(click(namedObject(picker, QStringLiteral("colorPickerCancelButton"))),
          "ColorPicker Cancel is missing");
    CHECK(waitVisible(picker, false), "the picker did not close on Cancel");
    CHECK(styles->primaryColor() == originalPrimary && !document->dirty(),
          "Cancel changed the style or dirtied the document");

    // ASS alpha mode: the spin shows transparency and the slider maps it back.
    CHECK(QMetaObject::invokeMethod(stylesWindow, "pickStyleColor", Q_ARG(QVariant, QVariant(0))),
          "cannot open the picker for the ASS alpha test");
    CHECK(waitVisible(picker), "the picker did not open for the ASS alpha test");
    settle(40);
    picker->setProperty("alphaMode", 2);
    picker->setProperty("initialOpacity", 64);
    CHECK(QMetaObject::invokeMethod(picker, "setOpacityFromSpin", Q_ARG(QVariant, QVariant(191))),
          "setOpacityFromSpin failed");
    CHECK(picker->property("alphaValue").toInt() == 64,
          "ASS transparency was not converted to opacity");
    CHECK(QMetaObject::invokeMethod(picker, "chooseAlpha", Q_ARG(QVariant, QVariant(0.75))),
          "chooseAlpha failed in ASS mode");
    CHECK(picker->property("alphaValue").toInt() == 64,
          "the ASS alpha slider mapping is wrong" << picker->property("alphaValue").toInt());
    CHECK(click(namedObject(picker, QStringLiteral("colorPickerCancelButton"))),
          "cannot cancel the ASS alpha test");
    CHECK(waitVisible(picker, false), "the ASS alpha picker did not close");

    // Dummy Video: clicking the colour swatch opens the same picker.
    CHECK(hotkeys->dispatch(QStringLiteral("video/open/dummy")) && waitVisible(dummyDialog),
          "cannot open the Dummy dialog for the colour test");
    settle(40);
    CHECK(QMetaObject::invokeMethod(dummyDialog, "pickColor"),
          "the Dummy colour swatch handler is missing");
    auto *mainPicker = namedObject(window, QStringLiteral("colorPickerDialog"));
    CHECK(mainPicker && waitVisible(mainPicker), "the Dummy picker did not open");
    settle(40);
    CHECK(QMetaObject::invokeMethod(mainPicker, "setHex",
                                    Q_ARG(QVariant, QVariant(QStringLiteral("#445566")))),
          "cannot set the Dummy colour in the picker");
    CHECK(click(namedObject(mainPicker, QStringLiteral("colorPickerOkButton"))),
          "cannot accept the Dummy colour");
    CHECK(waitVisible(mainPicker, false), "the Dummy colour picker did not close");
    CHECK(dummyDialog->property("chosenColor").toString() == QStringLiteral("#445566"),
          "the Dummy dialog did not receive the picked colour");
    CHECK(click(namedObject(dummyDialog, QStringLiteral("dummyCancelButton"))),
          "cannot close the Dummy dialog");
    CHECK(waitVisible(dummyDialog, false), "the Dummy dialog did not close");

    // Preferences -> Colors: the swatch opens the picker next to the hex input.
    CHECK(preferences->setColorOverridesEnabled(QStringLiteral("audio"), true),
          "cannot enable the audio colour override");
    CHECK(hotkeys->dispatch(QStringLiteral("app/options")), "cannot open Preferences");
    auto *prefsWindow = topLevelWindow(QStringLiteral("preferencesWindow"));
    CHECK(prefsWindow && waitVisible(prefsWindow), "Preferences did not open");
    preferences->setPreferencePage(8);
    settle(100);
    const QString audioKey = QStringLiteral("Colour/Audio Display/Play Cursor");
    auto *prefsSwatch = visualItem(prefsWindow->contentItem(),
                                   QStringLiteral("colorSwatch/") + audioKey);
    CHECK(prefsSwatch, "the Preferences colour swatch is missing");
    CHECK(QMetaObject::invokeMethod(prefsWindow, "pickPreferenceColor",
                                    Q_ARG(QVariant, QVariant(audioKey)),
                                    Q_ARG(QVariant, QVariant(QStringLiteral("#000000")))),
          "the Preferences swatch handler is missing");
    auto *prefsPicker = namedObject(prefsWindow, QStringLiteral("colorPickerDialog"));
    CHECK(prefsPicker && waitVisible(prefsPicker), "the Preferences picker did not open");
    settle(40);
    CHECK(QMetaObject::invokeMethod(prefsPicker, "setHex",
                                    Q_ARG(QVariant, QVariant(QStringLiteral("#AABBCC")))),
          "cannot set the Preferences colour");
    CHECK(click(namedObject(prefsPicker, QStringLiteral("colorPickerOkButton"))),
          "cannot accept the Preferences colour");
    CHECK(waitVisible(prefsPicker, false), "the Preferences picker did not close");
    const QColor prefColor = preferences->option(audioKey).value<QColor>();
    CHECK(prefColor.isValid() && prefColor == QColor(QStringLiteral("#AABBCC")),
          "the Preferences colour option was not updated" << prefColor);
    CHECK(!document->dirty(), "editing a Preferences colour dirtied the document");
    CHECK(visualItem(prefsWindow->contentItem(), audioKey),
          "the existing hex input disappeared when the swatch was added");
    CHECK(preferences->setColorOverridesEnabled(QStringLiteral("audio"), false),
          "cannot disable the audio colour override");
    prefsWindow->close();
    settle();

    // ---- Screenshots ------------------------------------------------------
    const auto shots = qEnvironmentVariable("AEGISUB_STAGE23_SCREENSHOTS");
    if (!shots.isEmpty()) {
        CHECK(QDir().mkpath(shots), "cannot create the screenshot directory");
        CHECK(preferences->setOption(QStringLiteral("Path/Auto/Save"), autosaveDir.path()),
              "cannot restore the autosave directory for screenshots");
        for (bool dark : {true, false}) {
            theme->setDarkMode(dark);
            settle(120);
            const QString suffix = dark ? QStringLiteral("-dark.png") : QStringLiteral("-light.png");

            // Properties (a top-level window of its own).
            CHECK(hotkeys->dispatch(QStringLiteral("subtitle/properties")) &&
                      waitVisible(namedObject(window, QStringLiteral("propertiesWindow"))),
                  "cannot open Properties for the screenshot");
            settle(150);
            saveScreenshot(qobject_cast<QQuickWindow *>(
                               namedObject(window, QStringLiteral("propertiesWindow"))),
                           shots, QStringLiteral("stage23-properties") + suffix);
            qobject_cast<QQuickWindow *>(
                namedObject(window, QStringLiteral("propertiesWindow")))->close();
            settle(80);

            // Dummy video options (in-window dialog).
            CHECK(hotkeys->dispatch(QStringLiteral("video/open/dummy")) &&
                      waitVisible(dummyDialog), "cannot open Dummy for the screenshot");
            settle(150);
            saveScreenshot(window, shots, QStringLiteral("stage23-dummy-video") + suffix);
            click(namedObject(dummyDialog, QStringLiteral("dummyCancelButton")));
            waitVisible(dummyDialog, false);
            settle(80);

            // Autosave list.
            CHECK(hotkeys->dispatch(QStringLiteral("subtitle/open/autosave")) &&
                      waitVisible(autosaveDialog), "cannot open Autosave for the screenshot");
            settle(150);
            saveScreenshot(window, shots, QStringLiteral("stage23-autosave") + suffix);
            click(namedObject(autosaveDialog, QStringLiteral("autosaveCancelButton")));
            waitVisible(autosaveDialog, false);
            settle(80);

            // Video details (the video from the details test is still open).
            CHECK(hotkeys->dispatch(QStringLiteral("video/details")) &&
                      waitVisible(detailsDialog), "cannot open Video Details for the screenshot");
            settle(150);
            saveScreenshot(window, shots, QStringLiteral("stage23-video-details") + suffix);
            click(namedObject(window, QStringLiteral("videoDetailsCloseButton")));
            waitVisible(detailsDialog, false);
            settle(80);

            // ColorPicker over the Styles Manager.
            CHECK(hotkeys->dispatch(QStringLiteral("tool/style/manager")) &&
                      waitVisible(stylesWindow), "cannot open Styles for the screenshot");
            settle(100);
            CHECK(QMetaObject::invokeMethod(stylesWindow, "pickStyleColor",
                                            Q_ARG(QVariant, QVariant(0))),
                  "cannot open the ColorPicker for the screenshot");
            settle(150);
            saveScreenshot(stylesWindow, shots, QStringLiteral("stage23-colorpicker") + suffix);
            click(namedObject(stylesWindow, QStringLiteral("colorPickerCancelButton")));
            waitVisible(namedObject(stylesWindow, QStringLiteral("colorPickerDialog")), false);
            stylesWindow->close();
            settle(120);
        }
        theme->setDarkMode(true);
        settle(80);
    }

    window->close();
    settle(120);
    qInfo() << "Stage 23 integration test passed";
    return 0;
}
