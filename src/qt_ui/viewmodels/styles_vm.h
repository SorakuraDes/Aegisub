#pragma once

// agi::signal (via ass_file.h) has members named `slots`; keep this before any
// Qt header for the same reason ass_file.h is included first in the .cpp.
#include <libaegisub/signal.h>

#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QVariantList>

#include <functional>
#include <memory>

#include <string>
#include <vector>

class AssDialogue;
class AssFile;
class AssStyle;
class AssStyleStorage;
class UndoManager;

/// Edits project styles and persists the selected user catalog.
/// Project styles use the shared undo stack. Catalog edits save independently.
class StylesViewModel final : public QObject {
    Q_OBJECT

    Q_PROPERTY(QStringList styleNames READ styleNames NOTIFY styleNamesChanged)
    Q_PROPERTY(int currentIndex READ currentIndex WRITE setCurrentIndex NOTIFY currentIndexChanged)
    /// Human readable feedback for failed operations (e.g. duplicate name).
    Q_PROPERTY(QStringList catalogs READ catalogs NOTIFY catalogChanged)
    Q_PROPERTY(QString catalog READ catalog NOTIFY catalogChanged)
    Q_PROPERTY(QStringList storageNames READ storageNames NOTIFY storageChanged)
    Q_PROPERTY(bool editing READ editing NOTIFY editStateChanged)
    Q_PROPERTY(QStringList importNames READ importNames NOTIFY importChanged)
    Q_PROPERTY(QString conflictName READ conflictName NOTIFY conflictChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)

    Q_PROPERTY(QString name READ name WRITE setName NOTIFY styleChanged)
    Q_PROPERTY(QString fontName READ fontName WRITE setFontName NOTIFY styleChanged)
    Q_PROPERTY(double fontSize READ fontSize WRITE setFontSize NOTIFY styleChanged)
    Q_PROPERTY(bool bold READ bold WRITE setBold NOTIFY styleChanged)
    Q_PROPERTY(bool italic READ italic WRITE setItalic NOTIFY styleChanged)
    Q_PROPERTY(bool underline READ underline WRITE setUnderline NOTIFY styleChanged)
    Q_PROPERTY(bool strikeout READ strikeout WRITE setStrikeout NOTIFY styleChanged)

    /// "#RRGGBB" (the alpha is exposed separately as an opacity 0-255).
    Q_PROPERTY(QString primaryColor READ primaryColor WRITE setPrimaryColor NOTIFY styleChanged)
    Q_PROPERTY(QString secondaryColor READ secondaryColor WRITE setSecondaryColor NOTIFY styleChanged)
    Q_PROPERTY(QString outlineColor READ outlineColor WRITE setOutlineColor NOTIFY styleChanged)
    Q_PROPERTY(QString shadowColor READ shadowColor WRITE setShadowColor NOTIFY styleChanged)
    /// Opacity 0-255 (255 = fully opaque); ASS stores the inverted value.
    Q_PROPERTY(int primaryAlpha READ primaryAlpha WRITE setPrimaryAlpha NOTIFY styleChanged)
    Q_PROPERTY(int secondaryAlpha READ secondaryAlpha WRITE setSecondaryAlpha NOTIFY styleChanged)
    Q_PROPERTY(int outlineAlpha READ outlineAlpha WRITE setOutlineAlpha NOTIFY styleChanged)
    Q_PROPERTY(int shadowAlpha READ shadowAlpha WRITE setShadowAlpha NOTIFY styleChanged)

    /// \an-style alignment, 1-9 (numpad layout).
    Q_PROPERTY(int alignment READ alignment WRITE setAlignment NOTIFY styleChanged)
    Q_PROPERTY(double outlineWidth READ outlineWidth WRITE setOutlineWidth NOTIFY styleChanged)
    Q_PROPERTY(double shadowDepth READ shadowDepth WRITE setShadowDepth NOTIFY styleChanged)
    /// 1 = outline + drop shadow, 3 = opaque box.
    Q_PROPERTY(int borderStyle READ borderStyle WRITE setBorderStyle NOTIFY styleChanged)
    Q_PROPERTY(int marginL READ marginL WRITE setMarginL NOTIFY styleChanged)
    Q_PROPERTY(int marginR READ marginR WRITE setMarginR NOTIFY styleChanged)
    Q_PROPERTY(int marginV READ marginV WRITE setMarginV NOTIFY styleChanged)
    Q_PROPERTY(double scaleX READ scaleX WRITE setScaleX NOTIFY styleChanged)
    Q_PROPERTY(double scaleY READ scaleY WRITE setScaleY NOTIFY styleChanged)
    Q_PROPERTY(double spacing READ spacing WRITE setSpacing NOTIFY styleChanged)
    Q_PROPERTY(double angle READ angle WRITE setAngle NOTIFY styleChanged)
    Q_PROPERTY(int encoding READ encoding WRITE setEncoding NOTIFY styleChanged)
    Q_PROPERTY(QVariantList encodingOptions READ encodingOptions CONSTANT)

public:
    StylesViewModel(AssFile *file, UndoManager *undoManager, QObject *parent = nullptr);

    ~StylesViewModel() override;

    QStringList catalogs() const { return catalogs_; }
    QString catalog() const { return catalog_; }
    QStringList storageNames() const;
    bool editing() const { return bool(draft_); }
    QStringList importNames() const;
    QString conflictName() const { return conflict_name_; }
    static void loadDefaultCatalog(AssFile &file, const QString &name);

    Q_INVOKABLE bool openCatalogs();
    Q_INVOKABLE bool selectCatalog(const QString &name);
    Q_INVOKABLE bool createCatalog(const QString &name);
    Q_INVOKABLE bool deleteCatalog();
    Q_INVOKABLE bool beginEdit(bool storage, int index, bool copy = false);
    Q_INVOKABLE bool applyEdit();
    Q_INVOKABLE void cancelEdit();
    Q_INVOKABLE bool deleteStyles(bool storage, const QVariantList &rows);
    Q_INVOKABLE bool sortStyles(bool storage);
    Q_INVOKABLE bool copyStyles(bool fromStorage, const QVariantList &rows);
    Q_INVOKABLE bool prepareImport(const QUrl &url);
    Q_INVOKABLE bool importStyles(const QVariantList &rows);
    Q_INVOKABLE bool resolveConflict(bool overwrite);
    Q_INVOKABLE void cancelTransfer();

    QStringList styleNames() const;
    int currentIndex() const;
    void setCurrentIndex(int index);
    QString lastError() const;

    QString name() const;
    void setName(const QString &value);
    QString fontName() const;
    void setFontName(const QString &value);
    double fontSize() const;
    void setFontSize(double value);
    bool bold() const;
    void setBold(bool value);
    bool italic() const;
    void setItalic(bool value);
    bool underline() const;
    void setUnderline(bool value);
    bool strikeout() const;
    void setStrikeout(bool value);

    QString primaryColor() const;
    void setPrimaryColor(const QString &value);
    QString secondaryColor() const;
    void setSecondaryColor(const QString &value);
    QString outlineColor() const;
    void setOutlineColor(const QString &value);
    QString shadowColor() const;
    void setShadowColor(const QString &value);

    /// Set one of the four colours (0 primary, 1 secondary, 2 outline,
    /// 3 shadow) together with its opacity in a single commit, so choosing a
    /// colour in ColorPickerDialog is one undo step, not two.
    Q_INVOKABLE void setStyleColor(int which, const QString &hex, int opacity);
    int primaryAlpha() const;
    void setPrimaryAlpha(int value);
    int secondaryAlpha() const;
    void setSecondaryAlpha(int value);
    int outlineAlpha() const;
    void setOutlineAlpha(int value);
    int shadowAlpha() const;
    void setShadowAlpha(int value);

    int alignment() const;
    void setAlignment(int value);
    double outlineWidth() const;
    void setOutlineWidth(double value);
    double shadowDepth() const;
    void setShadowDepth(double value);
    int borderStyle() const;
    void setBorderStyle(int value);
    int marginL() const;
    void setMarginL(int value);
    int marginR() const;
    void setMarginR(int value);
    int marginV() const;
    void setMarginV(int value);
    double scaleX() const;
    void setScaleX(double value);
    double scaleY() const;
    void setScaleY(double value);
    double spacing() const;
    void setSpacing(double value);
    double angle() const;
    void setAngle(double value);
    int encoding() const;
    void setEncoding(int value);
    QVariantList encodingOptions() const;

    Q_INVOKABLE void clearError();

    /// A new document was created/opened: rebuild the style index and form.
    void handleDocumentReload();

signals:
    void styleNamesChanged();
    void currentIndexChanged();
    void styleChanged();
    void lastErrorChanged();
    /// The selected style changed from the outside (selection, undo, new file):
    /// the form should refill its fields, overwriting even focused ones.
    void reloadForm();
    void catalogChanged();
    void storageChanged();
    void editStateChanged();
    void importChanged();
    void conflictChanged();

private:
    using StyleCopies = std::vector<std::unique_ptr<AssStyle>>;
    AssStyle *current() const;
    AssStyle *styleAt(bool storage, int index) const;
    AssStyle *findStyle(bool storage, const QString &name) const;
    QString uniqueName(bool storage, const QString &base) const;
    bool saveStorage(const std::function<void(AssStyleStorage &)> &edit);
    bool startTransfer(bool toStorage, StyleCopies styles, const QString &description);
    bool advanceTransfer();
    void resetEditing();
    AssStyle *styleAt(int index) const;
    /// Rebuild the style index from the file. `force_reload` also tells QML to
    /// refill the form even when the structure did not change (undo).
    void refreshStyles(bool force_reload);
    /// Serialize the style (AssStyle caches its ASS line) and commit it.
    void finishChange(const QString &description);
    void commitStyles(const QString &description, int extra_type = 0);
    void resetCoalescing();
    bool nameTaken(const QString &name, const AssStyle *except) const;
    void renameLineReferences(const std::string &old_name, const std::string &new_name);
    void setError(const QString &message);
    void onFileCommitted(int type, const AssDialogue *single_line);
    void onRestored();

    AssFile *file_;
    UndoManager *undo_manager_;
    std::vector<AssStyle *> styles_;
    QStringList style_names_;
    int current_index_ = 0;
    QStringList catalogs_;
    QString catalog_;
    std::unique_ptr<AssStyleStorage> storage_;
    std::unique_ptr<AssStyle> draft_;
    AssStyle *draft_source_ = nullptr;
    bool draft_storage_ = false;
    StyleCopies imported_;
    StyleCopies transfer_;
    StyleCopies accepted_;
    size_t transfer_index_ = 0;
    bool transfer_to_storage_ = false;
    QString transfer_description_;
    QString conflict_name_;
    QString last_error_;
    /// Coalesces rapid edits of the same style into one undo step.
    QTimer coalesce_timer_;
    int commit_id_ = -1;
    bool committing_form_edit_ = false;
    agi::signal::Connection commit_connection_;
};
