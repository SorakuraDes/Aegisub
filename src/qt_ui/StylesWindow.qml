import QtQuick
import QtQuick.Controls.Material
import QtQuick.Layouts

// Non-modal styles manager: a compact list/form editor for [V4+ Styles].
Window {
    id: stylesWindow
    objectName: "automationStylesWindow"
    width: 800
    height: 560
    minimumWidth: 720
    minimumHeight: 500
    title: i18n.t("Styles Manager")
    color: themeVM.surface

    Material.theme: themeVM.darkMode ? Material.Dark : Material.Light
    Material.accent: themeVM.primary
    Material.background: themeVM.surfaceContainer
    Material.foreground: themeVM.onSurface

    readonly property int fieldHeight: themeVM.controlHeight
    readonly property var alignmentNames: [
        i18n.t("Top left"), i18n.t("Top center"), i18n.t("Top right"),
        i18n.t("Middle left"), i18n.t("Middle center"), i18n.t("Middle right"),
        i18n.t("Bottom left"), i18n.t("Bottom center"), i18n.t("Bottom right")
    ]

    // True while loadStyleForm() is assigning fields. Without it the controls'
    // initial values (SpinBox starts at `from`) fire their change handlers and
    // overwrite the style before the form is ever populated.
    property bool loadingForm: true

    function safeColor(value) {
        return /^#[0-9a-fA-F]{6}$/.test(value) ? value : "#000000"
    }

    // 0 primary, 1 secondary, 2 outline, 3 shadow. The picker returns the
    // colour and opacity together and StylesViewModel applies both in one
    // commit, so choosing a colour is a single undo step.
    function pickStyleColor(which) {
        let hex = "#FFFFFF"
        let alpha = 255
        if (which === 0) {
            hex = stylesVM.primaryColor
            alpha = stylesVM.primaryAlpha
        } else if (which === 1) {
            hex = stylesVM.secondaryColor
            alpha = stylesVM.secondaryAlpha
        } else if (which === 2) {
            hex = stylesVM.outlineColor
            alpha = stylesVM.outlineAlpha
        } else {
            hex = stylesVM.shadowColor
            alpha = stylesVM.shadowAlpha
        }
        styleColorPicker.openForColor(hex, 1, alpha, function(chosenHex, chosenAlpha) {
            stylesVM.setStyleColor(which, chosenHex, chosenAlpha)
            stylesWindow.loadStyleForm()
        })
    }

    ColorPickerDialog {
        id: styleColorPicker
    }

    function loadStyleForm() {
        if (stylesVM.currentIndex < 0)
            return

        loadingForm = true
        nameField.text = stylesVM.name
        fontField.text = stylesVM.fontName
        fontSizeSpin.value = Math.round(stylesVM.fontSize)
        boldCheck.checked = stylesVM.bold
        italicCheck.checked = stylesVM.italic
        underlineCheck.checked = stylesVM.underline
        strikeoutCheck.checked = stylesVM.strikeout

        primaryHex.text = stylesVM.primaryColor
        primaryAlphaSpin.value = stylesVM.primaryAlpha
        secondaryHex.text = stylesVM.secondaryColor
        secondaryAlphaSpin.value = stylesVM.secondaryAlpha
        outlineHex.text = stylesVM.outlineColor
        outlineAlphaSpin.value = stylesVM.outlineAlpha
        shadowHex.text = stylesVM.shadowColor
        shadowAlphaSpin.value = stylesVM.shadowAlpha

        borderCombo.currentIndex = stylesVM.borderStyle === 3 ? 1 : 0
        outlineSpin.value = Math.round(stylesVM.outlineWidth)
        shadowSpin.value = Math.round(stylesVM.shadowDepth)
        marginLSpin.value = stylesVM.marginL
        marginRSpin.value = stylesVM.marginR
        marginVSpin.value = stylesVM.marginV
        loadingForm = false
    }

    Shortcut {
        sequence: StandardKey.Cancel
        context: Qt.WindowShortcut
        onActivated: stylesWindow.close()
    }

    RowLayout {
        anchors.fill: parent
        anchors.margins: 12
        spacing: 12

        // ---- Left: style list -------------------------------------------------
        ColumnLayout {
            Layout.preferredWidth: 176
            Layout.fillHeight: true
            spacing: 6

            Label {
                text: i18n.t("Styles")
                font.pixelSize: 11
                color: themeVM.onSurfaceVariant
            }

            ListView {
                id: styleList
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                model: stylesVM.styleNames
                currentIndex: stylesVM.currentIndex
                boundsBehavior: Flickable.StopAtBounds

                delegate: Rectangle {
                    width: styleList.width
                    height: 28
                    color: index === stylesVM.currentIndex
                           ? themeVM.primaryContainer
                           : (index % 2 === 0 ? themeVM.surfaceContainerLow : themeVM.rowAlt)

                    Label {
                        anchors.fill: parent
                        anchors.leftMargin: 8
                        text: modelData
                        font.pixelSize: 12
                        color: index === stylesVM.currentIndex ? themeVM.onPrimaryContainer : themeVM.onSurface
                        verticalAlignment: Text.AlignVCenter
                        elide: Text.ElideRight
                    }

                    MouseArea {
                        anchors.fill: parent
                        onClicked: stylesVM.currentIndex = index
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 6

                CompactIconButton {
                    text: i18n.t("New style")
                    icon.source: "qrc:/icons/add.svg"
                    onClicked: stylesVM.newStyle()
                }
                CompactIconButton {
                    text: i18n.t("Copy style")
                    icon.source: "qrc:/icons/content_copy.svg"
                    enabled: stylesVM.currentIndex >= 0
                    onClicked: stylesVM.copyStyle(stylesVM.currentIndex)
                }
                CompactIconButton {
                    text: i18n.t("Delete style")
                    icon.source: "qrc:/icons/delete.svg"
                    enabled: stylesVM.currentIndex >= 0
                    onClicked: stylesVM.deleteStyle(stylesVM.currentIndex)
                }
            }

            Label {
                Layout.fillWidth: true
                text: stylesVM.lastError
                font.pixelSize: 11
                color: themeVM.danger
                wrapMode: Text.WordWrap
                visible: text.length > 0
            }
        }

        // ---- Right: form + preview --------------------------------------------
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 8

            ScrollView {
                id: formScroll
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

                ColumnLayout {
                    width: formScroll.availableWidth
                    spacing: 6
                    enabled: stylesVM.currentIndex >= 0

                    // Name + font -------------------------------------------------
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 6

                        Label { text: i18n.t("Name"); Layout.preferredWidth: 74; font.pixelSize: 11; color: themeVM.onSurfaceVariant }
                        TextField {
                            id: nameField
                            Layout.fillWidth: true
                            implicitHeight: stylesWindow.fieldHeight
                            font.pixelSize: 12
                            onEditingFinished: stylesVM.name = text
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 6

                        Label { text: i18n.t("Font"); Layout.preferredWidth: 74; font.pixelSize: 11; color: themeVM.onSurfaceVariant }
                        TextField {
                            id: fontField
                            objectName: "stylesFontField"
                            Layout.fillWidth: true
                            implicitHeight: stylesWindow.fieldHeight
                            font.pixelSize: 12
                            onEditingFinished: stylesVM.fontName = text
                        }
                        Label { text: i18n.t("Size"); font.pixelSize: 11; color: themeVM.onSurfaceVariant }
                        SpinBox {
                            id: fontSizeSpin
                            objectName: "stylesFontSizeSpin"
                            from: 1
                            to: 500
                            editable: true
                            implicitHeight: stylesWindow.fieldHeight
                            implicitWidth: 100
                            font.pixelSize: 12
                            onValueChanged: {
                                if (!stylesWindow.loadingForm && Math.round(stylesVM.fontSize) !== value)
                                    stylesVM.fontSize = value
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10

                        CompactIconButton {
                            id: boldCheck
                            text: i18n.t("Bold")
                            icon.source: "qrc:/icons/format_bold.svg"
                            checkable: true
                            onToggled: if (!stylesWindow.loadingForm && stylesVM.bold !== checked) stylesVM.bold = checked
                        }
                        CompactIconButton {
                            id: italicCheck
                            text: i18n.t("Italic")
                            icon.source: "qrc:/icons/format_italic.svg"
                            checkable: true
                            onToggled: if (!stylesWindow.loadingForm && stylesVM.italic !== checked) stylesVM.italic = checked
                        }
                        CompactIconButton {
                            id: underlineCheck
                            text: i18n.t("Underline")
                            icon.source: "qrc:/icons/format_underlined.svg"
                            checkable: true
                            onToggled: if (!stylesWindow.loadingForm && stylesVM.underline !== checked) stylesVM.underline = checked
                        }
                        CompactIconButton {
                            id: strikeoutCheck
                            text: i18n.t("Strikeout")
                            icon.source: "qrc:/icons/format_strikethrough.svg"
                            checkable: true
                            onToggled: if (!stylesWindow.loadingForm && stylesVM.strikeout !== checked) stylesVM.strikeout = checked
                        }
                        Item { Layout.fillWidth: true }
                    }

                    // Colors ------------------------------------------------------
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 6

                        Label { text: i18n.t("Primary"); Layout.preferredWidth: 74; font.pixelSize: 11; color: themeVM.onSurfaceVariant }
                        Rectangle {
                            objectName: "stylePrimarySwatch"
                            Layout.preferredWidth: 36
                            Layout.preferredHeight: 24
                            radius: 3
                            border.color: themeVM.outline
                            color: stylesWindow.safeColor(primaryHex.text)
                            MouseArea {
                                anchors.fill: parent
                                cursorShape: Qt.PointingHandCursor
                                onClicked: stylesWindow.pickStyleColor(0)
                            }
                        }
                        TextField {
                            id: primaryHex
                            Layout.preferredWidth: 100
                            implicitHeight: stylesWindow.fieldHeight
                            font.family: "Consolas"
                            font.pixelSize: 12
                            onEditingFinished: stylesVM.primaryColor = text
                        }
                        Label { text: "A"; font.pixelSize: 11; color: themeVM.onSurfaceVariant }
                        SpinBox {
                            id: primaryAlphaSpin
                            from: 0
                            to: 255
                            editable: true
                            implicitHeight: stylesWindow.fieldHeight
                            implicitWidth: 96
                            font.pixelSize: 12
                            onValueChanged: {
                                if (!stylesWindow.loadingForm && stylesVM.primaryAlpha !== value)
                                    stylesVM.primaryAlpha = value
                            }
                        }
                        Item { Layout.fillWidth: true }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 6

                        Label { text: i18n.t("Secondary"); Layout.preferredWidth: 74; font.pixelSize: 11; color: themeVM.onSurfaceVariant }
                        Rectangle {
                            objectName: "styleSecondarySwatch"
                            Layout.preferredWidth: 36
                            Layout.preferredHeight: 24
                            radius: 3
                            border.color: themeVM.outline
                            color: stylesWindow.safeColor(secondaryHex.text)
                            MouseArea {
                                anchors.fill: parent
                                cursorShape: Qt.PointingHandCursor
                                onClicked: stylesWindow.pickStyleColor(1)
                            }
                        }
                        TextField {
                            id: secondaryHex
                            Layout.preferredWidth: 100
                            implicitHeight: stylesWindow.fieldHeight
                            font.family: "Consolas"
                            font.pixelSize: 12
                            onEditingFinished: stylesVM.secondaryColor = text
                        }
                        Label { text: "A"; font.pixelSize: 11; color: themeVM.onSurfaceVariant }
                        SpinBox {
                            id: secondaryAlphaSpin
                            from: 0
                            to: 255
                            editable: true
                            implicitHeight: stylesWindow.fieldHeight
                            implicitWidth: 96
                            font.pixelSize: 12
                            onValueChanged: {
                                if (!stylesWindow.loadingForm && stylesVM.secondaryAlpha !== value)
                                    stylesVM.secondaryAlpha = value
                            }
                        }
                        Item { Layout.fillWidth: true }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 6

                        Label { text: i18n.t("Outline"); Layout.preferredWidth: 74; font.pixelSize: 11; color: themeVM.onSurfaceVariant }
                        Rectangle {
                            objectName: "styleOutlineSwatch"
                            Layout.preferredWidth: 36
                            Layout.preferredHeight: 24
                            radius: 3
                            border.color: themeVM.outline
                            color: stylesWindow.safeColor(outlineHex.text)
                            MouseArea {
                                anchors.fill: parent
                                cursorShape: Qt.PointingHandCursor
                                onClicked: stylesWindow.pickStyleColor(2)
                            }
                        }
                        TextField {
                            id: outlineHex
                            Layout.preferredWidth: 100
                            implicitHeight: stylesWindow.fieldHeight
                            font.family: "Consolas"
                            font.pixelSize: 12
                            onEditingFinished: stylesVM.outlineColor = text
                        }
                        Label { text: "A"; font.pixelSize: 11; color: themeVM.onSurfaceVariant }
                        SpinBox {
                            id: outlineAlphaSpin
                            from: 0
                            to: 255
                            editable: true
                            implicitHeight: stylesWindow.fieldHeight
                            implicitWidth: 96
                            font.pixelSize: 12
                            onValueChanged: {
                                if (!stylesWindow.loadingForm && stylesVM.outlineAlpha !== value)
                                    stylesVM.outlineAlpha = value
                            }
                        }
                        Item { Layout.fillWidth: true }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 6

                        Label { text: i18n.t("Shadow"); Layout.preferredWidth: 74; font.pixelSize: 11; color: themeVM.onSurfaceVariant }
                        Rectangle {
                            objectName: "styleShadowSwatch"
                            Layout.preferredWidth: 36
                            Layout.preferredHeight: 24
                            radius: 3
                            border.color: themeVM.outline
                            color: stylesWindow.safeColor(shadowHex.text)
                            MouseArea {
                                anchors.fill: parent
                                cursorShape: Qt.PointingHandCursor
                                onClicked: stylesWindow.pickStyleColor(3)
                            }
                        }
                        TextField {
                            id: shadowHex
                            Layout.preferredWidth: 100
                            implicitHeight: stylesWindow.fieldHeight
                            font.family: "Consolas"
                            font.pixelSize: 12
                            onEditingFinished: stylesVM.shadowColor = text
                        }
                        Label { text: "A"; font.pixelSize: 11; color: themeVM.onSurfaceVariant }
                        SpinBox {
                            id: shadowAlphaSpin
                            from: 0
                            to: 255
                            editable: true
                            implicitHeight: stylesWindow.fieldHeight
                            implicitWidth: 96
                            font.pixelSize: 12
                            onValueChanged: {
                                if (!stylesWindow.loadingForm && stylesVM.shadowAlpha !== value)
                                    stylesVM.shadowAlpha = value
                            }
                        }
                        Item { Layout.fillWidth: true }
                    }

                    // Alignment + outline/shadow/border ---------------------------
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 12

                        ColumnLayout {
                            spacing: 4

                            Label { text: i18n.t("Alignment"); font.pixelSize: 11; color: themeVM.onSurfaceVariant }

                            GridLayout {
                                columns: 3
                                rowSpacing: 2
                                columnSpacing: 2

                                Repeater {
                                    // ASS uses numeric keypad positions: 7 is top left, 1 is bottom left.
                                    model: [7, 8, 9, 4, 5, 6, 1, 2, 3]

                                    delegate: Button {
                                        id: alignmentButton
                                        required property int index
                                        required property int modelData
                                        readonly property bool selected: stylesVM.alignment === modelData
                                        readonly property string positionName: stylesWindow.alignmentNames[index]
                                        implicitWidth: 34
                                        implicitHeight: 28
                                        padding: 0
                                        topInset: 0
                                        bottomInset: 0
                                        text: String(modelData)
                                        hoverEnabled: true
                                        Accessible.name: positionName
                                        Accessible.checkable: true
                                        Accessible.checked: selected
                                        ToolTip {
                                            visible: alignmentButton.hovered || alignmentButton.visualFocus
                                            text: alignmentButton.positionName
                                            delay: 400
                                        }
                                        contentItem: Label {
                                            text: alignmentButton.text
                                            font.pixelSize: 12
                                            horizontalAlignment: Text.AlignHCenter
                                            verticalAlignment: Text.AlignVCenter
                                            color: alignmentButton.selected ? themeVM.onPrimaryContainer : themeVM.onSurface
                                        }
                                        background: Rectangle {
                                            radius: themeVM.radiusSmall
                                            border.width: alignmentButton.visualFocus ? 2 : 1
                                            border.color: alignmentButton.visualFocus ? themeVM.onSurface : themeVM.outline
                                            color: alignmentButton.selected ? themeVM.primaryContainer
                                                   : (alignmentButton.down || alignmentButton.hovered
                                                      ? themeVM.surfaceContainerHigh : themeVM.surfaceContainer)
                                        }
                                        onClicked: stylesVM.alignment = modelData
                                    }
                                }
                            }
                        }

                        ColumnLayout {
                            spacing: 6

                            RowLayout {
                                spacing: 6
                                Label { text: i18n.t("Border"); font.pixelSize: 11; color: themeVM.onSurfaceVariant }
                                ComboBox {
                                    id: borderCombo
                                    implicitWidth: 170
                                    implicitHeight: stylesWindow.fieldHeight
                                    font.pixelSize: 12
                                    model: [i18n.t("Outline + Shadow"), i18n.t("Opaque Box")]
                                    onActivated: stylesVM.borderStyle = currentIndex === 1 ? 3 : 1
                                }
                            }

                            RowLayout {
                                spacing: 6
                                Label { text: i18n.t("Outline w."); font.pixelSize: 11; color: themeVM.onSurfaceVariant }
                                SpinBox {
                                    id: outlineSpin
                                    from: 0
                                    to: 50
                                    editable: true
                                    implicitHeight: stylesWindow.fieldHeight
                                    implicitWidth: 96
                                    font.pixelSize: 12
                                    onValueChanged: {
                                        if (!stylesWindow.loadingForm && Math.round(stylesVM.outlineWidth) !== value)
                                            stylesVM.outlineWidth = value
                                    }
                                }
                                Label { text: i18n.t("Shadow d."); font.pixelSize: 11; color: themeVM.onSurfaceVariant }
                                SpinBox {
                                    id: shadowSpin
                                    from: 0
                                    to: 50
                                    editable: true
                                    implicitHeight: stylesWindow.fieldHeight
                                    implicitWidth: 96
                                    font.pixelSize: 12
                                    onValueChanged: {
                                        if (!stylesWindow.loadingForm && Math.round(stylesVM.shadowDepth) !== value)
                                            stylesVM.shadowDepth = value
                                    }
                                }
                            }
                        }

                        Item { Layout.fillWidth: true }
                    }

                    // Margins -----------------------------------------------------
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 6

                        Label { text: i18n.t("Margins"); Layout.preferredWidth: 74; font.pixelSize: 11; color: themeVM.onSurfaceVariant }

                        Label { text: i18n.t("L"); font.pixelSize: 11; color: themeVM.onSurfaceVariant }
                        SpinBox {
                            id: marginLSpin
                            from: 0
                            to: 10000
                            editable: true
                            implicitHeight: stylesWindow.fieldHeight
                            implicitWidth: 96
                            font.pixelSize: 12
                            onValueChanged: {
                                if (!stylesWindow.loadingForm && stylesVM.marginL !== value)
                                    stylesVM.marginL = value
                            }
                        }
                        Label { text: i18n.t("R"); font.pixelSize: 11; color: themeVM.onSurfaceVariant }
                        SpinBox {
                            id: marginRSpin
                            from: 0
                            to: 10000
                            editable: true
                            implicitHeight: stylesWindow.fieldHeight
                            implicitWidth: 96
                            font.pixelSize: 12
                            onValueChanged: {
                                if (!stylesWindow.loadingForm && stylesVM.marginR !== value)
                                    stylesVM.marginR = value
                            }
                        }
                        Label { text: i18n.t("V"); font.pixelSize: 11; color: themeVM.onSurfaceVariant }
                        SpinBox {
                            id: marginVSpin
                            from: 0
                            to: 10000
                            editable: true
                            implicitHeight: stylesWindow.fieldHeight
                            implicitWidth: 96
                            font.pixelSize: 12
                            onValueChanged: {
                                if (!stylesWindow.loadingForm && stylesVM.marginV !== value)
                                    stylesVM.marginV = value
                            }
                        }
                        Item { Layout.fillWidth: true }
                    }
                }
            }

            // ---- Live preview ---------------------------------------------------
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 68
                radius: themeVM.radiusSmall
                color: themeVM.surfaceContainerLow
                border.color: themeVM.outlineVariant
                clip: true

                Text {
                    anchors.fill: parent
                    anchors.margins: 6
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    elide: Text.ElideRight
                    text: i18n.t("Preview Text")
                    font.family: stylesVM.fontName
                    font.pixelSize: Math.max(10, Math.min(48, stylesVM.fontSize / 2))
                    font.bold: stylesVM.bold
                    font.italic: stylesVM.italic
                    font.underline: stylesVM.underline
                    font.strikeout: stylesVM.strikeout
                    color: stylesWindow.safeColor(stylesVM.primaryColor)
                    style: Text.Outline
                    styleColor: stylesWindow.safeColor(stylesVM.outlineColor)
                }
            }
        }
    }

    Connections {
        target: stylesVM
        function onReloadForm() { stylesWindow.loadStyleForm() }
    }

    Component.onCompleted: loadStyleForm()
}
