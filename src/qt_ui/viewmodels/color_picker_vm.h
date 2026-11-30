#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantMap>

/// View model for the shared ColorPickerDialog.
///
/// Keeps the recently-used colours (the original Tool/Colour Picker/Recent
/// Colours option, an 8x4 grid = 32 entries) and provides the RGB/HSV/hex
/// conversions so the pure-QML picker and the tests do not duplicate colour
/// math. The dialog itself is entirely QML; this class only owns persistence
/// and the conversions.
class ColorPickerViewModel final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QStringList recentColors READ recentColors NOTIFY recentColorsChanged)

public:
    explicit ColorPickerViewModel(QObject *parent = nullptr);

    QStringList recentColors() const { return recent_; }
    Q_INVOKABLE void recordColor(const QString &hex);
    Q_INVOKABLE void clearRecentColors();

    /// Returns "#RRGGBB" (uppercase) or an empty string for invalid input.
    Q_INVOKABLE QString normalizeHex(const QString &hex) const;
    Q_INVOKABLE bool isValidHex(const QString &hex) const;
    Q_INVOKABLE QString hexForRgb(int red, int green, int blue) const;
    /// {red,green,blue} for a hex string; empty on invalid input.
    Q_INVOKABLE QVariantMap rgbComponents(const QString &hex) const;
    /// {hue (0-359), saturation (0-255), value (0-255)}.
    Q_INVOKABLE QVariantMap rgbToHsv(int red, int green, int blue) const;
    Q_INVOKABLE QString hsvToHex(int hue, int saturation, int value) const;

signals:
    void recentColorsChanged();

private:
    void loadRecent();
    void saveRecent();

    QStringList recent_;
};
