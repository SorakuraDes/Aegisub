import QtQuick
import QtQuick.Controls.Material
import QtQuick.Layouts

Window {
    id: root
    objectName: "translationAssistantDialog"
    readonly property string assistantHotkeyContext: "Translation Assistant"
    title: i18n.t("Translation Assistant")
    modality: Qt.WindowModal
    width: 650
    height: 490
    minimumWidth: 510
    minimumHeight: 420
    color: themeVM.surface
    Material.theme: themeVM.darkMode ? Material.Dark : Material.Light
    Material.accent: themeVM.primary
    Material.foreground: themeVM.onSurface

    onVisibleChanged: if (visible) {
        preview.checked = true
        input.forceActiveFocus()
    }
    onClosing: translationAssistantVM.close()
    Shortcut { sequence: StandardKey.Cancel; onActivated: root.close() }

    Connections {
        target: translationAssistantVM
        function onDisplayChanged() {
            original.text = translationAssistantVM.originalHtml(String(themeVM.primary))
            input.clear()
            input.forceActiveFocus()
        }
        function onInsertRequested(text) {
            input.insert(input.cursorPosition, text)
            translationAssistantVM.draft = input.text
        }
    }
    Connections {
        target: themeVM
        function onThemeChanged() {
            original.text = translationAssistantVM.originalHtml(String(themeVM.primary))
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 16
        spacing: 8

        Label { text: i18n.t("Original"); font.bold: true }
        Label {
            text: i18n.t("Current line: %d/%d").replace("%d", translationAssistantVM.lineNumber)
                                               .replace("%d", translationAssistantVM.lineCount)
            color: themeVM.onSurfaceVariant
        }
        ScrollView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            TextArea {
                id: original
                objectName: "translationAssistantOriginal"
                textFormat: TextEdit.RichText
                readOnly: true
                selectByMouse: true
                wrapMode: TextEdit.Wrap
            }
        }
        Label { text: i18n.t("Translation"); font.bold: true }
        ScrollView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            TextArea {
                id: input
                objectName: "translationAssistantInput"
                Accessible.name: i18n.t("Translation")
                focus: true
                textFormat: TextEdit.PlainText
                selectByMouse: true
                wrapMode: TextEdit.Wrap
                onTextChanged: translationAssistantVM.draft = text
            }
        }
        RowLayout {
            Layout.fillWidth: true
            AssistantKeys {
                Layout.fillWidth: true
                assistantContext: root.assistantHotkeyContext
                commands: [
                    ["Accept changes", "tool/translation_assistant/commit"],
                    ["Preview changes", "tool/translation_assistant/preview"],
                    ["Previous line", "tool/translation_assistant/prev"],
                    ["Next line", "tool/translation_assistant/next"],
                    ["Insert original", "tool/translation_assistant/insert_original"],
                    ["Play video", "video/play/line"],
                    ["Play audio", "audio/play/selection"],
                    ["Delete line", "edit/line/delete"]
                ]
            }
            ColumnLayout {
                CheckBox {
                    id: preview
                    text: i18n.t("Enable preview")
                    checked: true
                    onToggled: translationAssistantVM.seek = checked
                }
                ToolDialogButton {
                    text: i18n.t("Play Audio")
                    enabled: audioVM.hasAudio
                    onClicked: { hotkeyVM.dispatch("audio/play/selection"); input.forceActiveFocus() }
                }
                ToolDialogButton {
                    text: i18n.t("Play Video")
                    enabled: videoVM.hasVideo
                    onClicked: { hotkeyVM.dispatch("video/play/line"); input.forceActiveFocus() }
                }
            }
        }
        ToolDialogButton {
            Layout.alignment: Qt.AlignRight
            text: i18n.t("Cancel")
            onClicked: root.close()
        }
    }
}
