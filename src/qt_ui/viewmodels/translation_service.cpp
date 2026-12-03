// Before Qt headers: libaegisub's signal header uses `slots` as a member name.
#include "../../options.h"
#include <libaegisub/path.h>

#include "translation_service.h"
#include "../aegisub_core.h"
#include "acconf.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QQmlEngine>
#include <QRegularExpression>
#include <QVariantMap>
#include <QtEndian>

#include <exception>
#include <utility>

namespace {
constexpr auto languageOption = "App/Language";
const auto english = QStringLiteral("en_US");
const auto catalogSuffix = QStringLiteral("/LC_MESSAGES/aegisub.mo");

QStringList translationRoots() {
    const QString fromEnv = qEnvironmentVariable("AEGISUB_PO_DIR");
    if (!fromEnv.isEmpty())
        return {fromEnv};

    const QDir app(QCoreApplication::applicationDirPath());
    QStringList roots;
    // Prefer catalogs beside the executable, then the build and install trees.
    for (const auto *relative : {"po", "locale", "../../po", "../po", "../share/locale"})
        roots << QDir::cleanPath(app.filePath(QString::fromLatin1(relative)));
    if (config::path)
        roots << QString::fromStdWString(config::path->Decode("?data/locale/").wstring());
#ifdef P_LOCALE
    roots << QStringLiteral(P_LOCALE);
#endif
    roots.removeDuplicates();
    return roots;
}

QLocale catalogLocale(QString code) {
    if (code.endsWith(QLatin1String("@latin")))
        code = code.section(QLatin1Char('@'), 0, 0).section(QLatin1Char('_'), 0, 0)
             + QStringLiteral("_Latn_") + code.section(QLatin1Char('@'), 0, 0).section(QLatin1Char('_'), 1, 1);
    return QLocale(code);
}

QString displayName(const QString &code) {
    const auto locale = catalogLocale(code);
    QString name = locale.nativeLanguageName();
    if (name.isEmpty())
        return code;
    const QString territory = locale.nativeTerritoryName();
    if (code.contains(QLatin1Char('_')) && !territory.isEmpty())
        name += QStringLiteral(" (%1)").arg(territory);
    return QStringLiteral("%1 [%2]").arg(name, code);
}
QString withoutMnemonics(QString text) {
    // Consume escaped ampersands before matching single mnemonic markers.
    static const QRegularExpression markers(QStringLiteral(R"(\(&[^&()]\)|&&|&)"));
    QString result;
    qsizetype offset = 0;
    auto matches = markers.globalMatch(text);
    while (matches.hasNext()) {
        const auto match = matches.next();
        result += QStringView(text).mid(offset, match.capturedStart() - offset);
        if (match.capturedLength() == 2)
            result += QLatin1Char('&');
        offset = match.capturedEnd();
    }
    result += QStringView(text).mid(offset);
    return result;
}
} // namespace

TranslationService::TranslationService(QObject *parent) : QObject(parent) {
    const QRegularExpression localeCode(QStringLiteral("^[A-Za-z]{2,3}(?:_[A-Za-z0-9]+)*(?:@[A-Za-z0-9_-]+)?$"));
    for (const auto &root : translationRoots()) {
        const QDir dir(root);
        for (const auto &code : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
            if (code == english || catalog_paths_.contains(code) || !localeCode.match(code).hasMatch())
                continue;
            const QFileInfo catalog(dir.filePath(code + catalogSuffix));
            if (catalog.isFile() && catalog.isReadable())
                catalog_paths_.insert(code, catalog.absoluteFilePath());
        }
    }
    catalog_order_ = catalog_paths_.keys();
    catalog_order_.sort(Qt::CaseInsensitive);
    catalog_order_.prepend(english);

    if (config::opt) {
        try {
            preference_ = QString::fromStdString(OPT_GET(languageOption)->GetString());
        } catch (const agi::Exception &e) {
            qWarning("Could not read App/Language: %s", e.GetMessage().c_str());
        }
    }
    forced_ = qEnvironmentVariable("AEGISUB_QT_LANGUAGE").trimmed();
    if (forced())
        activate(candidates(forced_) << english);
    else
        activate(candidates(preference_) + systemCandidates());
}

void TranslationService::setQmlEngine(QQmlEngine *engine) {
    engine_ = engine;
}

QVariantList TranslationService::availableLanguages() const {
    QVariantList list;
    for (const auto &code : catalog_order_)
        list.append(QVariantMap{{QStringLiteral("code"), code}, {QStringLiteral("name"), displayName(code)}});
    return list;
}

QStringList TranslationService::candidates(const QString &requested) const {
    if (requested.isEmpty())
        return {};
    // Accept POSIX/BCP47 spellings while retaining gettext's exact directory id.
    QString code = requested;
    code.replace(QLatin1Char('-'), QLatin1Char('_'));
    const int dot = code.indexOf(QLatin1Char('.'));
    if (dot >= 0) {
        const int modifier = code.indexOf(QLatin1Char('@'), dot);
        code.remove(dot, modifier < 0 ? code.size() - dot : modifier - dot);
    }
    const QLocale locale = catalogLocale(code);
    if (locale.language() == QLocale::English)
        return {english};
    QStringList codes{code};
    if (code.startsWith(QLatin1String("sr_Latn"), Qt::CaseInsensitive))
        codes << QStringLiteral("sr_RS@latin");
    if (locale.language() != QLocale::C)
        codes << locale.name() << locale.name().section(QLatin1Char('_'), 0, 0);
    codes.removeDuplicates();
    return codes;
}

QStringList TranslationService::systemCandidates() const {
    QStringList codes;
    for (const auto &language : QLocale::system().uiLanguages())
        codes += candidates(language);
    codes << english;
    codes.removeDuplicates();
    return codes;
}

bool TranslationService::load(const QString &code, Catalog &catalog) const {
    if (code == english) {
        catalog = {};
        return true;
    }
    const auto path = catalog_paths_.constFind(code);
    if (path == catalog_paths_.cend())
        return false;
    QFile file(*path);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QByteArray data = file.readAll();
    if (data.size() < 28 || file.error() != QFileDevice::NoError)
        return false;

    // GNU MO revision 0/1 originals and translations tables. Treat all
    // offsets as untrusted and check bounds before taking a pointer or slice.
    constexpr quint32 magic = 0x950412de;
    const bool little = qFromLittleEndian<quint32>(data.constData()) == magic;
    if (!little && qFromBigEndian<quint32>(data.constData()) != magic)
        return false;
    auto u32 = [&](quint64 offset) {
        const auto *p = data.constData() + offset;
        return little ? qFromLittleEndian<quint32>(p) : qFromBigEndian<quint32>(p);
    };
    const quint64 size = data.size();
    const quint64 count = u32(8);
    const quint64 originals = u32(12);
    const quint64 translations = u32(16);
    if (originals + count * 8 > size || translations + count * 8 > size)
        return false;

    Catalog next;
    for (quint64 i = 0; i < count; ++i) {
        const quint64 olen = u32(originals + i * 8);
        const quint64 ooff = u32(originals + i * 8 + 4);
        const quint64 tlen = u32(translations + i * 8);
        const quint64 toff = u32(translations + i * 8 + 4);
        if (ooff + olen > size || toff + tlen > size)
            return false;
        if (olen && tlen) {
            const auto id = data.mid(ooff, olen);
            if (id.contains('\0'))
                continue;
            const auto value = withoutMnemonics(QString::fromUtf8(data.constData() + toff, tlen));
            next.exact.insert(id, value);
            if (id.contains('&')) {
                const auto plain = withoutMnemonics(QString::fromUtf8(id)).toUtf8();
                // In case of collisions keep the first entry in catalog order.
                if (!next.withoutMnemonics.contains(plain))
                    next.withoutMnemonics.insert(plain, value);
            }
        }
    }
    // The wx catalog has no plain Timing/View msgids, and its mnemonic
    // versions use different wording. It leaves Stripped Text untranslated.
    const auto addQtLabel = [&next](const QByteArray &id, const QString &value) {
        if (!next.exact.contains(id))
            next.exact.insert(id, value);
    };
    if (code == QStringLiteral("zh_CN")) {
        addQtLabel("Timing", QStringLiteral("时间"));
        addQtLabel("View", QStringLiteral("视图"));
        addQtLabel("Stripped Text", QStringLiteral("去除标签的文本"));
        addQtLabel("Create new Fold", QStringLiteral("新建折叠"));
        addQtLabel("Toggle Folds", QStringLiteral("切换折叠"));
        addQtLabel("Clear Folds", QStringLiteral("清除折叠"));
        addQtLabel("Open all Folds", QStringLiteral("展开所有折叠"));
        addQtLabel("Close all Folds", QStringLiteral("收起所有折叠"));
        addQtLabel("Clear all Folds", QStringLiteral("清除所有折叠"));
        addQtLabel("OK", QStringLiteral("确定"));
        addQtLabel("Apply", QStringLiteral("应用"));
        addQtLabel("Unsaved Changes", QStringLiteral("未保存的更改"));
        addQtLabel("The current subtitle file has unsaved changes.", QStringLiteral("当前字幕文件有未保存的更改。"));
        addQtLabel("Do you want to save them before continuing?", QStringLiteral("是否先保存更改再继续？"));
        addQtLabel("Save", QStringLiteral("保存"));
        addQtLabel("Discard", QStringLiteral("放弃"));
        addQtLabel("Open subtitle file", QStringLiteral("打开字幕文件"));
        addQtLabel("Save subtitle file as", QStringLiteral("字幕文件另存为"));
        addQtLabel("Open video file", QStringLiteral("打开视频文件"));
        addQtLabel("Open audio file", QStringLiteral("打开音频文件"));
        addQtLabel("Open timecodes file", QStringLiteral("打开时间码文件"));
        addQtLabel("Save timecodes file", QStringLiteral("保存时间码文件"));
        addQtLabel("Open keyframes file", QStringLiteral("打开关键帧文件"));
        addQtLabel("Save keyframes file", QStringLiteral("保存关键帧文件"));
        addQtLabel("Save audio clip", QStringLiteral("保存音频片段"));
        addQtLabel("Select File", QStringLiteral("选择文件"));
        addQtLabel("Add Automation script", QStringLiteral("添加自动化脚本"));
        addQtLabel("Export subtitles file", QStringLiteral("导出字幕文件"));
        addQtLabel("Choose Graphics to Attach", QStringLiteral("选择要附加的图形"));
        addQtLabel("Choose Fonts to Attach", QStringLiteral("选择要附加的字体"));
        addQtLabel("Select folder to save fonts on", QStringLiteral("选择保存字体的文件夹"));
        addQtLabel("Select archive file name", QStringLiteral("选择压缩文件名"));
        addQtLabel("Subtitle files", QStringLiteral("字幕文件"));
        addQtLabel("ASS subtitles", QStringLiteral("ASS 字幕"));
        addQtLabel("SRT subtitles", QStringLiteral("SRT 字幕"));
        addQtLabel("Video files", QStringLiteral("视频文件"));
        addQtLabel("Audio/Video files", QStringLiteral("音频或视频文件"));
        addQtLabel("Timecodes files", QStringLiteral("时间码文件"));
        addQtLabel("Keyframe files", QStringLiteral("关键帧文件"));
        addQtLabel("WAV audio", QStringLiteral("WAV 音频"));
        addQtLabel("Lua scripts", QStringLiteral("Lua 脚本"));
        addQtLabel("All Files", QStringLiteral("所有文件"));
        addQtLabel("Matched %1 line(s); selected %2 line(s)", QStringLiteral("匹配 %1 行；已选中 %2 行"));
        addQtLabel("The document or selection has changed.", QStringLiteral("文档或选区已更改。"));
        addQtLabel("Attach Fonts", QStringLiteral("附加字体"));
        addQtLabel("Encoded size", QStringLiteral("编码后大小"));
        addQtLabel("No attachments", QStringLiteral("无附件"));
        addQtLabel("bytes", QStringLiteral("字节"));
        addQtLabel("Extract Attachment", QStringLiteral("提取附件"));
        addQtLabel("Extract Attachments to Folder", QStringLiteral("提取附件到文件夹"));
        addQtLabel("Copy Log", QStringLiteral("复制日志"));
        addQtLabel("Collecting fonts...", QStringLiteral("正在收集字体…"));
        addQtLabel("Font collection failed", QStringLiteral("字体收集失败"));
        addQtLabel("Font files found: %1; missing: %2", QStringLiteral("找到 %1 个字体文件；缺失 %2 项"));
        addQtLabel("Zip Archives (*.zip)", QStringLiteral("ZIP 压缩文件 (*.zip)"));
        addQtLabel("Align to Video by Key Point...", QStringLiteral("按关键点对齐到视频..."));
        addQtLabel("Align subtitle to video by key point", QStringLiteral("按关键点将字幕对齐到视频"));
        addQtLabel("Aligning subtitle to video...", QStringLiteral("正在将字幕对齐到视频…"));
        addQtLabel("Could not decode the video frame.", QStringLiteral("无法解码视频帧。"));
        addQtLabel("Selected position and color are not within tolerance!", QStringLiteral("所选位置的像素颜色超出容差。"));
        addQtLabel("Color", QStringLiteral("颜色"));
        addQtLabel("Tolerance", QStringLiteral("容差"));
    } else if (code == QStringLiteral("zh_TW")) {
        addQtLabel("Align to Video by Key Point...", QStringLiteral("依關鍵點對齊至影片..."));
        addQtLabel("Align subtitle to video by key point", QStringLiteral("依關鍵點將字幕對齊至影片"));
        addQtLabel("Aligning subtitle to video...", QStringLiteral("正在將字幕對齊至影片…"));
        addQtLabel("Could not decode the video frame.", QStringLiteral("無法解碼影片影格。"));
        addQtLabel("Selected position and color are not within tolerance!", QStringLiteral("所選位置的像素色彩超出容差。"));
        addQtLabel("Color", QStringLiteral("色彩"));
        addQtLabel("Tolerance", QStringLiteral("容差"));
    }
    if (code == QStringLiteral("zh_CN") || code == QStringLiteral("zh_TW")) {
        const bool traditional = code == QStringLiteral("zh_TW");
        addQtLabel("New storage", traditional ? QStringLiteral("新增樣式庫") : QStringLiteral("新建样式库"));
        addQtLabel("Delete storage", traditional ? QStringLiteral("刪除樣式庫") : QStringLiteral("删除样式库"));
        addQtLabel("Storage name cannot be empty", traditional ? QStringLiteral("樣式庫名稱不能留空") : QStringLiteral("样式库名称不能为空"));
        addQtLabel("Could not delete the style storage", traditional ? QStringLiteral("無法刪除樣式庫") : QStringLiteral("无法删除样式库"));
        addQtLabel("Could not save the style storage", traditional ? QStringLiteral("無法儲存樣式庫") : QStringLiteral("无法保存样式库"));
        addQtLabel("Delete storage \u201c%1\u201d?", traditional ? QStringLiteral("刪除樣式庫「%1」？") : QStringLiteral("删除样式库“%1”？"));
        addQtLabel("Delete the selected styles?", traditional ? QStringLiteral("刪除所選的樣式？") : QStringLiteral("删除所选样式？"));
        addQtLabel("A style named \u201c%1\u201d already exists. Overwrite it?", traditional ? QStringLiteral("樣式「%1」已存在。要覆寫嗎？") : QStringLiteral("样式“%1”已存在。要覆盖吗？"));
        addQtLabel("Skip", traditional ? QStringLiteral("跳過") : QStringLiteral("跳过"));
        addQtLabel("Overwrite", traditional ? QStringLiteral("覆寫") : QStringLiteral("覆盖"));
        addQtLabel("Sort", traditional ? QStringLiteral("排序") : QStringLiteral("排序"));
        addQtLabel("Import styles...", traditional ? QStringLiteral("匯入樣式...") : QStringLiteral("导入样式..."));
        addQtLabel("Copy to current script", traditional ? QStringLiteral("複製到目前腳本") : QStringLiteral("复制到当前脚本"));
        addQtLabel("Copy to storage", traditional ? QStringLiteral("複製到樣式庫") : QStringLiteral("复制到样式库"));
        addQtLabel("Storage", traditional ? QStringLiteral("樣式庫") : QStringLiteral("样式库"));
        addQtLabel("Current Script", traditional ? QStringLiteral("目前腳本") : QStringLiteral("当前脚本"));
        addQtLabel("No recovery files found.", traditional ? QStringLiteral("找不到復原檔案。") : QStringLiteral("未找到恢复文件。"));
        addQtLabel("Recovery files open as editable copies. Use Save As to keep your changes.", traditional ? QStringLiteral("復原檔案會以可編輯的副本開啟。請使用另存新檔儲存變更。") : QStringLiteral("恢复文件以可编辑的副本打开。请使用另存为保存更改。"));
        addQtLabel("Style names cannot contain commas or line breaks", traditional ? QStringLiteral("樣式名稱不能包含逗號或換行") : QStringLiteral("样式名称不能包含逗号或换行"));
        addQtLabel("Style name cannot be empty", traditional ? QStringLiteral("樣式名稱不能留空") : QStringLiteral("样式名称不能为空"));
        addQtLabel("A style with this name already exists", traditional ? QStringLiteral("已有同名樣式") : QStringLiteral("已有同名样式"));
        addQtLabel("%1 [ORIGINAL BACKUP]", traditional ? QStringLiteral("%1 [原始備份]") : QStringLiteral("%1 [原件备份]"));
        addQtLabel("%1 [RECOVERED]", traditional ? QStringLiteral("%1 [已復原]") : QStringLiteral("%1 [已恢复]"));
        addQtLabel("Border", traditional ? QStringLiteral("邊框") : QStringLiteral("边框"));
        addQtLabel("Outline width", traditional ? QStringLiteral("描邊寬度") : QStringLiteral("描边宽度"));
        addQtLabel("Shadow depth", traditional ? QStringLiteral("陰影深度") : QStringLiteral("阴影深度"));
        addQtLabel("Outline + Shadow", traditional ? QStringLiteral("描邊和陰影") : QStringLiteral("描边和阴影"));
        addQtLabel("Opaque Box", traditional ? QStringLiteral("不透明方框") : QStringLiteral("不透明方框"));
        addQtLabel("Preview Text", traditional ? QStringLiteral("預覽文字") : QStringLiteral("预览文字"));
        addQtLabel("Catalog", traditional ? QStringLiteral("選擇樣式庫") : QStringLiteral("选择样式库"));
    }
    catalog = std::move(next);
    return true;
}

void TranslationService::activate(const QStringList &codes) {
    for (const auto &code : codes) {
        if (!load(code, catalog_))
            continue;
        language_ = code;
        return;
    }
}

QString TranslationService::t(const QString &msgid) const {
    // Register every use in a live QML binding, including nested JS calls,
    // with the engine's translation dependency. C++ callers still use t().
    if (engine_)
        engine_->markCurrentFunctionAsTranslationBinding();
    const auto key = msgid.toUtf8();
    if (const auto exact = catalog_.exact.constFind(key); exact != catalog_.exact.cend())
        return *exact;
    if (const auto plain = catalog_.withoutMnemonics.constFind(key); plain != catalog_.withoutMnemonics.cend())
        return *plain;
    return msgid;
}

void TranslationService::clearError() {
    if (error_.isEmpty())
        return;
    error_.clear();
    emit errorChanged();
}

bool TranslationService::fail(const QString &error) {
    if (error_ != error) {
        error_ = error;
        emit errorChanged();
    }
    return false;
}

bool TranslationService::setLanguage(const QString &code) {
    if (forced())
        return fail(t(QStringLiteral("Language is set by AEGISUB_QT_LANGUAGE.")));

    QString nextLanguage = code;
    Catalog nextCatalog;
    if (code.isEmpty()) {
        for (const auto &candidate : systemCandidates()) {
            if (load(candidate, nextCatalog)) {
                nextLanguage = candidate;
                break;
            }
        }
    } else if (!load(code, nextCatalog)) {
        return fail(t(QStringLiteral("Could not load the selected language catalog.")));
    }

    if (!config::opt)
        return fail(t(QStringLiteral("The shared configuration is unavailable.")));
    QString saveError;
    try {
        auto *option = OPT_SET(languageOption);
        const auto previous = option->GetString();
        if (const auto requested = code.toStdString(); requested != previous) {
            option->SetString(requested);
            if (!aegisub_qt::FlushOptions(&saveError)) {
                option->SetString(previous);
                return fail(saveError.isEmpty() ? t(QStringLiteral("Could not write the configuration file.")) : saveError);
            }
        }
    } catch (const agi::Exception &e) {
        return fail(QString::fromStdString(e.GetMessage()));
    } catch (const std::exception &e) {
        return fail(QString::fromUtf8(e.what()));
    } catch (...) {
        return fail(t(QStringLiteral("Could not write the configuration file.")));
    }

    const bool preferenceChanged = preference_ != code;
    const bool languageChanged = language_ != nextLanguage || catalog_ != nextCatalog;
    preference_ = code;
    language_ = nextLanguage;
    catalog_ = std::move(nextCatalog);
    clearError();
    if (preferenceChanged)
        emit this->preferenceChanged();
    if (languageChanged)
        emit this->languageChanged();
    return true;
}
