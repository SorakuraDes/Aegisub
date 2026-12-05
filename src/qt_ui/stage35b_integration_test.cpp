#include "../ass_dialogue.h"
#include "../ass_style.h"
#include "../options.h"
#include "../resolution_resampler.h"

#include "automation/automation_vm.h"
#include "stage17a_attachments_test.h"
#include "viewmodels/document_vm.h"
#include "viewmodels/preferences_vm.h"
#include "viewmodels/properties_vm.h"
#include "viewmodels/resample_vm.h"
#include "viewmodels/styles_vm.h"
#include "viewmodels/subtitle_grid_model.h"
#include "viewmodels/theme_vm.h"
#include "viewmodels/translation_service.h"
#include "viewmodels/undo_manager.h"
#include "viewmodels/video_vm.h"

#include <QColor>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJSValue>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlExpression>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QUrl>
#include <QtTest/QTest>

#include <cmath>

namespace {
using namespace stage17a_attachments_test;

constexpr int kTimeout = 6000;

#define CHECK(condition, message) do { if (!(condition)) { \
    qCritical() << "Stage 35B:" << __LINE__ << message; return 1; \
} } while (false)

void settle(int ms = 60) {
    QCoreApplication::processEvents();
    QTest::qWait(ms);
    QCoreApplication::processEvents();
}

bool insideItem(QQuickItem *child, QQuickItem *parent) {
    if (!child || !parent || !child->isVisible() || child->width() <= 0 || child->height() <= 0)
        return false;
    const QPointF tl = child->mapToItem(parent, QPointF(0, 0));
    return tl.x() >= -1.0 && tl.y() >= -1.0
        && tl.x() + child->width() <= parent->width() + 1.0
        && tl.y() + child->height() <= parent->height() + 1.0;
}

double luminance(const QColor &color) {
    const auto linear = [](double channel) {
        return channel <= 0.04045 ? channel / 12.92 : std::pow((channel + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * linear(color.redF()) + 0.7152 * linear(color.greenF()) + 0.0722 * linear(color.blueF());
}

double contrastRatio(const QColor &a, const QColor &b) {
    const double first = luminance(a), second = luminance(b);
    return (qMax(first, second) + 0.05) / (qMin(first, second) + 0.05);
}

QQuickItem *visualChild(QQuickItem *item, const QString &name) {
    if (!item) return nullptr;
    if (item->objectName() == name) return item;
    for (auto *child : item->childItems())
        if (auto *match = visualChild(child, name)) return match;
    return nullptr;
}

QObject *namedObject(QObject *owner, const QString &name) {
    if (!owner) return nullptr;
    if (auto *child = owner->findChild<QObject *>(name)) return child;
    if (auto *item = qobject_cast<QQuickItem *>(owner)) return visualChild(item, name);
    if (auto *window = qobject_cast<QQuickWindow *>(owner))
        if (auto *match = visualChild(window->contentItem(), name)) return match;
    for (const char *section : {"contentItem", "footer", "header"}) {
        if (auto *secObj = object(owner->property(section)))
            if (auto *match = namedObject(secObj, name)) return match;
    }
    if (qmlContext(owner)) {
        QQmlExpression expr(qmlContext(owner), owner, name);
        if (auto *candidate = object(expr.evaluate()))
            if (candidate->objectName() == name) return candidate;
    }
    return nullptr;
}

bool clickItem(QObject *control) {
    auto *item = qobject_cast<QQuickItem *>(control);
    if (!item || !item->window() || !item->isVisible() || !item->isEnabled()
        || item->width() <= 0 || item->height() <= 0)
        return false;
    const QPoint pt = item->mapToScene(QPointF(item->width() / 2.0, item->height() / 2.0)).toPoint();
    QTest::mouseClick(item->window(), Qt::LeftButton, Qt::NoModifier, pt);
    return true;
}

QByteArray buildMinimalY4m(int width, int height, int fpsNum = 24, int fpsDen = 1, int frames = 4) {
    QByteArray data = QStringLiteral("YUV4MPEG2 W%1 H%2 F%3:%4 Ip C420\n")
                          .arg(width).arg(height).arg(fpsNum).arg(fpsDen).toLatin1();
    const int frameBytes = width * height + 2 * ((width / 2) * (height / 2));
    const QByteArray payload(frameBytes, '\x80');
    for (int i = 0; i < frames; ++i) {
        data.append("FRAME\n");
        data.append(payload);
    }
    return data;
}

bool writeTextFile(const QString &path, const QByteArray &bytes) {
    QFile f(path);
    return f.open(QIODevice::WriteOnly | QIODevice::Truncate) && f.write(bytes) == bytes.size();
}

QByteArray readTextFile(const QString &path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray{};
}

bool saveShot(QQuickWindow *window, const QString &dir, const QString &name) {
    if (dir.isEmpty() || !window)
        return true;
    const QImage img = window->grabWindow();
    return !img.isNull() && img.save(QDir(dir).filePath(name));
}

bool finishExport(aegisub_qt::automation::AutomationViewModel *automation, QSignalSpy &finished, bool expected) {
    if (!QTest::qWaitFor([&] { return !finished.isEmpty() && !automation->busy(); }, kTimeout))
        return false;
    const bool ok = finished.takeFirst().value(0).toBool();
    return ok == expected;
}

bool checkNoTextTruncation(QQuickItem *root, const QString &contextTag) {
    if (!root) return false;
    QList<QQuickItem *> stack{root};
    while (!stack.isEmpty()) {
        QQuickItem *cur = stack.takeLast();
        if (!cur->isVisible()) continue;
        if (cur->property("truncated").isValid() && cur->property("truncated").toBool()) {
            qCritical() << "Stage 35B: truncated text in" << contextTag << cur->objectName() << cur->property("text");
            return false;
        }
        for (auto *child : cur->childItems())
            stack.push_back(child);
    }
    return true;
}

} // namespace

int runStage35BIntegrationTest(QQmlApplicationEngine &engine) {
    auto *ctx = engine.rootContext();
    const auto vm = [&](const char *name) { return object(ctx->contextProperty(QLatin1String(name))); };
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
    auto *prefs = qobject_cast<PreferencesViewModel *>(vm("preferencesVM"));
    auto *i18n = qobject_cast<TranslationService *>(vm("i18n"));
    auto *theme = qobject_cast<ThemeViewModel *>(vm("themeVM"));
    auto *document = qobject_cast<DocumentViewModel *>(vm("documentVM"));
    auto *grid = qobject_cast<SubtitleGridModel *>(vm("gridModel"));
    auto *props = qobject_cast<PropertiesViewModel *>(vm("propertiesVM"));
    auto *styles = qobject_cast<StylesViewModel *>(vm("stylesVM"));
    auto *resample = qobject_cast<ResampleViewModel *>(vm("resampleVM"));
    auto *undo = qobject_cast<UndoManager *>(vm("undoVM"));
    auto *video = qobject_cast<VideoViewModel *>(vm("videoVM"));
    auto *automation = qobject_cast<aegisub_qt::automation::AutomationViewModel *>(vm("automationVM"));
    CHECK(window && prefs && i18n && theme && document && grid && props && styles
          && resample && undo && video && automation,
          "missing VMs or main window");
    CHECK(prefs->setOption(QStringLiteral("App/Auto/Load Linked Files"), 0), "cannot disable linked-file prompt");

    window->resize(1000, 700);
    window->show();
    window->requestActivate();
    settle(80);

    QTemporaryDir tempDir;
    CHECK(tempDir.isValid(), "cannot create temp dir");

    // -------------------------------------------------------------------------
    // 1. Transform Framerate export filter (CFR -> CFR, Reverse, VFR, UI)
    // -------------------------------------------------------------------------
    const QString tfAssPath = tempDir.filePath(QStringLiteral("tf_source.ass"));
    const QByteArray tfAssBytes =
        "[Script Info]\n"
        "ScriptType: v4.00+\n"
        "PlayResX: 1280\n"
        "PlayResY: 720\n"
        "\n"
        "[V4+ Styles]\n"
        "Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, "
        "Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, "
        "Alignment, MarginL, MarginR, MarginV, Encoding\n"
        "Style: Default,Arial,36,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,2,2,10,10,10,1\n"
        "\n"
        "[Events]\n"
        "Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n"
        "Dialogue: 0,0:00:01.00,0:00:05.00,Default,,0,0,0,,{\\move(10,20,300,400,1000,2000)\\t(500,1500,\\alpha&H80&)\\fad(500,500)}MoveLine\n"
        "Dialogue: 0,0:00:02.00,0:00:04.00,Default,,0,0,0,,{\\k100}A{\\k100}B\n";
    CHECK(writeTextFile(tfAssPath, tfAssBytes), "cannot write tf_source.ass");
    CHECK(document->openLocalPath(tfAssPath), "cannot open tf_source.ass");
    settle(40);

    const auto filters = automation->exportFilters();
    bool hasTf = false;
    bool hasFixStyles = false;
    for (const auto &entry : filters) {
        const auto m = entry.toMap();
        if (m.value(QStringLiteral("id")).toInt() == -2) hasTf = true;
        if (m.value(QStringLiteral("id")).toInt() == -1) hasFixStyles = true;
    }
    CHECK(hasTf && hasFixStyles, "exportFilters missing built-in Transform Framerate (-2) or Fix Styles (-1)");

    // First verify CFR-only (Dummy 25fps) disables Variable output radio.
    CHECK(video->openDummyVideo(320, 240, 25.0, 100), "cannot open 25fps dummy video");
    settle(40);
    CHECK(!automation->transformFramerateOutputIsVfr(), "dummy video should report CFR output");

    auto *exportDialog = namedObject(window, QStringLiteral("exportSubtitlesDialog"));
    CHECK(exportDialog && QMetaObject::invokeMethod(exportDialog, "open"), "cannot open ExportSubtitlesDialog");
    CHECK(QTest::qWaitFor([&] { return exportDialog->property("opened").toBool(); }, kTimeout),
          "ExportSubtitlesDialog did not open");
    settle(60);

    auto *tfCheckbox = namedObject(exportDialog, QStringLiteral("exportFilter_-2"));
    auto *tfPanel = qobject_cast<QQuickItem *>(namedObject(exportDialog, QStringLiteral("transformFrameratePanel")));
    CHECK(tfCheckbox && tfPanel && !tfPanel->isVisible(), "Transform Framerate panel should be hidden before checking");
    CHECK(clickItem(tfCheckbox) && QTest::qWaitFor([&] { return tfPanel->isVisible(); }, kTimeout),
          "Checking Transform Framerate did not expand parameter panel");
    settle(60);

    auto *tfInputFps = namedObject(exportDialog, QStringLiteral("tfInputFpsField"));
    auto *tfFromVideo = namedObject(exportDialog, QStringLiteral("tfFromVideoButton"));
    auto *tfOutputVfr = namedObject(exportDialog, QStringLiteral("tfOutputVfrRadio"));
    auto *tfOutputCfr = namedObject(exportDialog, QStringLiteral("tfOutputCfrRadio"));
    auto *tfOutputFps = namedObject(exportDialog, QStringLiteral("tfOutputFpsField"));
    auto *tfReverse = namedObject(exportDialog, QStringLiteral("tfReverseCheck"));
    CHECK(tfInputFps && tfFromVideo && tfOutputVfr && tfOutputCfr && tfOutputFps && tfReverse,
          "missing Transform Framerate controls in ExportSubtitlesDialog");
    CHECK(tfFromVideo->property("enabled").toBool(), "From video should be enabled when video is loaded");
    CHECK(!tfOutputVfr->property("enabled").toBool() && tfOutputCfr->property("checked").toBool(),
          "Variable radio should be disabled for CFR dummy video");
    CHECK(tfInputFps->property("text").toString().startsWith(QStringLiteral("25")),
          "Initial input fps did not match 25fps video:" << tfInputFps->property("text"));

    // Close and open real FFMS2 25fps Y4M video to test From video and FFMS2 timecode VFR radio state.
    CHECK(QMetaObject::invokeMethod(exportDialog, "close") &&
          QTest::qWaitFor([&] { return !exportDialog->property("visible").toBool(); }, kTimeout),
          "cannot close ExportSubtitlesDialog");
    const QString y4m25Path = tempDir.filePath(QStringLiteral("tf_25fps.y4m"));
    CHECK(writeTextFile(y4m25Path, buildMinimalY4m(320, 240, 25, 1, 6)), "cannot write tf_25fps.y4m");
    CHECK(video->openLocalPath(y4m25Path), "cannot open tf_25fps.y4m");
    settle(40);
    CHECK(QMetaObject::invokeMethod(exportDialog, "open") &&
          QTest::qWaitFor([&] { return exportDialog->property("opened").toBool(); }, kTimeout),
          "cannot reopen ExportSubtitlesDialog");
    settle(60);
    if (!tfPanel->isVisible()) {
        auto *cb = namedObject(exportDialog, QStringLiteral("exportFilter_-2"));
        CHECK(cb && clickItem(cb) && QTest::qWaitFor([&] { return tfPanel->isVisible(); }, kTimeout),
              "cannot re-check Transform Framerate");
        settle(60);
    }
    CHECK(tfOutputVfr->property("enabled").toBool() && tfOutputVfr->property("checked").toBool(),
          "Variable radio should be enabled and checked when FFMS2 timecodes are active");

    // Modify input FPS and click "From video" to verify restoration from video timecodes.
    CHECK(tfInputFps->setProperty("text", QStringLiteral("23.976")) && clickItem(tfFromVideo),
          "cannot click tfFromVideoButton");
    CHECK(QTest::qWaitFor([&] { return tfInputFps->property("text").toString() == QStringLiteral("25"); }, kTimeout),
          "From video button did not restore 25 fps:" << tfInputFps->property("text"));

    // Verify layout inside ExportSubtitlesDialog.
    auto *exportContent = qobject_cast<QQuickItem *>(object(exportDialog->property("contentItem")));
    CHECK(exportContent && insideItem(tfPanel, exportContent), "Transform Framerate panel overflows ExportSubtitlesDialog");
    CHECK(checkNoTextTruncation(exportContent, QStringLiteral("ExportSubtitlesDialog")), "text truncated in ExportSubtitlesDialog");

    // Capture ExportSubtitlesDialog screenshots if requested.
    const QString shotDir = qEnvironmentVariable("AEGISUB_STAGE35B_SCREENSHOTS");
    if (!shotDir.isEmpty()) {
        QDir().mkpath(shotDir);
        const auto saveExportShots = [&](const QString &lang) {
            CHECK(i18n->setLanguage(lang), "cannot set language");
            settle(80);
            // Re-check Transform Framerate if live retranslation rebuilt model.
            if (!tfPanel->isVisible()) {
                auto *cb = namedObject(exportDialog, QStringLiteral("exportFilter_-2"));
                if (cb) clickItem(cb);
                settle(60);
            }
            theme->setDarkMode(false);
            settle(80);
            CHECK(saveShot(window, shotDir, QStringLiteral("export-tf-%1-light.png").arg(lang)), "save export light shot failed");
            theme->setDarkMode(true);
            settle(80);
            CHECK(saveShot(window, shotDir, QStringLiteral("export-tf-%1-dark.png").arg(lang)), "save export dark shot failed");
            return 0;
        };
        if (saveExportShots(QStringLiteral("en_US")) != 0) return 1;
        if (saveExportShots(QStringLiteral("zh_CN")) != 0) return 1;
        CHECK(i18n->setLanguage(QStringLiteral("en_US")), "cannot restore en_US");
        settle(60);
    }

    CHECK(QMetaObject::invokeMethod(exportDialog, "close") &&
          QTest::qWaitFor([&] { return !exportDialog->property("visible").toBool(); }, kTimeout),
          "cannot close ExportSubtitlesDialog");

    // Execute CFR -> CFR export with Reverse (24.0 -> 25.0 reversed => Input=25.0, Output=24.0 => times * 24/25).
    QSignalSpy exportFinished(automation, &aegisub_qt::automation::AutomationViewModel::operationFinished);
    QStringList exportErrors;
    QObject::connect(automation, &aegisub_qt::automation::AutomationViewModel::executionError,
                     [&](const QString &msg) { exportErrors << msg; });

    const QString exportedCfrPath = tempDir.filePath(QStringLiteral("exported_cfr.ass"));
    const QVariantMap cfrOpts{
        {QStringLiteral("inputFps"), QStringLiteral("24.0")},
        {QStringLiteral("outputVfr"), false},
        {QStringLiteral("outputFps"), QStringLiteral("25.0")},
        {QStringLiteral("reverse"), true}
    };
    CHECK(automation->exportSubtitles(QUrl::fromLocalFile(exportedCfrPath), QStringLiteral("Unicode (UTF-8)"),
                                      {QVariant(-2)}, cfrOpts),
          "failed to start CFR Transform Framerate export");
    CHECK(finishExport(automation, exportFinished, true) && exportErrors.isEmpty(),
          "CFR export failed:" << exportErrors);

    const QString cfrOut = QString::fromUtf8(readTextFile(exportedCfrPath));
    // Line 1: 1000ms * 24/25 = 960ms (0:00:00.96), 5000ms * 24/25 = 4800ms (0:00:04.80).
    // \move t1: ConvertTime(1000+1000) - 960 = 1920 - 960 = 960; t2: ConvertTime(3000) - 960 = 2880 - 960 = 1920.
    // \t t1: ConvertTime(1500) - 960 = 1440 - 960 = 480; t2: ConvertTime(2500) - 960 = 2400 - 960 = 1440.
    // \fad(500,500): t1 = 1440 - 960 = 480; t2 = 4800 - ConvertTime(4500) = 4800 - 4320 = 480.
    CHECK(cfrOut.contains(QStringLiteral("Dialogue: 0,0:00:00.96,0:00:04.80,Default,,0,0,0,,{\\move(10,20,300,400,960,1920)\\t(480,1440,\\alpha&H80&)\\fad(480,480)}MoveLine")),
          "CFR Reverse Transform Framerate line 1 mismatch:\n" << cfrOut);
    // Line 2: 2000ms -> 1920ms (0:00:01.92), 4000ms -> 3840ms (0:00:03.84); \k100 -> \k96.
    CHECK(cfrOut.contains(QStringLiteral("Dialogue: 0,0:00:01.92,0:00:03.84,Default,,0,0,0,,{\\k96}A{\\k96}B")),
          "CFR Reverse Transform Framerate karaoke line mismatch:\n" << cfrOut);
    // Live document must remain untouched!
    CHECK(!document->dirty() && grid->rowCount() == 2
          && grid->dialogueAt(0)->Start == 1000 && grid->dialogueAt(0)->End == 5000
          && grid->dialogueAt(0)->Text.get().find("\\move(10,20,300,400,1000,2000)") != std::string::npos,
          "Transform Framerate export polluted the live document");

    // Test VFR conversion: load VFR timecodes (25fps for 50 frames = 2000ms, then 50fps).
    QByteArray vfrTc("# timecode format v2\n");
    for (int f = 0; f <= 50; ++f) vfrTc += QByteArray::number(f * 40) + "\n";
    for (int f = 1; f <= 100; ++f) vfrTc += QByteArray::number(2000 + f * 20) + "\n";
    const QString vfrPath = tempDir.filePath(QStringLiteral("tf_vfr.txt"));
    CHECK(writeTextFile(vfrPath, vfrTc), "cannot write tf_vfr.txt");
    CHECK(video->loadTimecodesFile(vfrPath), "cannot load VFR timecodes");
    settle(40);
    CHECK(automation->transformFramerateOutputIsVfr(), "automationVM did not detect VFR output");

    const QString exportedVfrPath = tempDir.filePath(QStringLiteral("exported_vfr.ass"));
    const QVariantMap vfrOpts{
        {QStringLiteral("inputFps"), QStringLiteral("25.0")},
        {QStringLiteral("outputVfr"), true},
        {QStringLiteral("reverse"), false}
    };
    CHECK(automation->exportSubtitles(QUrl::fromLocalFile(exportedVfrPath), QStringLiteral("Unicode (UTF-8)"),
                                      {QVariant(-2)}, vfrOpts),
          "failed to start VFR Transform Framerate export");
    CHECK(finishExport(automation, exportFinished, true) && exportErrors.isEmpty(),
          "VFR export failed:" << exportErrors);
    const QString vfrOut = QString::fromUtf8(readTextFile(exportedVfrPath));
    // For line 2 (2000ms..4000ms): Output.FrameAtTime(2000) = 50 -> Input(25fps).TimeAtFrame(50) = 2000ms (0:00:02.00).
    // Output.FrameAtTime(4000) = 150 (50 + 2000/20) -> Input(25fps).TimeAtFrame(150) = 6000ms (0:00:06.00).
    // Karaoke: start=2000ms -> frame 50 -> 2000ms; +100cs=3000ms -> frame 100 -> 4000ms => \k200; +100cs=4000ms -> frame 150 -> 6000ms => \k200.
    CHECK(vfrOut.contains(QStringLiteral("Dialogue: 0,0:00:02.00,0:00:06.00,Default,,0,0,0,,{\\k200}A{\\k200}B")),
          "VFR Transform Framerate line 2 mismatch:\n" << vfrOut);
    CHECK(!document->dirty() && grid->dialogueAt(1)->End == 4000, "VFR export modified live document");
    video->closeVideo();
    settle(40);

    // -------------------------------------------------------------------------
    // 2. Resample Resolution (4 AR modes, margins, Source override, YCbCr, 1-step Undo)
    // -------------------------------------------------------------------------
    const QString resAssPath = tempDir.filePath(QStringLiteral("resample_test.ass"));
    const QByteArray resAssBytes =
        "[Script Info]\n"
        "ScriptType: v4.00+\n"
        "PlayResX: 640\n"
        "PlayResY: 480\n"
        "YCbCr Matrix: TV.601\n"
        "\n"
        "[V4+ Styles]\n"
        "Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, "
        "Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, "
        "Alignment, MarginL, MarginR, MarginV, Encoding\n"
        "Style: Default,Arial,24,&H001188CC,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,2,2,10,20,30,1\n"
        "\n"
        "[Events]\n"
        "Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n"
        "Dialogue: 0,0:00:00.00,0:00:05.00,Default,,10,20,30,,{\\pos(320,240)\\fs24\\1c&H1188CC&}Test\n"
        "Dialogue: 0,0:00:05.00,0:00:10.00,Default,,0,0,0,,{\\p1}m 0 0 l 100 0 100 100 0 100\n";
    CHECK(writeTextFile(resAssPath, resAssBytes), "cannot write resample_test.ass");
    CHECK(document->openLocalPath(resAssPath), "cannot open resample_test.ass");
    settle(40);

    // Open ResampleDialog and verify UI state + screenshots.
    auto *resampleDialog = qobject_cast<QQuickWindow *>(namedObject(window, QStringLiteral("resampleDialog")));
    CHECK(resampleDialog && QMetaObject::invokeMethod(resampleDialog, "open"), "cannot open ResampleDialog");
    CHECK(QTest::qWaitFor([&] { return resampleDialog->isVisible(); }, kTimeout), "ResampleDialog did not become visible");
    settle(80);

    auto *srcW = namedObject(resampleDialog, QStringLiteral("resampleSourceWidth"));
    auto *srcH = namedObject(resampleDialog, QStringLiteral("resampleSourceHeight"));
    auto *dstW = namedObject(resampleDialog, QStringLiteral("resampleWidth"));
    auto *dstH = namedObject(resampleDialog, QStringLiteral("resampleHeight"));
    auto *fromScriptBtn = namedObject(resampleDialog, QStringLiteral("resampleFromScript"));
    auto *arGroup = namedObject(resampleDialog, QStringLiteral("resampleArGroup"));
    auto *marginGroup = namedObject(resampleDialog, QStringLiteral("resampleMarginGroup"));
    auto *arManual = namedObject(resampleDialog, QStringLiteral("resampleArManual"));
    auto *symCheck = namedObject(resampleDialog, QStringLiteral("resampleSymmetrical"));
    auto *mLeft = namedObject(resampleDialog, QStringLiteral("resampleMarginLeft"));
    auto *mRight = namedObject(resampleDialog, QStringLiteral("resampleMarginRight"));
    auto *mTop = namedObject(resampleDialog, QStringLiteral("resampleMarginTop"));
    auto *mBottom = namedObject(resampleDialog, QStringLiteral("resampleMarginBottom"));
    auto *srcMat = namedObject(resampleDialog, QStringLiteral("resampleSourceMatrix"));
    auto *dstMat = namedObject(resampleDialog, QStringLiteral("resampleDestMatrix"));
    CHECK(srcW && srcH && dstW && dstH && fromScriptBtn && arGroup && marginGroup
          && arManual && symCheck && mLeft && mRight && mTop && mBottom && srcMat && dstMat,
          "missing controls in ResampleDialog");

    CHECK(srcW->property("value").toInt() == 640 && srcH->property("value").toInt() == 480, "wrong initial source res");
    CHECK(srcMat->property("currentIndex").toInt() == static_cast<int>(YCbCrMatrix::tv_601), "wrong initial source matrix");
    CHECK(!arGroup->property("enabled").toBool() && !marginGroup->property("enabled").toBool(),
          "AR group and margins must be disabled when source == dest AR");

    // Change destination to 1280x720 (16:9), enabling AR Handling.
    CHECK(dstW->setProperty("value", 1280) && dstH->setProperty("value", 720), "cannot set dest 1280x720");
    settle(40);
    CHECK(arGroup->property("enabled").toBool() && !marginGroup->property("enabled").toBool(),
          "AR group should enable on AR change, margins stay disabled for Stretch");

    // Switch to Manual -> check Symmetrical sync and independent 4-edge margins.
    CHECK(clickItem(arManual) && QTest::qWaitFor([&] { return marginGroup->property("enabled").toBool(); }, kTimeout),
          "selecting Manual did not enable margins");
    CHECK(mLeft->setProperty("value", 50) && mRight->property("value").toInt() == 50,
          "Symmetrical Left->Right sync failed");
    CHECK(mTop->setProperty("value", 25) && mBottom->property("value").toInt() == 25,
          "Symmetrical Top->Bottom sync failed");
    CHECK(clickItem(symCheck) && !symCheck->property("checked").toBool(), "cannot uncheck Symmetrical");
    CHECK(mRight->property("enabled").toBool() && mBottom->property("enabled").toBool(),
          "Right/Bottom margins should enable when Symmetrical is unchecked");
    CHECK(mRight->setProperty("value", 80) && mLeft->property("value").toInt() == 50,
          "Independent Right margin edit affected Left");
    CHECK(mBottom->setProperty("value", 40) && mTop->property("value").toInt() == 25,
          "Independent Bottom margin edit affected Top");

    // Override source and test "From script" button.
    CHECK(srcW->setProperty("value", 320) && fromScriptBtn->property("enabled").toBool(),
          "From script should enable when source overridden");
    CHECK(clickItem(fromScriptBtn) && srcW->property("value").toInt() == 640,
          "From script did not restore 640");

    // Layout / truncation check + screenshots for ResampleDialog.
    CHECK(checkNoTextTruncation(resampleDialog->contentItem(), QStringLiteral("ResampleDialog")),
          "text truncated in ResampleDialog");
    if (!shotDir.isEmpty()) {
        const auto saveResampleShots = [&](const QString &lang) {
            CHECK(i18n->setLanguage(lang), "cannot set language");
            theme->setDarkMode(false);
            settle(80);
            CHECK(saveShot(resampleDialog, shotDir, QStringLiteral("resample-%1-light.png").arg(lang)),
                  "save resample light shot failed");
            theme->setDarkMode(true);
            settle(80);
            CHECK(saveShot(resampleDialog, shotDir, QStringLiteral("resample-%1-dark.png").arg(lang)),
                  "save resample dark shot failed");
            return 0;
        };
        if (saveResampleShots(QStringLiteral("en_US")) != 0) return 1;
        if (saveResampleShots(QStringLiteral("zh_CN")) != 0) return 1;
        CHECK(i18n->setLanguage(QStringLiteral("en_US")), "cannot restore en_US");
        settle(60);
    }

    // Select TV.709 for dest matrix and click OK (Manual + independent margins + YCbCr conversion).
    CHECK(dstMat->setProperty("currentIndex", static_cast<int>(YCbCrMatrix::tv_709)), "cannot select TV.709");
    auto *resampleOk = namedObject(resampleDialog, QStringLiteral("resampleApply"));
    CHECK(resampleOk && clickItem(resampleOk) &&
          QTest::qWaitFor([&] { return !resampleDialog->isVisible(); }, kTimeout),
          "OK did not apply and close ResampleDialog");
    settle(40);

    // Check Manual result: source_x = 640 + 50 + 80 = 770, source_y = 480 + 25 + 40 = 545.
    // rx = 1280/770 = 1.6623, ry = 720/545 = 1.3211, new_ar = 1.7778, old_ar = 770/545 = 1.4128 => ar = 1.2583.
    CHECK(props->playResX() == 1280 && props->playResY() == 720, "Manual resample did not update PlayRes");
    CHECK(props->scriptInfoValues().value(QStringLiteral("YCbCr Matrix")).toString() == QStringLiteral("TV.709"),
          "YCbCr Matrix did not update to TV.709");
    const QString convertedStyleColor = styles->primaryColor();
    CHECK(convertedStyleColor != QStringLiteral("#CC8811") && convertedStyleColor != QStringLiteral("#1188CC"),
          "YCbCr TV.601->TV.709 did not transform style color:" << convertedStyleColor);
    const std::string resampledLine0 = grid->dialogueAt(0)->Text.get();
    CHECK(resampledLine0.find("\\1c&H1188CC&") == std::string::npos,
          "YCbCr TV.601->TV.709 did not transform inline \\1c tag:" << QString::fromStdString(resampledLine0));
    CHECK(grid->dialogueAt(0)->Margin[0] == int((10 + 50) * (1280.0 / 770.0) + 0.5),
          "Left margin mismatch:" << grid->dialogueAt(0)->Margin[0]);
    CHECK(grid->dialogueAt(0)->Margin[1] == int((20 + 80) * (1280.0 / 770.0) + 0.5),
          "Right margin mismatch:" << grid->dialogueAt(0)->Margin[1]);
    CHECK(grid->dialogueAt(0)->Margin[2] == int((30 + 25) * (720.0 / 545.0) + 0.5),
          "Top/Vertical margin mismatch:" << grid->dialogueAt(0)->Margin[2]);

    // Single-step Undo must revert PlayRes, YCbCr Matrix, style color/fontsize, dialogue text & margins in 1 step!
    CHECK(undo->canUndo(), "undo should be available after resample");
    undo->undo();
    settle(40);
    CHECK(!document->dirty() && props->playResX() == 640 && props->playResY() == 480
          && props->scriptInfoValues().value(QStringLiteral("YCbCr Matrix")).toString() == QStringLiteral("TV.601")
          && grid->dialogueAt(0)->Margin[0] == 10 && grid->dialogueAt(0)->Margin[1] == 20
          && grid->dialogueAt(0)->Text.get().find("\\pos(320,240)") != std::string::npos,
          "Single-step Undo did not fully revert Resample Resolution");

    // Verify Stretch / Add borders / Remove borders / Source override via ResampleViewModel.
    // Stretch (mode 0): 640x480 -> 1280x720 => scalex = 100 * (16/9)/(4/3) = 133.33, fontsize = 36.
    CHECK(resample->applyFull(640, 480, 1280, 720, static_cast<int>(ResampleARMode::Stretch),
                              0, 0, 0, 0,
                              static_cast<int>(YCbCrMatrix::rgb), static_cast<int>(YCbCrMatrix::rgb)),
          "Stretch resample failed");
    styles->handleDocumentReload();
    CHECK(qRound(styles->fontSize()) == 36 && std::abs(styles->scaleX() - 133.333) < 0.2,
          "Stretch scaleX/fontSize mismatch:" << styles->fontSize() << styles->scaleX());
    undo->undo();
    settle(30);

    // Add borders (mode 1): 640x480 -> 1280x720 => margin[L]=margin[R]=106, source_x=852, rx=1280/852, scalex=100, pos=(640,360).
    CHECK(resample->applyFull(640, 480, 1280, 720, static_cast<int>(ResampleARMode::AddBorder),
                              0, 0, 0, 0,
                              static_cast<int>(YCbCrMatrix::rgb), static_cast<int>(YCbCrMatrix::rgb)),
          "Add borders resample failed");
    styles->handleDocumentReload();
    CHECK(qRound(styles->fontSize()) == 36 && std::abs(styles->scaleX() - 100.0) < 0.01
          && grid->dialogueAt(0)->Text.get().find("\\pos(640,360)") != std::string::npos,
          "Add borders mismatch:" << styles->scaleX() << QString::fromStdString(grid->dialogueAt(0)->Text.get()));
    undo->undo();
    settle(30);

    // Remove borders (mode 2): 640x480 -> 1280x720 => margin[T]=margin[B]=-60, source_y=360, ry=2.0, fontsize=48, scalex=100.
    CHECK(resample->applyFull(640, 480, 1280, 720, static_cast<int>(ResampleARMode::RemoveBorder),
                              0, 0, 0, 0,
                              static_cast<int>(YCbCrMatrix::rgb), static_cast<int>(YCbCrMatrix::rgb)),
          "Remove borders resample failed");
    styles->handleDocumentReload();
    CHECK(qRound(styles->fontSize()) == 48 && std::abs(styles->scaleX() - 100.0) < 0.01,
          "Remove borders mismatch:" << styles->fontSize() << styles->scaleX());
    undo->undo();
    settle(30);

    // Source resolution override: treat 640x480 script as authored for 320x240 and resample to 640x480 => 2x scale!
    CHECK(resample->applyFull(320, 240, 640, 480, static_cast<int>(ResampleARMode::Stretch),
                              0, 0, 0, 0,
                              static_cast<int>(YCbCrMatrix::rgb), static_cast<int>(YCbCrMatrix::rgb)),
          "Source override resample failed");
    styles->handleDocumentReload();
    CHECK(qRound(styles->fontSize()) == 48 && grid->dialogueAt(0)->Text.get().find("\\pos(640,480)") != std::string::npos,
          "Source override did not scale 2x:" << styles->fontSize() << QString::fromStdString(grid->dialogueAt(0)->Text.get()));
    undo->undo();
    settle(30);

    // Guard invalid negative manual margin so source_x + marginL + marginR <= 0 fails cleanly without modifying script.
    CHECK(!resample->applyFull(640, 480, 1280, 720, static_cast<int>(ResampleARMode::Manual),
                               -400, -400, 0, 0, 0, 0),
          "Invalid negative margin should return false");

    // -------------------------------------------------------------------------
    // 3. resolutionMismatchDialog AR strategies & Last Choice persistence
    // -------------------------------------------------------------------------
    const QString mmAssPath = tempDir.filePath(QStringLiteral("mismatch_1280x720.ass"));
    const QByteArray mmAssBytes =
        "[Script Info]\n"
        "ScriptType: v4.00+\n"
        "PlayResX: 1280\n"
        "PlayResY: 720\n"
        "\n"
        "[V4+ Styles]\n"
        "Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, "
        "Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, "
        "Alignment, MarginL, MarginR, MarginV, Encoding\n"
        "Style: Default,Arial,36,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,2,2,10,10,10,1\n"
        "\n"
        "[Events]\n"
        "Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n"
        "Dialogue: 0,0:00:00.00,0:00:05.00,Default,,0,0,0,,Mismatch\n";
    CHECK(writeTextFile(mmAssPath, mmAssBytes), "cannot write mismatch_1280x720.ass");
    const QString y4m300Path = tempDir.filePath(QStringLiteral("mismatch_300x200.y4m"));
    CHECK(writeTextFile(y4m300Path, buildMinimalY4m(300, 200)), "cannot write mismatch_300x200.y4m");
    const QString y4m960Path = tempDir.filePath(QStringLiteral("same_ar_960x540.y4m"));
    CHECK(writeTextFile(y4m960Path, buildMinimalY4m(960, 540)), "cannot write same_ar_960x540.y4m");

    CHECK(prefs->setOption(QStringLiteral("Video/Script Resolution Mismatch"), 1), "cannot set mismatch mode 1");
    video->setLastResolutionMismatchChoice(2); // start from default choice 2 (Stretch)

    auto *mmDialog = namedObject(window, QStringLiteral("resolutionMismatchDialog"));
    auto *mmSet = namedObject(window, QStringLiteral("resolutionMismatchSetRadio"));
    auto *mmStretch = namedObject(window, QStringLiteral("resolutionMismatchResampleRadio"));
    auto *mmAdd = namedObject(window, QStringLiteral("resolutionMismatchAddBordersRadio"));
    auto *mmRemove = namedObject(window, QStringLiteral("resolutionMismatchRemoveBordersRadio"));
    CHECK(mmDialog && mmSet && mmStretch && mmAdd && mmRemove, "missing mismatch dialog controls");

    // Open 300x200 (AR changed) -> should preselect choice 2 and show all 4 options.
    CHECK(document->openLocalPath(mmAssPath) && video->openVideo(QUrl::fromLocalFile(y4m300Path)),
          "cannot trigger AR-changed mismatch");
    CHECK(QTest::qWaitFor([&] { return mmDialog->property("visible").toBool(); }, kTimeout),
          "mismatch dialog did not open");
    CHECK(mmStretch->property("checked").toBool() && mmAdd->property("visible").toBool()
          && mmRemove->property("visible").toBool(),
          "AR-changed mismatch dialog did not preselect Stretch or show border options");

    // Pick Add borders (choice 3) and accept -> font size becomes int(36 * 200/852 + 0.5) = 8, and choice 3 saved.
    CHECK(clickItem(mmAdd) && QMetaObject::invokeMethod(mmDialog, "accept"), "cannot accept Add borders");
    CHECK(QTest::qWaitFor([&] { return !mmDialog->property("visible").toBool(); }, kTimeout),
          "mismatch dialog did not close");
    settle(40);
    styles->handleDocumentReload();
    CHECK(props->playResX() == 300 && props->playResY() == 200 && qRound(styles->fontSize()) == 8,
          "Add borders mismatch did not resample properly:" << styles->fontSize());
    CHECK(video->lastResolutionMismatchChoice() == 3
          && OPT_GET("Video/Last Script Resolution Mismatch Choice")->GetInt() == 3,
          "Last Script Resolution Mismatch Choice did not persist 3");
    video->closeVideo();
    settle(30);

    // Reopen -> Add borders (choice 3) must now be preselected! Switch to Remove borders (choice 4) and accept.
    CHECK(document->openLocalPath(mmAssPath) && video->openVideo(QUrl::fromLocalFile(y4m300Path)),
          "cannot reopen for persisted choice check");
    CHECK(QTest::qWaitFor([&] { return mmDialog->property("visible").toBool(); }, kTimeout),
          "mismatch dialog did not reopen");
    CHECK(mmAdd->property("checked").toBool(), "mismatch dialog did not remember choice 3 (Add borders)");
    CHECK(clickItem(mmRemove) && QMetaObject::invokeMethod(mmDialog, "accept"), "cannot accept Remove borders");
    CHECK(QTest::qWaitFor([&] { return !mmDialog->property("visible").toBool(); }, kTimeout),
          "mismatch dialog did not close");
    settle(40);
    styles->handleDocumentReload();
    CHECK(props->playResX() == 300 && props->playResY() == 200 && qRound(styles->fontSize()) == 10
          && std::abs(styles->scaleX() - 100.0) < 0.01,
          "Remove borders mismatch did not resample properly:" << styles->fontSize() << styles->scaleX());
    CHECK(video->lastResolutionMismatchChoice() == 4, "choice 4 not persisted");
    video->closeVideo();
    settle(30);

    // Reject (Cancel) must NOT overwrite persisted choice 4 or modify script.
    CHECK(document->openLocalPath(mmAssPath) && video->openVideo(QUrl::fromLocalFile(y4m300Path)),
          "cannot reopen for cancel check");
    CHECK(QTest::qWaitFor([&] { return mmDialog->property("visible").toBool(); }, kTimeout),
          "mismatch dialog did not open for cancel check");
    CHECK(mmRemove->property("checked").toBool(), "choice 4 not preselected");
    CHECK(QMetaObject::invokeMethod(mmDialog, "reject") &&
          QTest::qWaitFor([&] { return !mmDialog->property("visible").toBool(); }, kTimeout),
          "cannot reject mismatch dialog");
    CHECK(props->playResX() == 1280 && props->playResY() == 720 && video->lastResolutionMismatchChoice() == 4,
          "rejecting mismatch dialog changed script or persisted choice");
    video->closeVideo();
    settle(30);

    // Same-AR mismatch (1280x720 vs 960x540, not an integer divisor): border radios hidden and choice 4 clamped to 2.
    CHECK(document->openLocalPath(mmAssPath) && video->openVideo(QUrl::fromLocalFile(y4m960Path)),
          "cannot open same-AR video");
    CHECK(QTest::qWaitFor([&] { return mmDialog->property("visible").toBool(); }, kTimeout),
          "mismatch dialog did not open for same-AR video");
    CHECK(!mmAdd->property("visible").toBool() && !mmRemove->property("visible").toBool()
          && mmStretch->property("checked").toBool(),
          "same-AR mismatch should hide border options and clamp choice 4 to 2");
    CHECK(QMetaObject::invokeMethod(mmDialog, "reject") &&
          QTest::qWaitFor([&] { return !mmDialog->property("visible").toBool(); }, kTimeout),
          "cannot close same-AR mismatch dialog");
    video->closeVideo();

    // Verify contrast sanity on theme palette used by dialogs.
    CHECK(contrastRatio(theme->onSurface(), theme->surfaceContainer()) >= 4.5,
          "dialog surface contrast below WCAG AA");

    qInfo() << "Stage 35B passed";
    return 0;
}
