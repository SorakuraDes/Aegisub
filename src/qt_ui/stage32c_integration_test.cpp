#include "viewmodels/document_vm.h"
#include "viewmodels/edit_box_vm.h"
#include "viewmodels/hotkey_vm.h"
#include "viewmodels/preferences_vm.h"
#include "viewmodels/subtitle_grid_model.h"
#include "stage17a_attachments_test.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QMetaObject>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QUrl>

#include <cstdint>

namespace {
using namespace stage17a_attachments_test;

#define CHECK(condition, message) do { if (!(condition)) { \
    qCritical() << "Stage 32C:" << __LINE__ << message; return 1; \
} } while (false)

QByteArray ebmlVintSize(uint64_t size) {
    // 4-byte VINT size (0x10xxxxxx) handles up to 256 MiB cleanly.
    QByteArray out(4, '\0');
    out[0] = char(0x10 | ((size >> 24) & 0x0F));
    out[1] = char((size >> 16) & 0xFF);
    out[2] = char((size >> 8) & 0xFF);
    out[3] = char(size & 0xFF);
    return out;
}

QByteArray ebmlElement(uint32_t id, const QByteArray &payload) {
    QByteArray header;
    if (id > 0xFFFFFFu) {
        header.append(char((id >> 24) & 0xFF));
        header.append(char((id >> 16) & 0xFF));
        header.append(char((id >> 8) & 0xFF));
        header.append(char(id & 0xFF));
    } else if (id > 0xFFFFu) {
        header.append(char((id >> 16) & 0xFF));
        header.append(char((id >> 8) & 0xFF));
        header.append(char(id & 0xFF));
    } else if (id > 0xFFu) {
        header.append(char((id >> 8) & 0xFF));
        header.append(char(id & 0xFF));
    } else {
        header.append(char(id & 0xFF));
    }
    return header + ebmlVintSize(uint64_t(payload.size())) + payload;
}

QByteArray ebmlUInt(uint32_t id, uint64_t val) {
    QByteArray payload;
    if (val == 0) {
        payload.append('\0');
    } else {
        for (int shift = 56; shift >= 0; shift -= 8) {
            const uint8_t b = uint8_t((val >> shift) & 0xFF);
            if (!payload.isEmpty() || b != 0)
                payload.append(char(b));
        }
    }
    return ebmlElement(id, payload);
}

QByteArray mkvBlock(uint8_t trackNum, int16_t relTimeMs, const QByteArray &text) {
    QByteArray out;
    out.append(char(0x80 | trackNum));
    out.append(char((relTimeMs >> 8) & 0xFF));
    out.append(char(relTimeMs & 0xFF));
    out.append('\0');
    out.append(text);
    return out;
}

QByteArray buildTwoTrackSubtitleMkv() {
    const QByteArray ebmlHeader = ebmlElement(0x1A45DFA3u,
        ebmlUInt(0x4286u, 1) +
        ebmlUInt(0x42F7u, 1) +
        ebmlUInt(0x42F2u, 4) +
        ebmlUInt(0x42F3u, 8) +
        ebmlElement(0x4282u, "matroska") +
        ebmlUInt(0x4287u, 2) +
        ebmlUInt(0x4285u, 2));

    const QByteArray info = ebmlElement(0x1549A966u,
        ebmlUInt(0x2AD7B1u, 1000000));

    const QByteArray assPriv =
        "[Script Info]\r\n"
        "ScriptType: v4.00+\r\n"
        "[V4+ Styles]\r\n"
        "Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\r\n"
        "Style: Default,Arial,20,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,0,2,10,10,10,1\r\n";

    const QByteArray track1 = ebmlElement(0xAEu,
        ebmlUInt(0xD7u, 1) +
        ebmlUInt(0x73C5u, 1) +
        ebmlUInt(0x83u, 0x11) +
        ebmlElement(0x86u, "S_TEXT/ASS") +
        ebmlElement(0x22B59Cu, "jpn") +
        ebmlElement(0x536Eu, "ASS Track") +
        ebmlElement(0x63A2u, assPriv));

    const QByteArray track2 = ebmlElement(0xAEu,
        ebmlUInt(0xD7u, 2) +
        ebmlUInt(0x73C5u, 2) +
        ebmlUInt(0x83u, 0x11) +
        ebmlElement(0x86u, "S_TEXT/UTF8") +
        ebmlElement(0x22B59Cu, "eng") +
        ebmlElement(0x536Eu, "SRT Track"));

    const QByteArray tracks = ebmlElement(0x1654AE6Bu, track1 + track2);

    const QByteArray blockGroup1 = ebmlElement(0xA0u,
        ebmlElement(0xA1u, mkvBlock(1, 0, "1,0,Default,,0,0,0,,MKV ASS Line")) +
        ebmlUInt(0x9Bu, 2000));

    const QByteArray blockGroup2 = ebmlElement(0xA0u,
        ebmlElement(0xA1u, mkvBlock(2, 500, "MKV UTF8 Line")) +
        ebmlUInt(0x9Bu, 1500));

    const QByteArray cluster = ebmlElement(0x1F43B675u,
        ebmlUInt(0xE7u, 0) + blockGroup1 + blockGroup2);

    const QByteArray segment = ebmlElement(0x18538067u, info + tracks + cluster);
    return ebmlHeader + segment;
}
} // namespace

int runStage32CIntegrationTest(QQmlApplicationEngine &engine) {
    auto *context = engine.rootContext();
    const auto vm = [&](const char *name) { return object(context->contextProperty(QLatin1String(name))); };
    auto *prefs = qobject_cast<PreferencesViewModel *>(vm("preferencesVM"));
    auto *docVM = qobject_cast<DocumentViewModel *>(vm("documentVM"));
    auto *grid = qobject_cast<SubtitleGridModel *>(vm("gridModel"));
    auto *editBox = qobject_cast<EditBoxViewModel *>(vm("editBoxVM"));
    auto *hotkeys = qobject_cast<HotkeyViewModel *>(vm("hotkeyVM"));
    auto *mainWin = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
    CHECK(prefs && docVM && grid && editBox && hotkeys && mainWin, "missing production VMs or main window");
    CHECK(prefs->setOption(QStringLiteral("App/Auto/Load Linked Files"), 0), "cannot disable linked-file prompt");

    QTemporaryDir root;
    CHECK(root.isValid(), "cannot create temp dir");

    // 1. Charset save & open round-trip
    {
        const auto charsets = docVM->availableCharsets();
        const QString utf8Pretty = QStringLiteral("Unicode (UTF-8)");
        const QString gbPretty = QStringLiteral("Chinese Simplified (GB18030)");
        CHECK(charsets.contains(utf8Pretty) && charsets.contains(gbPretty),
              "expected Unicode (UTF-8) and Chinese Simplified (GB18030) in availableCharsets");

        CHECK(docVM->newDocument(), "newDocument failed");
        const QString zhText = QStringLiteral("\u6D4B\u8BD5\u5B57\u5E55"); // 测试字幕
        editBox->setText(zhText);
        QCoreApplication::processEvents();

        const QString gbPath = QDir(root.path()).filePath(QStringLiteral("gb18030.ass"));
        CHECK(docVM->saveLocalPathWithCharset(gbPath, gbPretty),
              "saveLocalPathWithCharset(GB18030) failed");
        CHECK(docVM->encoding().compare(QStringLiteral("gb18030"), Qt::CaseInsensitive) == 0,
              "encoding property did not update after GB18030 save:" << docVM->encoding());

        QFile savedFile(gbPath);
        CHECK(savedFile.open(QIODevice::ReadOnly), "cannot read saved GB18030 file");
        const QByteArray raw = savedFile.readAll();
        CHECK(!raw.contains(zhText.toUtf8()), "GB18030 file unexpectedly contains UTF-8 bytes");

        CHECK(docVM->newDocument(), "reset before reopen failed");
        CHECK(docVM->openLocalPathWithCharset(gbPath, gbPretty),
              "openLocalPathWithCharset(GB18030) failed");
        CHECK(docVM->encoding().compare(QStringLiteral("gb18030"), Qt::CaseInsensitive) == 0,
              "encoding property did not reflect GB18030 after open:" << docVM->encoding());
        CHECK(editBox->text() == zhText, "reopened GB18030 text mismatch:" << editBox->text());
    }

    // 2. SRT CanSave() & lossy warning dialog in Main.qml
    {
        CHECK(docVM->newDocument(), "newDocument for SRT test failed");
        editBox->setText(QStringLiteral("Plain SRT text"));
        QCoreApplication::processEvents();
        CHECK(docVM->canSaveAsSrt(), "plain Default-style line should be SRT-compatible");

        editBox->setText(QStringLiteral("{\\pos(100,100)}Lossy SRT text"));
        QCoreApplication::processEvents();
        CHECK(!docVM->canSaveAsSrt(), "line with \\pos override should fail SRT CanSave()");

        const QString srtPath = QDir(root.path()).filePath(QStringLiteral("lossy.srt"));
        CHECK(QMetaObject::invokeMethod(mainWin, "finishSaveAs",
                                        Q_ARG(QVariant, QUrl::fromLocalFile(srtPath))),
              "failed to invoke finishSaveAs");
        QCoreApplication::processEvents();

        auto *warnDialog = qmlObject(mainWin, QStringLiteral("srtLossyWarningDialog"));
        CHECK(warnDialog && warnDialog->property("visible").toBool(),
              "srtLossyWarningDialog did not open for lossy SRT save");
        CHECK(!QFileInfo::exists(srtPath), "SRT file was written before user confirmed warning");

        CHECK(QMetaObject::invokeMethod(warnDialog, "accept"), "failed to accept srtLossyWarningDialog");
        QCoreApplication::processEvents();
        CHECK(QFileInfo::exists(srtPath), "SRT file was not written after accepting warning");
    }

    // 3. MKV multi-track subtitle probe & extraction
    {
        const QString mkvPath = QDir(root.path()).filePath(QStringLiteral("two_subs.mkv"));
        CHECK(writeBytes(mkvPath, buildTwoTrackSubtitleMkv()), "cannot write MKV fixture");
        CHECK(docVM->hasMkvSubtitles(mkvPath), "hasMkvSubtitles returned false for MKV fixture");

        QString promptedPath;
        QVariantList promptedTracks;
        const auto conn = QObject::connect(
            docVM, &DocumentViewModel::subtitleTrackSelectionRequired, docVM,
            [&](const QString &path, const QVariantList &tracks) {
                promptedPath = path;
                promptedTracks = tracks;
            });

        // Multi-track MKV should request track selection instead of silently picking one.
        CHECK(!docVM->openLocalPath(mkvPath), "openLocalPath on multi-track MKV should wait for track selection");
        QObject::disconnect(conn);
        CHECK(promptedPath == mkvPath && promptedTracks.size() == 2,
              "subtitleTrackSelectionRequired did not fire with 2 tracks:" << promptedTracks.size());

        auto *picker = qobject_cast<QQuickWindow *>(mainWin->property("trackPickerWindow").value<QObject *>());
        if (picker && picker->isVisible())
            picker->close();

        const int track1Id = promptedTracks[0].toMap().value(QStringLiteral("id")).toInt();
        const int track2Id = promptedTracks[1].toMap().value(QStringLiteral("id")).toInt();

        CHECK(docVM->openLocalPathWithSubtitleTrack(mkvPath, track1Id),
              "extracting ASS track from MKV failed");
        CHECK(docVM->filePath().isEmpty(), "MKV-extracted document should have empty filePath");
        CHECK(editBox->text() == QStringLiteral("MKV ASS Line"),
              "extracted MKV ASS text mismatch:" << editBox->text());

        CHECK(docVM->openLocalPathWithSubtitleTrack(mkvPath, track2Id),
              "extracting UTF8 track from MKV failed");
        CHECK(editBox->text() == QStringLiteral("MKV UTF8 Line"),
              "extracted MKV UTF8 text mismatch:" << editBox->text());
    }

    // 4. Hotkey command registration
    {
        const auto rows = hotkeys->rows(QStringLiteral("Default"), QString());
        auto hasCmd = [&](const QString &id) {
            for (const auto &entry : rows) {
                if (entry.toMap().value(QStringLiteral("command")).toString() == id)
                    return true;
            }
            return false;
        };
        CHECK(hasCmd(QStringLiteral("subtitle/open/charset")) &&
              hasCmd(QStringLiteral("subtitle/open/video")),
              "missing subtitle/open/charset or subtitle/open/video command");
    }

    qInfo() << "Stage 32C passed";
    return 0;
}
