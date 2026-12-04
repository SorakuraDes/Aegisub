#include "ass_syntax_highlighter.h"

#include <QRegularExpression>
#include <QSignalBlocker>
#include <QTextCharFormat>
#include <libaegisub/ass/dialogue_parser.h>

AssSyntaxHighlighter::AssSyntaxHighlighter(QObject *parent)
: QSyntaxHighlighter(parent) {}

void AssSyntaxHighlighter::setTarget(QQuickTextDocument *target) {
    if (target_ == target) return;
    target_ = target;
    setDocument(target ? target->textDocument() : nullptr);
    refreshFormats(); // Flush Qt's deferred first pass before returning to QML.
    emit targetChanged();
}

void AssSyntaxHighlighter::setSpellService(SpellService *service) {
    if (spell_service_ == service) return;
    if (spell_service_)
        disconnect(spell_service_, nullptr, this, nullptr);
    spell_service_ = service;
    if (service)
        connect(service, &SpellService::dictionaryChanged, this, &AssSyntaxHighlighter::refreshFormats);
    refreshFormats();
}

void AssSyntaxHighlighter::setTemplateLine(bool value) {
    if (template_line_ == value) return;
    template_line_ = value;
    refreshFormats();
}

void AssSyntaxHighlighter::setUnderlineDrawingEndpoints(bool value) {
    if (underline_drawing_endpoints_ == value) return;
    underline_drawing_endpoints_ = value;
    refreshFormats();
    emit underlineDrawingEndpointsChanged();
}

void AssSyntaxHighlighter::setPrimary(const QColor &color) {
    if (!color.isValid() || color == primary_) return;
    primary_ = color;
    refreshFormats();
    emit primaryChanged();
}

void AssSyntaxHighlighter::setDarkMode(bool dark) {
    if (dark == dark_) return;
    dark_ = dark;
    refreshFormats();
    emit darkModeChanged();
}

void AssSyntaxHighlighter::setColors(const QVariantMap &colors) {
    if (colors_ == colors) return;
    colors_ = colors;
    refreshFormats();
    emit colorsChanged();
}

void AssSyntaxHighlighter::refreshFormats() {
    // Qt Quick 6.6 forwards QTextDocument's formatting notification as a text
    // edit. The document/layout still needs those notifications to repaint.
    // Silence only the owning TextEdit's outward signals during this pass.
    const QSignalBlocker guard(target_ ? target_->parent() : nullptr);
    rehighlight();
}

void AssSyntaxHighlighter::highlightBlock(const QString &text) {
    namespace dt = agi::ass::DialogueTokenType;
    namespace ss = agi::ass::SyntaxStyle;
    static const QRegularExpression assHex(QStringLiteral("&[Hh][0-9A-Fa-f]{1,8}&?"));
    const QColor punctuation = dark_ ? QColor(0xc2, 0xca, 0xcd) : QColor(0x47, 0x55, 0x5a);
    const auto effective = [this](const char *key, const QColor &fallback) {
        const auto color = colors_.value(QLatin1String(key)).value<QColor>();
        return color.isValid() ? color : fallback;
    };
    const auto makeFg = [](const QColor &color) {
        QTextCharFormat fmt;
        fmt.setForeground(color);
        return fmt;
    };

    const QColor slashesOverride = colors_.value(QLatin1String("Slashes")).value<QColor>();
    const QTextCharFormat brackets = makeFg(effective("Brackets", punctuation));
    const QTextCharFormat tags = makeFg(effective("Tags", primary_));
    const QColor parameterColor = effective("Parameters", dark_ ? QColor(0xff, 0xc6, 0x85) : QColor(0x83, 0x46, 0x00));
    const QTextCharFormat parameter = makeFg(parameterColor);
    const QColor hexColor = effective("Parameters", dark_ ? QColor(0xaf, 0xdf, 0xa5) : QColor(0x26, 0x68, 0x38));
    const QTextCharFormat hex = makeFg(hexColor);
    const QTextCharFormat escape = makeFg(effective("Line Break", dark_ ? QColor(0xd7, 0xb9, 0xff) : QColor(0x6d, 0x42, 0x95)));
    const QTextCharFormat comment = makeFg(effective("Comment", dark_ ? QColor(0x9e, 0xa8, 0xad) : QColor(0x5f, 0x6b, 0x70)));
    const QTextCharFormat drawingCmd = makeFg(effective("Drawing Command", dark_ ? QColor(0x80, 0xcb, 0xc4) : QColor(0x00, 0x69, 0x5c)));
    const QTextCharFormat drawingX = makeFg(effective("Drawing X", dark_ ? QColor(0xef, 0x9a, 0x9a) : QColor(0x5a, 0x28, 0x28)));
    const QTextCharFormat drawingY = makeFg(effective("Drawing Y", dark_ ? QColor(0xa5, 0xd6, 0xa7) : QColor(0x28, 0x5a, 0x28)));
    QTextCharFormat drawingEndpointX = drawingX;
    QTextCharFormat drawingEndpointY = drawingY;
    if (underline_drawing_endpoints_) {
        drawingEndpointX.setFontUnderline(true);
        drawingEndpointY.setFontUnderline(true);
    }
    const QTextCharFormat karaokeTemplate = makeFg(effective("Karaoke Template", dark_ ? QColor(0xce, 0x93, 0xd8) : QColor(0x80, 0x00, 0xc0)));
    const QTextCharFormat karaokeVariable = makeFg(effective("Karaoke Variable", dark_ ? QColor(0xb3, 0x9d, 0xdb) : QColor(0x6a, 0x1b, 0x9a)));
    const QTextCharFormat punctFmt = makeFg(slashesOverride.isValid() ? slashesOverride : punctuation);
    const QTextCharFormat tagSlashFmt = makeFg(slashesOverride.isValid() ? slashesOverride : primary_);

    QTextCharFormat error;
    error.setForeground(effective("Error", dark_ ? QColor(0xff, 0xb4, 0xab) : QColor(0xba, 0x1a, 0x1a)));
    error.setUnderlineStyle(QTextCharFormat::WaveUnderline);
    if (const QColor errorBg = colors_.value(QLatin1String("Background/Error")).value<QColor>(); errorBg.isValid())
        error.setBackground(errorBg);

    const auto bytes = text.toStdString(); // UTF-8; Qt layout offsets are UTF-16.
    auto advanceUtf16 = [&](size_t &byteIdx, size_t nextByte, int &utf16Pos) {
        for (; byteIdx < nextByte; ++byteIdx) {
            const unsigned char c = static_cast<unsigned char>(bytes[byteIdx]);
            if ((c & 0xc0) != 0x80) utf16Pos += c >= 0xf0 ? 2 : 1;
        }
    };

    auto tokens = agi::ass::TokenizeDialogueBody(bytes, template_line_);

    // Find unclosed '{' before SplitWords() merges trailing unclosed blocks into TEXT.
    int open = -1;
    {
        size_t byte = 0;
        int end = 0;
        for (const auto &token : tokens) {
            const int start = end;
            advanceUtf16(byte, byte + token.length, end);
            if (token.type == dt::OVR_BEGIN) open = start;
            else if (token.type == dt::OVR_END) open = -1;
        }
    }

    try {
        agi::ass::SplitWords(bytes, tokens);
    } catch (...) {
        // Fallback when global locale lacks boost::locale boundary_indexing.
    }
    const auto styles = agi::ass::SyntaxHighlight(bytes, tokens, nullptr);

    size_t byte = 0;
    int end = 0;
    for (const auto &range : styles) {
        const int start = end;
        advanceUtf16(byte, byte + range.length, end);
        const int length = end - start;
        switch (range.type) {
        case ss::NORMAL:
            // The renderer treats stray closing braces as text. Flag only the brace.
            for (int i = start; i < end; ++i)
                if (text.at(i) == u'}') setFormat(i, 1, error);
            break;
        case ss::COMMENT:
            setFormat(start, length, comment);
            break;
        case ss::DRAWING_CMD:
            setFormat(start, length, drawingCmd);
            break;
        case ss::DRAWING_X:
            setFormat(start, length, drawingX);
            break;
        case ss::DRAWING_Y:
            setFormat(start, length, drawingY);
            break;
        case ss::DRAWING_ENDPOINT_X:
            setFormat(start, length, drawingEndpointX);
            break;
        case ss::DRAWING_ENDPOINT_Y:
            setFormat(start, length, drawingEndpointY);
            break;
        case ss::OVERRIDE:
            setFormat(start, length, brackets);
            break;
        case ss::PUNCTUATION:
            if (slashesOverride.isValid()) {
                setFormat(start, length, punctFmt);
            } else {
                for (int i = start; i < end; ++i)
                    setFormat(i, 1, text.at(i) == u'\\' ? tagSlashFmt : punctFmt);
            }
            break;
        case ss::TAG:
            setFormat(start, length, tags);
            break;
        case ss::ERROR:
            setFormat(start, length, error);
            break;
        case ss::PARAMETER: {
            setFormat(start, length, parameter);
            auto matches = assHex.globalMatch(text.mid(start, length));
            while (matches.hasNext()) {
                const auto m = matches.next();
                setFormat(start + m.capturedStart(), m.capturedLength(), hex);
            }
            break;
        }
        case ss::LINE_BREAK:
            setFormat(start, length, escape);
            break;
        case ss::KARAOKE_TEMPLATE:
            setFormat(start, length, karaokeTemplate);
            break;
        case ss::KARAOKE_VARIABLE:
            setFormat(start, length, karaokeVariable);
            break;
        }
    }
    if (open >= 0) setFormat(open, 1, error);

    if (spell_service_ && spell_service_->enabled()) {
        QTextCharFormat misspelled;
        misspelled.setUnderlineStyle(QTextCharFormat::DotLine);
        misspelled.setUnderlineColor(dark_ ? QColor(0xff, 0xb4, 0xab) : QColor(0xb3, 0x26, 0x1e));
        size_t wordByte = 0;
        int wordEnd = 0;
        for (const auto &token : tokens) {
            const int start = wordEnd;
            const size_t tokenStart = wordByte;
            advanceUtf16(wordByte, wordByte + token.length, wordEnd);
            if (token.type == dt::WORD && !spell_service_->check(bytes.substr(tokenStart, token.length)))
                setFormat(start, wordEnd - start, misspelled);
        }
    }
}
