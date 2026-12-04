#include "viewmodels/document_vm.h"
#include "viewmodels/edit_box_vm.h"
#include "viewmodels/preferences_vm.h"
#include "viewmodels/subtitle_grid_model.h"
#include "stage17a_attachments_test.h"

#include <QColor>
#include <QCoreApplication>
#include <QKeyEvent>
#include <QQuickItem>
#include <QQuickTextDocument>
#include <QTextBlock>
#include <QTextCharFormat>
#include <QTextDocument>
#include <QTextLayout>

namespace {
using namespace stage17a_attachments_test;

#define CHECK(condition, message) do { if (!(condition)) { \
    qCritical() << "Stage 31C-3:" << __LINE__ << message; return 1; \
} } while (false)

QTextCharFormat formatAt(const QTextDocument &doc, int position) {
    const auto block = doc.findBlock(position);
    if (!block.isValid() || !block.layout()) return {};
    const int offset = position - block.position();
    for (const auto &range : block.layout()->formats()) {
        if (offset >= range.start && offset < range.start + range.length)
            return range.format;
    }
    return {};
}
} // namespace

int runStage31C3IntegrationTest(QQmlApplicationEngine &engine) {
    auto *context = engine.rootContext();
    const auto vm = [&](const char *name) { return object(context->contextProperty(QLatin1String(name))); };
    auto *prefs = qobject_cast<PreferencesViewModel *>(vm("preferencesVM"));
    auto *editBoxVM = qobject_cast<EditBoxViewModel *>(vm("editBoxVM"));
    auto *grid = qobject_cast<SubtitleGridModel *>(vm("gridModel"));
    auto *docVM = qobject_cast<DocumentViewModel *>(vm("documentVM"));
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
    CHECK(prefs && editBoxVM && grid && docVM && window, "missing production VMs or main window");
    CHECK(prefs->setOption(QStringLiteral("App/Auto/Load Linked Files"), 0), "cannot disable linked-file prompt");

    docVM->newDocument();
    QCoreApplication::processEvents();
    CHECK(grid->rowCount() >= 1, "new document has no rows");

    auto *textArea = visualItem(window->contentItem(), QStringLiteral("editBoxTextArea"));
    auto *textBg = visualItem(window->contentItem(), QStringLiteral("editBoxTextBackground"));
    auto *calltipBox = visualItem(window->contentItem(), QStringLiteral("editBoxCalltip"));
    auto *startField = visualItem(window->contentItem(), QStringLiteral("editBoxStartField"));
    CHECK(textArea && textBg && calltipBox && startField, "missing EditBox QML items");

    auto *qQuickDoc = textArea->property("textDocument").value<QQuickTextDocument *>();
    CHECK(qQuickDoc && qQuickDoc->textDocument(), "missing editBox textDocument");
    QTextDocument *textDoc = qQuickDoc->textDocument();

    // 1. EditBox background & syntax highlighting colours (10 keys).
    const QColor defaultBg = textBg->property("color").value<QColor>();
    const QColor customBg(QStringLiteral("#121314"));
    const QColor customComment(QStringLiteral("#223344"));
    const QColor customDrawCmd(QStringLiteral("#334455"));
    const QColor customDrawX(QStringLiteral("#445566"));
    const QColor customDrawY(QStringLiteral("#556677"));
    const QColor customSlashes(QStringLiteral("#667788"));
    const QColor customErrorBg(QStringLiteral("#772222"));
    const QColor customKTemplate(QStringLiteral("#883399"));
    const QColor customKVar(QStringLiteral("#9944aa"));

    CHECK(prefs->setColorOverridesEnabled(QStringLiteral("syntax"), true) &&
          prefs->setColorOverride(QStringLiteral("syntax"), QStringLiteral("Colour/Subtitle/Background"), customBg) &&
          prefs->setColorOverride(QStringLiteral("syntax"), QStringLiteral("Comment"), customComment) &&
          prefs->setColorOverride(QStringLiteral("syntax"), QStringLiteral("Drawing Command"), customDrawCmd) &&
          prefs->setColorOverride(QStringLiteral("syntax"), QStringLiteral("Drawing X"), customDrawX) &&
          prefs->setColorOverride(QStringLiteral("syntax"), QStringLiteral("Drawing Y"), customDrawY) &&
          prefs->setColorOverride(QStringLiteral("syntax"), QStringLiteral("Slashes"), customSlashes) &&
          prefs->setColorOverride(QStringLiteral("syntax"), QStringLiteral("Background/Error"), customErrorBg) &&
          prefs->setColorOverride(QStringLiteral("syntax"), QStringLiteral("Karaoke Template"), customKTemplate) &&
          prefs->setColorOverride(QStringLiteral("syntax"), QStringLiteral("Karaoke Variable"), customKVar) &&
          prefs->setOption(QStringLiteral("Colour/Subtitle/Syntax/Underline/Drawing Endpoint"), true),
          "cannot set syntax colour overrides");
    QCoreApplication::processEvents();
    QTest::qWait(20);
    CHECK(textBg->property("color").value<QColor>() == customBg,
          "EditBox background override not applied:" << textBg->property("color"));

    const QString drawSample = QStringLiteral("{hello comment}{\\fad(100,200)\\p1}m 0 0 b 11 22 33 44 55 66{\\p0} }");
    editBoxVM->setText(drawSample);
    textArea->setProperty("text", drawSample);
    QCoreApplication::processEvents();
    QTest::qWait(20);

    auto fmtAtStr = [&](const QString &needle) {
        const int idx = drawSample.indexOf(needle);
        return idx >= 0 ? formatAt(*textDoc, idx) : QTextCharFormat();
    };
    CHECK(fmtAtStr(QStringLiteral("hello")).foreground().color() == customComment, "comment colour mismatch");
    CHECK(fmtAtStr(QStringLiteral("\\fad")).foreground().color() == customSlashes, "slashes colour mismatch");
    CHECK(fmtAtStr(QStringLiteral("(")).foreground().color() == customSlashes, "parenthesis colour mismatch");
    CHECK(fmtAtStr(QStringLiteral("m ")).foreground().color() == customDrawCmd, "drawing command colour mismatch");
    CHECK(fmtAtStr(QStringLiteral("11")).foreground().color() == customDrawX, "drawing X colour mismatch");
    CHECK(fmtAtStr(QStringLiteral("22")).foreground().color() == customDrawY, "drawing Y colour mismatch");
    CHECK(fmtAtStr(QStringLiteral("55")).fontUnderline() && fmtAtStr(QStringLiteral("66")).fontUnderline(),
          "spline endpoints must be underlined when option is true");
    const auto strayBraceFmt = formatAt(*textDoc, drawSample.lastIndexOf(u'}'));
    CHECK(strayBraceFmt.underlineStyle() == QTextCharFormat::WaveUnderline &&
          strayBraceFmt.background().color() == customErrorBg,
          "error background colour mismatch");

    // Toggling Underline/Drawing Endpoint off removes endpoint underline.
    CHECK(prefs->setOption(QStringLiteral("Colour/Subtitle/Syntax/Underline/Drawing Endpoint"), false),
          "cannot disable drawing endpoint underline");
    QCoreApplication::processEvents();
    QTest::qWait(20);
    CHECK(!fmtAtStr(QStringLiteral("55")).fontUnderline() && !fmtAtStr(QStringLiteral("66")).fontUnderline(),
          "spline endpoints remained underlined when option was false");

    // Karaoke template / variable tokens on a template line.
    editBoxVM->setComment(true);
    editBoxVM->setEffect(QStringLiteral("template line"));
    const QString kTemplateSample = QStringLiteral("!retime(\"line\",0,0)! $start");
    editBoxVM->setText(kTemplateSample);
    textArea->setProperty("text", kTemplateSample);
    QCoreApplication::processEvents();
    QTest::qWait(20);
    CHECK(formatAt(*textDoc, kTemplateSample.indexOf(QStringLiteral("!retime"))).foreground().color() == customKTemplate,
          "karaoke template colour mismatch");
    CHECK(formatAt(*textDoc, kTemplateSample.indexOf(QStringLiteral("$start"))).foreground().color() == customKVar,
          "karaoke variable colour mismatch");

    CHECK(prefs->setColorOverridesEnabled(QStringLiteral("syntax"), false), "cannot disable syntax overrides");
    QCoreApplication::processEvents();
    CHECK(textBg->property("color").value<QColor>() == defaultBg,
          "EditBox background did not revert when overrides disabled");

    // 2. Call Tips (App/Call Tips).
    editBoxVM->setComment(false);
    editBoxVM->setEffect(QString());
    const QString posSample = QStringLiteral("{\\pos(100,200)}Hello");
    editBoxVM->setText(posSample);
    textArea->setProperty("text", posSample);
    textArea->forceActiveFocus();
    QCoreApplication::processEvents();

    CHECK(prefs->setOption(QStringLiteral("App/Call Tips"), false), "cannot disable call tips");
    textArea->setProperty("cursorPosition", posSample.indexOf(QStringLiteral("100")) + 1);
    QCoreApplication::processEvents();
    CHECK(!calltipBox->isVisible(), "calltip visible while App/Call Tips is false");

    CHECK(prefs->setOption(QStringLiteral("App/Call Tips"), true), "cannot enable call tips");
    QCoreApplication::processEvents();
    CHECK(calltipBox->isVisible(), "calltip not visible when App/Call Tips is true");
    const QString tipText = calltipBox->property("calltipText").toString();
    const int hi1Start = calltipBox->property("highlightStart").toInt();
    const int hi1End = calltipBox->property("highlightEnd").toInt();
    CHECK(tipText.contains(QStringLiteral("\\pos")) && hi1End > hi1Start,
          "unexpected calltip content:" << tipText << hi1Start << hi1End);

    textArea->setProperty("cursorPosition", posSample.indexOf(QStringLiteral("200")) + 1);
    QCoreApplication::processEvents();
    const int hi2Start = calltipBox->property("highlightStart").toInt();
    CHECK(calltipBox->isVisible() && hi2Start > hi1Start,
          "calltip parameter highlight did not advance:" << hi1Start << hi2Start);

    textArea->setProperty("cursorPosition", posSample.indexOf(QStringLiteral("Hello")));
    QCoreApplication::processEvents();
    CHECK(!calltipBox->isVisible(), "calltip did not hide outside override block");

    // 3. TimeEdit Overwrite Mode (Subtitle/Time Edit/Insert Mode).
    CHECK(prefs->setOption(QStringLiteral("Subtitle/Time Edit/Insert Mode"), true),
          "cannot enable time edit overwrite mode");
    editBoxVM->setByFrame(false);
    editBoxVM->setStartTime(QStringLiteral("0:00:00.00"));
    startField->setProperty("text", QStringLiteral("0:00:00.00"));
    startField->forceActiveFocus();
    QCoreApplication::processEvents();

    auto sendKey = [&](QQuickItem *target, Qt::Key key, const QString &ch = QString()) {
        QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier, ch);
        QCoreApplication::sendEvent(target, &press);
        QKeyEvent release(QEvent::KeyRelease, key, Qt::NoModifier, ch);
        QCoreApplication::sendEvent(target, &release);
        QCoreApplication::processEvents();
    };

    startField->setProperty("cursorPosition", 0);
    sendKey(startField, Qt::Key_1, QStringLiteral("1"));
    CHECK(startField->property("text").toString() == QStringLiteral("1:00:00.00") &&
          startField->property("cursorPosition").toInt() == 1,
          "overwrite digit 1 failed:" << startField->property("text") << startField->property("cursorPosition"));

    // Cursor is on ':'; typing '2' skips ':' and overwrites the tens-of-minutes digit.
    sendKey(startField, Qt::Key_2, QStringLiteral("2"));
    CHECK(startField->property("text").toString() == QStringLiteral("1:20:00.00") &&
          startField->property("cursorPosition").toInt() == 3,
          "overwrite digit 2 after ':' failed:" << startField->property("text") << startField->property("cursorPosition"));

    // Backspace in overwrite mode moves cursor left without deleting; Delete does nothing.
    sendKey(startField, Qt::Key_Backspace);
    CHECK(startField->property("text").toString() == QStringLiteral("1:20:00.00") &&
          startField->property("cursorPosition").toInt() == 2,
          "overwrite backspace failed:" << startField->property("text") << startField->property("cursorPosition"));
    sendKey(startField, Qt::Key_Delete);
    CHECK(startField->property("text").toString() == QStringLiteral("1:20:00.00"),
          "overwrite delete modified text:" << startField->property("text"));

    // Turning Subtitle/Time Edit/Insert Mode off restores normal insert/backspace editing.
    CHECK(prefs->setOption(QStringLiteral("Subtitle/Time Edit/Insert Mode"), false),
          "cannot disable time edit overwrite mode");
    QCoreApplication::processEvents();
    sendKey(startField, Qt::Key_Backspace);
    CHECK(startField->property("text").toString().length() == 9,
          "insert mode backspace did not delete:" << startField->property("text"));

    qInfo() << "Stage 31C-3 passed";
    return 0;
}
