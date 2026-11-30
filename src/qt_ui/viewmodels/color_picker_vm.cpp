// agi::signal (pulled in by options.h) has members named `slots`, so the agi
// headers must precede every Qt header. See docs/qt6-frontend.md #2.
#include "../../options.h"

#include "color_picker_vm.h"

#include "../aegisub_core.h"

#include <QColor>

#include <libaegisub/color.h>

#include <algorithm>
#include <vector>

namespace {

constexpr int kRecentLimit = 32;
constexpr const char *kRecentOption = "Tool/Colour Picker/Recent Colours";

QString hexFromColor(const agi::Color &color) {
    return QStringLiteral("#%1%2%3")
        .arg(int(color.r), 2, 16, QChar('0'))
        .arg(int(color.g), 2, 16, QChar('0'))
        .arg(int(color.b), 2, 16, QChar('0'))
        .toUpper();
}

} // namespace

ColorPickerViewModel::ColorPickerViewModel(QObject *parent) : QObject(parent) {
    if (config::opt)
        loadRecent();
}

void ColorPickerViewModel::loadRecent() {
    recent_.clear();
    if (!config::opt)
        return;
    try {
        for (const auto &color : OPT_GET(kRecentOption)->GetListColor()) {
            const QString hex = hexFromColor(color);
            if (!recent_.contains(hex, Qt::CaseInsensitive))
                recent_.append(hex);
        }
    } catch (...) {
        // A malformed user option must not stop the picker from opening.
        recent_.clear();
    }
    recent_ = recent_.mid(0, kRecentLimit);
}

void ColorPickerViewModel::saveRecent() {
    if (!config::opt)
        return;
    std::vector<agi::Color> colors;
    colors.reserve(size_t(recent_.size()));
    for (const auto &hex : recent_) {
        const QColor color(hex);
        if (!color.isValid())
            continue;
        colors.emplace_back(static_cast<unsigned char>(color.red()),
                            static_cast<unsigned char>(color.green()),
                            static_cast<unsigned char>(color.blue()));
    }
    OPT_SET(kRecentOption)->SetListColor(std::move(colors));
    aegisub_qt::FlushOptions();
}

void ColorPickerViewModel::recordColor(const QString &hex) {
    const QString normalized = normalizeHex(hex);
    if (normalized.isEmpty())
        return;
    recent_.removeAll(normalized);
    // removeAll is case-sensitive; drop any differently-cased duplicate too.
    for (int i = int(recent_.size()) - 1; i >= 0; --i) {
        if (recent_.at(i).compare(normalized, Qt::CaseInsensitive) == 0)
            recent_.removeAt(i);
    }
    recent_.prepend(normalized);
    while (recent_.size() > kRecentLimit)
        recent_.removeLast();
    saveRecent();
    emit recentColorsChanged();
}

void ColorPickerViewModel::clearRecentColors() {
    if (recent_.isEmpty())
        return;
    recent_.clear();
    saveRecent();
    emit recentColorsChanged();
}

QString ColorPickerViewModel::normalizeHex(const QString &hex) const {
    QString text = hex.trimmed();
    if (text.isEmpty())
        return {};
    if (!text.startsWith(QLatin1Char('#')))
        text.prepend(QLatin1Char('#'));
    // Accept #RGB as a convenience (expanded to #RRGGBB).
    if (text.size() == 4) {
        text = QStringLiteral("#%1%1%2%2%3%3")
                   .arg(text.at(1))
                   .arg(text.at(2))
                   .arg(text.at(3));
    }
    if (text.size() != 7)
        return {};
    const QColor color(text);
    if (!color.isValid())
        return {};
    return color.name(QColor::HexRgb).toUpper();
}

bool ColorPickerViewModel::isValidHex(const QString &hex) const {
    return !normalizeHex(hex).isEmpty();
}

QString ColorPickerViewModel::hexForRgb(int red, int green, int blue) const {
    return QColor(std::clamp(red, 0, 255), std::clamp(green, 0, 255),
                  std::clamp(blue, 0, 255))
        .name(QColor::HexRgb)
        .toUpper();
}

QVariantMap ColorPickerViewModel::rgbComponents(const QString &hex) const {
    QVariantMap result;
    const QString normalized = normalizeHex(hex);
    if (normalized.isEmpty())
        return result;
    const QColor color(normalized);
    result.insert(QStringLiteral("red"), color.red());
    result.insert(QStringLiteral("green"), color.green());
    result.insert(QStringLiteral("blue"), color.blue());
    return result;
}

QVariantMap ColorPickerViewModel::rgbToHsv(int red, int green, int blue) const {
    const QColor color(std::clamp(red, 0, 255), std::clamp(green, 0, 255),
                       std::clamp(blue, 0, 255));
    int hue = 0;
    int saturation = 0;
    int value = 0;
    color.getHsv(&hue, &saturation, &value);
    QVariantMap result;
    result.insert(QStringLiteral("hue"), std::max(0, hue));
    result.insert(QStringLiteral("saturation"), saturation);
    result.insert(QStringLiteral("value"), value);
    return result;
}

QString ColorPickerViewModel::hsvToHex(int hue, int saturation, int value) const {
    // Qt uses -1 for an achromatic hue; clamp it to 0 so the hex stays stable.
    const QColor color = QColor::fromHsv(std::clamp(hue, 0, 359), std::clamp(saturation, 0, 255),
                                         std::clamp(value, 0, 255));
    return color.name(QColor::HexRgb).toUpper();
}
