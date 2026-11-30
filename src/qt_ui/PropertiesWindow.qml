import QtQuick
import QtQuick.Controls.Material
import QtQuick.Layouts

// Script Properties (File -> Properties...), a full replacement for the
// original 3-field stub. The form mirrors src/dialog_properties.cpp:
//   * the eight Script Info text fields,
//   * script/layout resolution (with From Video),
//   * YCbCr Matrix, WrapStyle and ScaledBorderAndShadow.
// Every control is loaded explicitly (see docs/qt6-frontend.md #26) and OK is a
// single batched PropertiesViewModel::applyScriptInfo(), so the entire dialog
// is one COMMIT_SCRIPTINFO / one Ctrl+Z step. Close without OK discards.
Window {
    id: propertiesWindow
    objectName: "propertiesWindow"
    width: 660
    height: 700
    minimumWidth: 560
    minimumHeight: 540
    title: i18n.t("Script Properties")
    color: themeVM.surface

    Material.theme: themeVM.darkMode ? Material.Dark : Material.Light
    Material.accent: themeVM.primary
    Material.background: themeVM.surfaceContainer
    Material.foreground: themeVM.onSurface

    readonly property int fieldHeight: themeVM.controlHeight
    property bool loadingFields: false
    property bool applying: false
    property var matrixModel: []

    function loadFields() {
        loadingFields = true
        const values = propertiesVM.scriptInfo
        titleField.text = values["Title"] || ""
        originalScriptField.text = values["Original Script"] || ""
        originalTranslationField.text = values["Original Translation"] || ""
        originalEditingField.text = values["Original Editing"] || ""
        originalTimingField.text = values["Original Timing"] || ""
        synchPointField.text = values["Synch Point"] || ""
        updatedByField.text = values["Script Updated By"] || ""
        updateDetailsField.text = values["Update Details"] || ""

        resXField.text = values["PlayResX"] || ""
        resYField.text = values["PlayResY"] || ""
        layoutXField.text = values["LayoutResX"] || ""
        layoutYField.text = values["LayoutResY"] || ""

        const wrap = parseInt(values["WrapStyle"])
        wrapCombo.currentIndex = isNaN(wrap) ? 0 : Math.max(0, Math.min(3, wrap))
        const scaled = (values["ScaledBorderAndShadow"] || "").toLowerCase()
        scaleBorder.checked = scaled === "yes"

        const currentMatrix = values["YCbCr Matrix"] || ""
        const options = propertiesVM.ycbcrMatrixOptions.slice()
        if (currentMatrix.length > 0 && options.indexOf(currentMatrix) < 0)
            options.push(currentMatrix)
        matrixModel = options
        matrixCombo.currentIndex = currentMatrix.length > 0 ? options.indexOf(currentMatrix) : 0
        if (matrixCombo.currentIndex < 0)
            matrixCombo.currentIndex = 0
        loadingFields = false
    }

    function currentValues() {
        return {
            "Title": titleField.text,
            "Original Script": originalScriptField.text,
            "Original Translation": originalTranslationField.text,
            "Original Editing": originalEditingField.text,
            "Original Timing": originalTimingField.text,
            "Synch Point": synchPointField.text,
            "Script Updated By": updatedByField.text,
            "Update Details": updateDetailsField.text,
            "PlayResX": resXField.text,
            "PlayResY": resYField.text,
            "LayoutResX": layoutXField.text,
            "LayoutResY": layoutYField.text,
            "WrapStyle": String(wrapCombo.currentIndex),
            "ScaledBorderAndShadow": scaleBorder.checked ? "yes" : "no",
            "YCbCr Matrix": matrixCombo.currentText
        }
    }

    function applyAndClose() {
        applying = true
        propertiesVM.applyScriptInfo(currentValues())
        applying = false
        close()
    }

    function fillFromVideo(layout) {
        const resolution = propertiesVM.videoResolution()
        if (resolution.length !== 2)
            return
        if (layout) {
            layoutXField.text = String(resolution[0])
            layoutYField.text = String(resolution[1])
        } else {
            resXField.text = String(resolution[0])
            resYField.text = String(resolution[1])
        }
    }

    Component.onCompleted: loadFields()
    onVisibleChanged: if (visible) loadFields()

    Connections {
        target: propertiesVM
        function onScriptInfoChanged() {
            if (propertiesWindow.visible && !propertiesWindow.applying)
                propertiesWindow.loadFields()
        }
    }

    Shortcut {
        sequence: StandardKey.Cancel
        context: Qt.WindowShortcut
        enabled: propertiesWindow.visible
        onActivated: propertiesWindow.close()
    }

    component SectionLabel: Label {
        font.pixelSize: 12
        font.bold: true
        color: themeVM.primary
    }

    component FieldLabel: Label {
        Layout.preferredWidth: 128
        Layout.alignment: Qt.AlignVCenter
        font.pixelSize: 12
        color: themeVM.onSurfaceVariant
        wrapMode: Text.Wrap
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 10
        spacing: 6

        ScrollView {
            id: scroll
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 140
            Layout.preferredHeight: 480
            contentWidth: availableWidth
            clip: true

            ColumnLayout {
                width: scroll.availableWidth
                spacing: 8

                SectionLabel { text: i18n.t("Script") }

                GridLayout {
                    Layout.fillWidth: true
                    columns: 2
                    columnSpacing: 10
                    rowSpacing: 4

                    FieldLabel { text: i18n.t("Title") }
                    TextField {
                        id: titleField
                        objectName: "propertyTitle"
                        Layout.fillWidth: true
                        implicitHeight: propertiesWindow.fieldHeight
                        selectByMouse: true
                        font.pixelSize: 12
                        onTextEdited: propertiesWindow.applying = false
                    }
                    FieldLabel { text: i18n.t("Original script") }
                    TextField {
                        id: originalScriptField
                        objectName: "propertyOriginalScript"
                        Layout.fillWidth: true
                        implicitHeight: propertiesWindow.fieldHeight
                        selectByMouse: true
                        font.pixelSize: 12
                        onTextEdited: propertiesWindow.applying = false
                    }
                    FieldLabel { text: i18n.t("Translation") }
                    TextField {
                        id: originalTranslationField
                        objectName: "propertyOriginalTranslation"
                        Layout.fillWidth: true
                        implicitHeight: propertiesWindow.fieldHeight
                        selectByMouse: true
                        font.pixelSize: 12
                        onTextEdited: propertiesWindow.applying = false
                    }
                    FieldLabel { text: i18n.t("Editing") }
                    TextField {
                        id: originalEditingField
                        objectName: "propertyOriginalEditing"
                        Layout.fillWidth: true
                        implicitHeight: propertiesWindow.fieldHeight
                        selectByMouse: true
                        font.pixelSize: 12
                        onTextEdited: propertiesWindow.applying = false
                    }
                    FieldLabel { text: i18n.t("Timing") }
                    TextField {
                        id: originalTimingField
                        objectName: "propertyOriginalTiming"
                        Layout.fillWidth: true
                        implicitHeight: propertiesWindow.fieldHeight
                        selectByMouse: true
                        font.pixelSize: 12
                        onTextEdited: propertiesWindow.applying = false
                    }
                    FieldLabel { text: i18n.t("Synch point") }
                    TextField {
                        id: synchPointField
                        objectName: "propertySynchPoint"
                        Layout.fillWidth: true
                        implicitHeight: propertiesWindow.fieldHeight
                        selectByMouse: true
                        font.pixelSize: 12
                        onTextEdited: propertiesWindow.applying = false
                    }
                    FieldLabel { text: i18n.t("Updated by") }
                    TextField {
                        id: updatedByField
                        objectName: "propertyUpdatedBy"
                        Layout.fillWidth: true
                        implicitHeight: propertiesWindow.fieldHeight
                        selectByMouse: true
                        font.pixelSize: 12
                        onTextEdited: propertiesWindow.applying = false
                    }
                    FieldLabel { text: i18n.t("Update details") }
                    TextField {
                        id: updateDetailsField
                        objectName: "propertyUpdateDetails"
                        Layout.fillWidth: true
                        implicitHeight: propertiesWindow.fieldHeight
                        selectByMouse: true
                        font.pixelSize: 12
                        onTextEdited: propertiesWindow.applying = false
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 1
                    color: themeVM.outlineVariant
                }

                SectionLabel { text: i18n.t("Resolution") }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8

                    FieldLabel { text: i18n.t("Script") }
                    TextField {
                        id: resXField
                        objectName: "propertyPlayResX"
                        Layout.fillWidth: true
                        implicitHeight: propertiesWindow.fieldHeight
                        selectByMouse: true
                        inputMethodHints: Qt.ImhDigitsOnly
                        validator: IntValidator { bottom: 0; top: 100000 }
                        onTextEdited: propertiesWindow.applying = false
                    }
                    Label { text: "x"; color: themeVM.onSurfaceVariant }
                    TextField {
                        id: resYField
                        objectName: "propertyPlayResY"
                        Layout.fillWidth: true
                        implicitHeight: propertiesWindow.fieldHeight
                        selectByMouse: true
                        inputMethodHints: Qt.ImhDigitsOnly
                        validator: IntValidator { bottom: 0; top: 100000 }
                        onTextEdited: propertiesWindow.applying = false
                    }
                    ToolDialogButton {
                        objectName: "propertiesFromVideoButton"
                        text: i18n.t("From Video")
                        enabled: propertiesVM.hasVideo
                        onClicked: propertiesWindow.fillFromVideo(false)
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8

                    FieldLabel { text: i18n.t("Layout") }
                    TextField {
                        id: layoutXField
                        objectName: "propertyLayoutResX"
                        Layout.fillWidth: true
                        implicitHeight: propertiesWindow.fieldHeight
                        selectByMouse: true
                        inputMethodHints: Qt.ImhDigitsOnly
                        validator: IntValidator { bottom: 0; top: 100000 }
                        onTextEdited: propertiesWindow.applying = false
                    }
                    Label { text: "x"; color: themeVM.onSurfaceVariant }
                    TextField {
                        id: layoutYField
                        objectName: "propertyLayoutResY"
                        Layout.fillWidth: true
                        implicitHeight: propertiesWindow.fieldHeight
                        selectByMouse: true
                        inputMethodHints: Qt.ImhDigitsOnly
                        validator: IntValidator { bottom: 0; top: 100000 }
                        onTextEdited: propertiesWindow.applying = false
                    }
                    ToolDialogButton {
                        objectName: "propertiesLayoutFromVideoButton"
                        text: i18n.t("From Video")
                        enabled: propertiesVM.hasVideo
                        onClicked: propertiesWindow.fillFromVideo(true)
                    }
                }

                Label {
                    Layout.fillWidth: true
                    visible: propertiesVM.hasVideo
                    text: i18n.t("Video display size") + ": " + propertiesVM.videoResolutionText
                    font.pixelSize: 11
                    color: themeVM.onSurfaceVariant
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8

                    FieldLabel { text: "YCbCr Matrix" }
                    ComboBox {
                        id: matrixCombo
                        objectName: "propertyYCbCrMatrix"
                        Layout.fillWidth: true
                        implicitHeight: propertiesWindow.fieldHeight
                        model: propertiesWindow.matrixModel
                        font.pixelSize: 12
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 1
                    color: themeVM.outlineVariant
                }

                SectionLabel { text: i18n.t("Options") }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8

                    FieldLabel { text: i18n.t("Wrap Style") }
                    ComboBox {
                        id: wrapCombo
                        objectName: "propertyWrapStyle"
                        Layout.fillWidth: true
                        implicitHeight: propertiesWindow.fieldHeight
                        font.pixelSize: 12
                        model: [
                            "0: " + i18n.t("Smart wrapping, top line is wider"),
                            "1: " + i18n.t("End-of-line word wrapping, only \\N breaks"),
                            "2: " + i18n.t("No word wrapping, both \\n and \\N break"),
                            "3: " + i18n.t("Smart wrapping, bottom line is wider")
                        ]
                    }
                }

                CheckBox {
                    id: scaleBorder
                    objectName: "propertyScaleBorder"
                    text: i18n.t("Scale Border and Shadow")
                    font.pixelSize: 12
                    onToggled: propertiesWindow.applying = false
                }

                Label {
                    Layout.fillWidth: true
                    text: i18n.t("Scale border and shadow together with script/render resolution.")
                    font.pixelSize: 11
                    wrapMode: Text.Wrap
                    color: themeVM.onSurfaceVariant
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: themeVM.outlineVariant
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            ToolDialogButton {
                id: dumpButton
                text: i18n.t("Dump ASS")
                onClicked: propertiesVM.dumpAss()
            }

            Item { Layout.fillWidth: true }

            ToolDialogButton {
                objectName: "propertiesOkButton"
                text: i18n.t("OK")
                primary: true
                onClicked: propertiesWindow.applyAndClose()
            }
            ToolDialogButton {
                objectName: "propertiesCancelButton"
                text: i18n.t("Cancel")
                onClicked: propertiesWindow.close()
            }
        }
    }
}
