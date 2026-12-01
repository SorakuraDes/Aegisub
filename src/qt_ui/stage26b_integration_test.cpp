#include "../ass_dialogue.h"
#include "../options.h"
#include "../video_frame.h"

#include "align_image_picker_item.h"
#include "video_bridge.h"
#include "viewmodels/document_vm.h"
#include "viewmodels/hotkey_vm.h"
#include "viewmodels/subtitle_grid_model.h"
#include "viewmodels/theme_vm.h"
#include "viewmodels/translation_service.h"
#include "viewmodels/undo_manager.h"
#include "viewmodels/video_vm.h"

#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QTest>

#include <cmath>

namespace {
#define CHECK(condition) do { \
    if (!(condition)) { \
        qCritical() << "Stage 26B:" << __LINE__ << #condition; \
        return 1; \
    } \
} while (false)

constexpr auto toleranceOption = "Tool/Align to Video/Tolerance";
constexpr auto maximizedOption = "Tool/Align to Video/Maximized";
constexpr auto gridContext = "Subtitle Grid";
constexpr auto command = "time/align";
constexpr int width = 64;
constexpr int height = 36;
constexpr int frameCount = 10;
constexpr QPoint keyPoint(23, 7);
constexpr QRect patch(14, 0, 20, 15);

VideoFrame rawFrame(QRect box, bool flipped, uchar level = 255) {
    VideoFrame frame{{}, width, height, width * 4 + 12, flipped};
    frame.data.resize(frame.pitch * frame.height);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const int row = flipped ? height - 1 - y : y;
            auto *pixel = frame.data.data() + row * frame.pitch + x * 4;
            pixel[0] = pixel[1] = pixel[2] = box.contains(x, y) ? level : 0;
        }
    }
    return frame;
}

bool rawSearch() {
    using namespace aegisub_qt;
    const auto reference = rawFrame(patch, true);
    if (alignPixel(reference, {23, 0}) != QColor(Qt::white)
        || alignPixel(reference, {23, height - 1}) != QColor(Qt::black)
        || alignPreview(reference).pixelColor(23, 0) != QColor(Qt::white)
        || alignPreview(reference).pixelColor(23, height - 1) != QColor(Qt::black)
        || alignPixel(reference, {23, height}).isValid()) return false;

    const auto run = [&](std::vector<VideoFrame> frames, int origin, QColor color, int tolerance) {
        AlignVideoSearch search(int(frames.size()), origin, keyPoint, color, tolerance);
        if (!search.start(frames[origin])) return std::pair{-1, -1};
        while (const auto next = search.nextFrame())
            search.inspect(frames.at(*next));
        return std::pair{search.left(), search.right()};
    };
    const auto otherOrientation = rawFrame(patch, false);
    const auto five = rawFrame(patch.adjusted(5, 0, -5, 5), true);
    const auto six = rawFrame(patch.adjusted(6, 0, 0, 0), false);
    const auto blank = rawFrame({}, true);
    return run({otherOrientation, five, blank, reference, blank, five}, 3, Qt::white, 0) == std::pair{0, 5}
        && run({six, otherOrientation, reference, five, six}, 2, Qt::white, 0) == std::pair{1, 3}
        && run({blank, reference, blank}, 1, Qt::white, 0) == std::pair{1, 1}
        && run({reference}, 0, Qt::white, 0) == std::pair{0, 0}
        && run({reference}, 0, Qt::red, 0) == std::pair{-1, -1}
        && run({reference}, 0, Qt::red, 255) == std::pair{0, 0}
        && run({rawFrame(patch, false, 128)}, 0, Qt::white, 20) == std::pair{-1, -1}
        && run({rawFrame(patch, false, 128)}, 0, Qt::white, 30) == std::pair{0, 0};
}

template<class T>
T *viewModel(QQmlApplicationEngine &engine, const char *name) {
    return qobject_cast<T *>(engine.rootContext()->contextProperty(QString::fromLatin1(name)).value<QObject *>());
}

bool writeFile(const QString &path, const QByteArray &data) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}

bool writeVideo(const QString &path) {
    QByteArray data("YUV4MPEG2 W64 H36 F25:1 Ip A1:1 C420jpeg\n");
    for (int i = 0; i < frameCount; ++i) {
        QByteArray frame(width * height, '\x10');
        if (i >= 2 && i <= 7 && i != 5) {
            for (int y = patch.top(); y <= patch.bottom(); ++y)
                for (int x = patch.left(); x <= patch.right(); ++x)
                    frame[y * width + x] = '\xeb';
        }
        data += "FRAME\n" + frame + QByteArray(width * height / 2, '\x80');
    }
    return writeFile(path, data);
}

QPoint previewPoint(QQuickItem *item, QPoint pixel) {
    const auto box = QSizeF(width, height).scaled(QSizeF(item->width(), item->height()), Qt::KeepAspectRatio);
    const QPointF origin((item->width() - box.width()) / 2, (item->height() - box.height()) / 2);
    return item->mapToScene(origin + QPointF((pixel.x() + .5) * box.width() / width,
                                            (pixel.y() + .5) * box.height() / height)).toPoint();
}

void click(QQuickWindow *window, QQuickItem *item) {
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                      item->mapToScene({item->width() / 2, item->height() / 2}).toPoint());
}

double luminance(QColor color) {
    const auto linear = [](double value) {
        return value <= .04045 ? value / 12.92 : std::pow((value + .055) / 1.055, 2.4);
    };
    return .2126 * linear(color.redF()) + .7152 * linear(color.greenF()) + .0722 * linear(color.blueF());
}

double contrast(QQuickItem *button) {
    const auto *label = button->property("contentItem").value<QObject *>();
    const auto fill = button->property("fillColor").value<QColor>();
    const auto text = label->property("color").value<QColor>();
    if (fill.alpha() != 255 || text.alpha() != 255) return 0;
    const double a = luminance(fill);
    const double b = luminance(text);
    return (std::max(a, b) + .05) / (std::min(a, b) + .05);
}
}

int runStage26BIntegrationTest(QQmlApplicationEngine &engine, bool restart) {
    auto *main = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
    auto *align = viewModel<AlignVideoViewModel>(engine, "alignVideoVM");
    auto *document = viewModel<DocumentViewModel>(engine, "documentVM");
    auto *grid = viewModel<SubtitleGridModel>(engine, "gridModel");
    auto *undo = viewModel<UndoManager>(engine, "undoVM");
    auto *video = viewModel<VideoViewModel>(engine, "videoVM");
    auto *hotkey = viewModel<HotkeyViewModel>(engine, "hotkeyVM");
    auto *theme = viewModel<ThemeViewModel>(engine, "themeVM");
    auto *i18n = viewModel<TranslationService>(engine, "i18n");
    CHECK(main && align && document && grid && undo && video && hotkey && theme && i18n);
    auto *window = main->findChild<QQuickWindow *>("alignVideoDialog");
    auto *list = main->findChild<QQuickItem *>("subtitleGridList");
    auto *menu = main->findChild<QObject *>("alignVideoMenuItem");
    CHECK(window && list && menu && window->modality() == Qt::NonModal);
    auto *preview = window->findChild<AlignImagePickerItem *>("alignVideoPreview");
    auto *xField = window->findChild<QQuickItem *>("alignVideoX");
    auto *yField = window->findChild<QQuickItem *>("alignVideoY");
    auto *swatch = window->findChild<QQuickItem *>("alignVideoColor");
    auto *picker = window->findChild<QObject *>("colorPickerDialog");
    auto *ok = window->findChild<QQuickItem *>("alignVideoOK");
    auto *cancel = window->findChild<QQuickItem *>("alignVideoCancel");
    CHECK(preview && xField && yField && swatch && picker && ok && cancel);
    if (restart) {
        CHECK(OPT_GET(toleranceOption)->GetInt() == 27);
        return 0;
    }
    CHECK(rawSearch());

    const QDir dir(qEnvironmentVariable("AEGISUB_QT_CONFIG_DIR"));
    const auto media = dir.filePath("align.y4m");
    const auto timecodes = dir.filePath("vfr.txt");
    const auto subtitles = dir.filePath("align.ass");
    CHECK(writeVideo(media));
    CHECK(writeFile(timecodes, "# timecode format v2\n0\n40\n100\n160\n240\n340\n460\n600\n760\n940\n"));
    CHECK(writeFile(subtitles, "[Script Info]\nScriptType: v4.00+\nPlayResX: 64\nPlayResY: 36\n\n[Events]\n"
        "Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n"
        "Dialogue: 0,0:00:00.00,0:00:02.00,Default,,0,0,0,,first\n"
        "Dialogue: 0,0:00:00.00,0:00:03.00,Default,,0,0,0,,second\n"));
    CHECK(document->openLocalPath(subtitles) && grid->dialogueAt(1));
    CHECK(!menu->property("enabled").toBool() && !hotkey->dispatch(command));
    CHECK(video->openVideo(QUrl::fromLocalFile(media)) && video->frameCount() == frameCount);
    CHECK(video->loadTimecodesFile(timecodes));
    CHECK(!undo->canUndo());
    CHECK(menu->property("enabled").toBool());
    CHECK(i18n->setLanguage("en_US"));
    CHECK(menu->property("text").toString() == "Align to Video by Key Point...");
    CHECK(OPT_GET(maximizedOption)->GetBool());
    OPT_SET(maximizedOption)->SetBool(false);

    const auto focusGrid = [&] {
        main->requestActivate();
        list->forceActiveFocus();
        return QTest::qWaitFor([&] { return main->isActive() && list->hasActiveFocus(); }, 2000);
    };
    CHECK(focusGrid());
    CHECK(!hotkey->menuShortcut(command, gridContext).isEmpty());
    QTest::keyClick(main, Qt::Key_Tab);
    CHECK(!window->isVisible());
    CHECK(focusGrid());
    video->seekFrame(4);
    video->togglePlay();
    CHECK(video->isPlaying());
    QTest::keyClick(main, Qt::Key_Tab, Qt::KeypadModifier, 0);
    CHECK(QTest::qWaitFor([&] { return window->isVisible() && window->isActive(); }));
    CHECK(!video->isPlaying() && align->tolerance() == 20);
    CHECK(window->visibility() == QWindow::Windowed);
    CHECK(hotkey->dispatch(command) && window->isVisible());
    CHECK(align->preview().pixelColor(keyPoint).red() > 225);
    auto *spin = window->findChild<QQuickItem *>("alignVideoTolerance");
    CHECK(spin && spin->property("to").toInt() == 255);
    const bool previewLaidOut = QTest::qWaitFor([&] { return preview->width() > width && preview->height() > height; });
    if (!previewLaidOut)
        qCritical() << "Preview layout" << window->size() << preview->size()
                    << preview->parentItem()->size() << preview->parentItem()->parentItem()->size();
    CHECK(previewLaidOut);

    const auto blackPoint = previewPoint(preview, {4, 25});
    const auto whitePoint = previewPoint(preview, keyPoint);
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, blackPoint);
    if (align->pointX() != 4 || align->pointY() != 25)
        qCritical() << "Preview click at" << blackPoint << "selected" << align->pointX() << align->pointY();
    CHECK(align->pointX() == 4 && align->pointY() == 25 && align->targetColor().red() < 25);
    QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, blackPoint);
    QTest::mouseMove(window, whitePoint);
    QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, whitePoint);
    CHECK(align->pointX() == keyPoint.x() && align->pointY() == keyPoint.y());
    CHECK(align->targetColor().red() > 225 && xField->property("text").toString() == "23"
          && yField->property("text").toString() == "7");
    xField->forceActiveFocus();
    QTest::keyClick(window, Qt::Key_A, Qt::ControlModifier);
    QTest::keyClick(window, Qt::Key_Backspace);
    if (ok->isEnabled())
        qCritical() << "Coordinate after clearing" << xField->property("text") << align->pointX() << xField->hasActiveFocus();
    CHECK(!ok->isEnabled());
    QTest::keyClick(window, Qt::Key_4);
    CHECK(ok->isEnabled() && align->pointX() == 4 && align->targetColor().red() < 25);
    click(window, swatch);
    CHECK(picker->property("visible").toBool());
    CHECK(QMetaObject::invokeMethod(picker, "setHex", Q_ARG(QVariant, QStringLiteral("#FF0000"))));
    CHECK(QMetaObject::invokeMethod(picker, "confirm"));
    CHECK(align->targetColor() == QColor(Qt::red));
    CHECK(QTest::qWaitFor([&] { return !picker->property("visible").toBool(); }));
    click(window, ok);
    if (align->statusText().isEmpty())
        qCritical() << "OK after picker" << ok->isEnabled() << window->isVisible() << align->targetColor();
    CHECK(window->isVisible() && !align->running() && !align->statusText().isEmpty() && !undo->canUndo());

    grid->selectSingle(1);
    const auto fps = video->framerateSnapshot();
    const int expectedStart = fps.TimeAtFrame(2, agi::vfr::START);
    const int expectedEnd = fps.TimeAtFrame(7, agi::vfr::END);
    QTest::mouseDClick(window, Qt::LeftButton, Qt::NoModifier, whitePoint);
    CHECK(QTest::qWaitFor([&] { return !window->isVisible(); }));
    CHECK(int(grid->dialogueAt(0)->Start) == 0 && int(grid->dialogueAt(0)->End) == 2000);
    CHECK(int(grid->dialogueAt(1)->Start) == expectedStart && int(grid->dialogueAt(1)->End) == expectedEnd);
    CHECK(expectedStart != 80 && expectedEnd != 320 && undo->canUndo());
    CHECK(undo->undoDescription() == "Align to video by key point");
    CHECK(focusGrid());
    QTest::keyClick(main, Qt::Key_Z, Qt::ControlModifier);
    CHECK(int(grid->dialogueAt(1)->Start) == 0 && int(grid->dialogueAt(1)->End) == 3000 && !undo->canUndo());

    video->seekFrame(4);
    CHECK(hotkey->dispatch(command) && window->isVisible());
    align->setPoint(keyPoint);
    align->setTolerance(27);
    align->setTolerance(256);
    align->applyAlign();
    CHECK(align->running() && !ok->isEnabled());
    CHECK(QMetaObject::invokeMethod(cancel, "clicked"));
    QTest::qWait(50);
    CHECK(!window->isVisible() && !align->running() && !undo->canUndo());
    CHECK(OPT_GET(toleranceOption)->GetInt() == 27);

    // Saving a new binding must also preserve the untouched shipped spelling.
    CHECK(hotkey->rebind(gridContext, command, {}, "Ctrl-KP_Tab"));
    QFile custom(dir.filePath("hotkey.json"));
    CHECK(custom.open(QIODevice::ReadOnly));
    const auto stored = QJsonDocument::fromJson(custom.readAll()).object();
    const auto bindings = stored.value(gridContext).toObject().value(command).toArray();
    CHECK(bindings.contains(QStringLiteral("KP_TAB")) && bindings.contains(QStringLiteral("Ctrl-KP_Tab")));
    CHECK(focusGrid());
    QTest::keyClick(main, Qt::Key_Tab, Qt::ControlModifier | Qt::KeypadModifier);
    CHECK(QTest::qWaitFor([&] { return window->isVisible(); }));
    CHECK(align->tolerance() == 27);
    window->close();

    OPT_SET(maximizedOption)->SetBool(true);
    CHECK(hotkey->dispatch(command) && window->isVisible());
    CHECK(window->visibility() == QWindow::Maximized);
    window->close();
    OPT_SET(maximizedOption)->SetBool(false);

    QFile defaults(":/default_hotkey.json");
    CHECK(defaults.open(QIODevice::ReadOnly));
    QSet<QString> missing;
    const auto table = QJsonDocument::fromJson(defaults.readAll()).object();
    for (const auto &context : table)
        for (const auto &id : context.toObject().keys()) missing.insert(id);
    CHECK(missing.size() == 91);
    for (const auto &value : hotkey->rows({}, {})) {
        const auto row = value.toMap();
        if (row.value("managed").toBool()) missing.remove(row.value("command").toString());
    }
    CHECK(missing == QSet<QString>{"help/contents"});

    const auto screenshots = qEnvironmentVariable("AEGISUB_STAGE26B_SCREENSHOTS");
    if (!screenshots.isEmpty()) {
        CHECK(QDir().mkpath(screenshots));
        for (const auto &locale : {QStringLiteral("en_US"), QStringLiteral("zh_CN")}) {
            CHECK(i18n->setLanguage(locale));
            for (bool dark : {false, true}) {
                theme->setDarkMode(dark);
                CHECK(hotkey->dispatch(command) && window->isVisible());
                align->setPoint(keyPoint);
                QTest::qWait(100);
                CHECK(window->title() == i18n->t("Align subtitle to video by key point"));
                CHECK(locale == "en_US" || window->title() != "Align subtitle to video by key point");
                const auto image = window->grabWindow().convertToFormat(QImage::Format_ARGB32);
                CHECK(!image.isNull() && window->color().alpha() == 255);
                for (int y = 0; y < image.height(); ++y) {
                    const auto *pixels = reinterpret_cast<const QRgb *>(image.constScanLine(y));
                    for (int x = 0; x < image.width(); ++x) CHECK(qAlpha(pixels[x]) == 255);
                }
                const auto path = QDir(screenshots).filePath("align-video-" + locale + (dark ? "-dark.png" : "-light.png"));
                qInfo() << path << "OK / Cancel contrast" << contrast(ok) << contrast(cancel);
                CHECK(contrast(ok) >= 4.5 && contrast(cancel) >= 4.5 && image.save(path));
                window->close();
            }
        }
    }

    QProcess child;
    child.setProcessChannelMode(QProcess::ForwardedChannels);
    child.start(QCoreApplication::applicationFilePath(), {"--stage26b-restart"});
    CHECK(child.waitForFinished(20000) && child.exitStatus() == QProcess::NormalExit && child.exitCode() == 0);
    qInfo() << "Stage 26B alignment passed (90/91 default command IDs, 98.9%)";
    return 0;
}
