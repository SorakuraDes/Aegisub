import QtQuick
import QtQuick.Controls.Material
import QtQuick.Layouts

ColumnLayout {
    id: root
    required property string assistantContext
    required property var commands
    spacing: 3

    Label { text: i18n.t("Keys"); font.bold: true }
    Repeater {
        model: root.commands
        RowLayout {
            required property var modelData
            Layout.fillWidth: true
            Label { text: i18n.t(modelData[0]); Layout.fillWidth: true }
            Label {
                color: themeVM.onSurfaceVariant
                text: {
                    hotkeyVM.revision
                    return hotkeyVM.menuShortcut(modelData[1], root.assistantContext)
                }
            }
        }
    }
}
