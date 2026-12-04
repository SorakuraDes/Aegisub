import QtQuick
import QtQuick.Controls.Material
import QtQuick.Layouts

Rectangle {
    id: grid
    objectName: "subtitleGrid"
    readonly property string hotkeyContext: "Subtitle Grid"
    color: themeVM.surface
    radius: themeVM.radiusMedium

    readonly property real gridFontSize: Math.max(3, preferencesVM.gridFontSize)
    readonly property string gridFontFamily: preferencesVM.gridFontFace || "Tahoma"
    readonly property var gridColors: preferencesVM.gridColors
    readonly property int cpsWarning: preferencesVM.cpsWarningThreshold
    readonly property int cpsError: Math.max(cpsWarning, preferencesVM.cpsErrorThreshold)
    readonly property int colCps: Math.max(42, Math.ceil(gridMetrics.advanceWidth("999") + 12))

    function cpsFraction(cps) {
        return cps > cpsWarning ? Math.min(1, (cps - cpsWarning + 1) / (cpsError - cpsWarning + 1)) : 0
    }
    readonly property int rowHeight: Math.max(26, Math.ceil(gridMetrics.height + 6))
    readonly property int colFold: 20
    readonly property int foldCountWidth: 32
    readonly property int colRow: Math.max(42, Math.ceil(gridMetrics.advanceWidth("0000") + 4))
                                  + foldCountWidth + 3

    // Values supplied by the model's foldRole role.
    readonly property int openFoldStart: 1
    readonly property int closedFoldStart: 2
    readonly property int foldEnd: 4
    readonly property int colTime: Math.max(92, Math.ceil(gridMetrics.advanceWidth("0:00:00.00") + 4))
    readonly property int colLayer: 52
    readonly property int colStyle: 110
    readonly property int colActor: 110
    readonly property int colEffect: 90

    Binding {
        target: gridModel
        property: "hideOverridesChar"
        value: preferencesVM.hideOverridesChar
    }
    FontMetrics {
        id: gridMetrics
        font.family: grid.gridFontFamily
        font.pointSize: grid.gridFontSize
    }

    // Row context menu. Declared here (not in the delegate) so a single menu
    // instance is reused. Selection actions preserve an existing multi-selection;
    // insertion is anchored to the document row that opened the menu.
    component GridMenuItem: ShortcutMenuItem {
        property string commandId
        property string hotkeyContext: "Default"
        shortcutText: {
            hotkeyVM.revision
            return hotkeyVM.menuShortcut(commandId, hotkeyContext)
        }
        onTriggered: hotkeyVM.dispatch(commandId)
    }

    ContentWidthMenu {
        id: rowMenu
        objectName: "subtitleGridRowMenu"
        property int contextDocRow: -1

        // The original grid_context order, with the commands that are not
        // implemented in the Qt frontend omitted. Used by the Stage 20 test.
        function contextCommandIds() {
            const ids = []
            const items = rowMenu.contentData
            for (let i = 0; i < items.length; ++i) {
                if (items[i] && items[i].commandId)
                    ids.push(items[i].commandId)
            }
            return ids
        }
        function triggerContextCommand(id) {
            const items = rowMenu.contentData
            for (let i = 0; i < items.length; ++i) {
                if (items[i] && items[i].commandId === id) {
                    items[i].triggered()
                    return true
                }
            }
            return false
        }

        GridMenuItem { text: i18n.t("Insert (before)"); commandId: "subtitle/insert/before" }
        GridMenuItem { text: i18n.t("Insert (after)"); commandId: "subtitle/insert/after" }
        GridMenuItem { text: i18n.t("Insert at video time (before)"); commandId: "subtitle/insert/before/videotime"; enabled: videoVM.hasVideo }
        GridMenuItem { text: i18n.t("Insert at video time (after)"); commandId: "subtitle/insert/after/videotime"; enabled: videoVM.hasVideo }
        MenuSeparator {}
        GridMenuItem { text: i18n.t("Duplicate Lines"); commandId: "edit/line/duplicate"; enabled: gridModel.selectionCount > 0 }
        GridMenuItem { text: i18n.t("Split lines before current frame"); commandId: "edit/line/split/before"; enabled: videoVM.hasVideo && gridModel.selectionCount > 0 }
        GridMenuItem { text: i18n.t("Split lines after current frame"); commandId: "edit/line/split/after"; enabled: videoVM.hasVideo && gridModel.selectionCount > 0 }
        MenuSeparator {}
        GridMenuItem { text: i18n.t("Swap Lines"); commandId: "grid/swap"; enabled: gridModel.selectionCount === 2 }
        GridMenuItem { text: i18n.t("Join (concatenate)"); commandId: "edit/line/join/concatenate"; enabled: gridModel.selectionCount >= 2 }
        GridMenuItem { text: i18n.t("Join (keep first)"); commandId: "edit/line/join/keep_first"; enabled: gridModel.selectionCount >= 2 }
        GridMenuItem { text: i18n.t("Join (as Karaoke)"); commandId: "edit/line/join/as_karaoke"; enabled: gridModel.selectionCount >= 2 }
        MenuSeparator {}
        GridMenuItem { text: i18n.t("Make times continuous (change start)"); commandId: "time/continuous/start"; enabled: gridModel.selectionCount >= 2 }
        GridMenuItem { text: i18n.t("Make times continuous (change end)"); commandId: "time/continuous/end"; enabled: gridModel.selectionCount >= 2 }
        MenuSeparator {}
        GridMenuItem { text: i18n.t("Recombine Lines"); commandId: "edit/line/recombine"; enabled: gridModel.selectionCount >= 2 }
        MenuSeparator {}
        GridMenuItem { text: i18n.t("Create audio clip"); commandId: "audio/save/clip"; enabled: audioVM.hasAudio && gridModel.selectionCount > 0 }
        MenuSeparator {}
        GridMenuItem { text: i18n.t("Create new Fold"); commandId: "grid/fold/create"; hotkeyContext: "Subtitle Grid"; enabled: gridModel.selectionCount >= 2 }
        GridMenuItem { text: i18n.t("Toggle Folds"); commandId: "grid/fold/toggle"; hotkeyContext: "Subtitle Grid"; enabled: gridModel.selectionHasFolds }
        GridMenuItem { text: i18n.t("Clear Folds"); commandId: "grid/fold/clear"; hotkeyContext: "Subtitle Grid"; enabled: gridModel.selectionHasFolds }
        MenuSeparator {}
        GridMenuItem { text: i18n.t("Cut Lines"); commandId: "edit/line/cut"; enabled: gridModel.selectionCount > 0 }
        GridMenuItem { text: i18n.t("Copy Lines"); commandId: "edit/line/copy"; enabled: gridModel.selectionCount > 0 }
        GridMenuItem { text: i18n.t("Paste Lines"); commandId: "edit/line/paste" }
        GridMenuItem { text: i18n.t("Paste Lines Over..."); commandId: "edit/line/paste/over"; enabled: gridModel.selectionCount > 0 }
        MenuSeparator {}
        GridMenuItem { text: i18n.t("Delete Lines"); commandId: "edit/line/delete"; enabled: gridModel.selectionCount > 0 }
    }

    // Opens the row context menu at window coordinates (screenshots/tests).
    function openContextMenu(x, y) {
        rowMenu.popup(x, y)
    }

    // Subtitle/Grid/Focus Allow: the original grid only grabs keyboard focus
    // when this option is enabled (default true).
    function takeGridFocus() {
        if (preferencesVM.optionValues["Subtitle/Grid/Focus Allow"] !== false)
            listView.forceActiveFocus()
    }

    // The search dialog reports a document row, not a ListView index.
    Connections {
        target: searchVM
        function onLocateRow(row) {
            listView.locateDocRow(row)
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 8
        spacing: 4

        // Header
        Rectangle {
            objectName: "subtitleGridHeader"
            Layout.fillWidth: true
            Layout.preferredHeight: headerRow.implicitHeight + 4
            color: grid.gridColors["Header"] || "transparent"

            RowLayout {
                id: headerRow
                anchors.fill: parent
                anchors.topMargin: 2
                anchors.bottomMargin: 2
                spacing: 8

                Item {
                    Layout.minimumWidth: grid.colFold
                    Layout.maximumWidth: grid.colFold
                }
                Label {
                    text: "#"
                    Layout.minimumWidth: grid.colRow
                    Layout.maximumWidth: grid.colRow
                    font.pixelSize: 11
                    font.bold: true
                    color: grid.gridColors["Standard"] || themeVM.onSurfaceVariant
                }
                Label {
                    text: i18n.t("Start")
                    Layout.preferredWidth: grid.colTime
                    font.pixelSize: 11
                    font.bold: true
                    color: grid.gridColors["Standard"] || themeVM.onSurfaceVariant
                }
                Label {
                    text: i18n.t("End")
                    Layout.preferredWidth: grid.colTime
                    font.pixelSize: 11
                    font.bold: true
                    color: grid.gridColors["Standard"] || themeVM.onSurfaceVariant
                }
                Label {
                    text: i18n.t("Layer")
                    Layout.preferredWidth: grid.colLayer
                    font.pixelSize: 11
                    font.bold: true
                    color: grid.gridColors["Standard"] || themeVM.onSurfaceVariant
                }
                Label {
                    text: i18n.t("Style")
                    Layout.preferredWidth: grid.colStyle
                    font.pixelSize: 11
                    font.bold: true
                    color: grid.gridColors["Standard"] || themeVM.onSurfaceVariant
                }
                Label {
                    text: i18n.t("Actor")
                    Layout.preferredWidth: grid.colActor
                    font.pixelSize: 11
                    font.bold: true
                    color: grid.gridColors["Standard"] || themeVM.onSurfaceVariant
                }
                Label {
                    text: i18n.t("Effect")
                    Layout.preferredWidth: grid.colEffect
                    font.pixelSize: 11
                    font.bold: true
                    color: grid.gridColors["Standard"] || themeVM.onSurfaceVariant
                }
                Label {
                    text: i18n.t("CPS")
                    Layout.minimumWidth: grid.colCps
                    Layout.maximumWidth: grid.colCps
                    font.pixelSize: 11
                    font.bold: true
                    horizontalAlignment: Text.AlignHCenter
                    color: grid.gridColors["Standard"] || themeVM.onSurfaceVariant
                }
                Label {
                    text: i18n.t("Text")
                    Layout.fillWidth: true
                    font.pixelSize: 11
                    font.bold: true
                    color: grid.gridColors["Standard"] || themeVM.onSurfaceVariant
                }
            }
        }

        Rectangle {
            objectName: "subtitleGridHeaderLine"
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: grid.gridColors["Lines"] || themeVM.outlineVariant
        }

        ListView {
            id: listView
            objectName: "subtitleGridList"
            Keys.onPressed: function(event) {
                if (event.modifiers === Qt.ShiftModifier && (event.key === Qt.Key_Up || event.key === Qt.Key_Down)) {
                    gridModel.extendSelectionByVisibleRow(event.key === Qt.Key_Up ? -1 : 1)
                    event.accepted = true
                }
            }
            property bool restoringScroll: false
            property int savedVisibleRow: 0

            function restoreScroll() {
                if (count > 0)
                    positionViewAtIndex(Math.min(savedVisibleRow, count - 1), ListView.Beginning)
                restoringScroll = false
            }
            function locateDocRow(docRow) {
                if (restoringScroll || docRow < 0)
                    return
                const visibleRow = gridModel.visibleRowForDocRow(docRow)
                if (visibleRow >= 0) {
                    forceLayout()
                    positionViewAtIndex(visibleRow, ListView.Contain)
                }
            }
            function locateActiveRow() {
                locateDocRow(gridModel.activeRow)
            }
            Connections {
                target: gridModel
                function onActiveRowChanged() {
                    if (!listView.restoringScroll)
                        Qt.callLater(listView.locateActiveRow)
                }
            }
            onContentYChanged: {
                if (!restoringScroll)
                    documentVM.setGridScrollPosition(Math.floor(Math.max(0, contentY - originY) / grid.rowHeight))
            }
            Connections {
                target: documentVM
                function onDocumentAboutToReload() {
                    listView.restoringScroll = true
                    // Cancel outstanding delegate requests against the old model.
                    listView.model = null
                }
                function onDocumentReloaded() {
                    // Native scroll_position already stores a visible index.
                    listView.savedVisibleRow = documentVM.gridScrollPosition()
                    listView.model = gridModel
                    Qt.callLater(listView.restoreScroll)
                }
            }
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: gridModel
            reuseItems: true
            ScrollBar.vertical: ScrollBar {}

            delegate: Rectangle {
                id: rowDelegate
                objectName: "subtitleGridRow"
                width: listView.width
                height: grid.rowHeight
                readonly property int docRow: model.docRow
                readonly property bool isActive: model.isActive
                readonly property bool isSelected: model.isSelected
                readonly property bool inFrame: !!model.inFrame
                readonly property bool isCollision: !!model.isCollision
                readonly property bool foldClosed: model.foldRole === grid.closedFoldStart
                readonly property bool foldStart: model.foldRole === grid.openFoldStart || foldClosed
                readonly property bool foldEnd: model.foldRole === grid.foldEnd
                readonly property color baseAltBackground: index % 2 === 0 ? themeVM.surfaceContainerLow : themeVM.rowAlt
                readonly property color defaultBackground: isActive ? themeVM.rowActive
                                                           : isSelected ? themeVM.rowSelected
                                                           : inFrame ? Qt.tint(baseAltBackground, Qt.rgba(themeVM.primary.r, themeVM.primary.g, themeVM.primary.b, 0.14))
                                                           : baseAltBackground
                readonly property var foregroundOverride: isCollision
                                                          ? (grid.gridColors["Collision"] || themeVM.danger)
                                                          : grid.gridColors[isSelected ? "Selection" : "Standard"]
                color: (isSelected && model.isComment
                            ? (grid.gridColors["Background/Selected Comment"] || grid.gridColors["Background/Selection"])
                        : isSelected ? grid.gridColors["Background/Selection"]
                        : model.isComment ? grid.gridColors["Background/Comment"]
                        : inFrame ? grid.gridColors["Background/Inframe"]
                        : grid.gridColors["Background/Background"])
                       || defaultBackground

                Rectangle {
                    objectName: "subtitleGridLeftColumn"
                    anchors.left: parent.left
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    width: grid.colFold + grid.colRow + 8
                    visible: grid.gridColors["Left Column"] !== undefined
                    color: grid.gridColors["Left Column"] || "transparent"
                }

                Rectangle {
                    objectName: "subtitleGridRowLine"
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: 1
                    visible: grid.gridColors["Lines"] !== undefined
                    color: grid.gridColors["Lines"] || "transparent"
                }

                Rectangle {
                    anchors.fill: parent
                    z: 1
                    visible: rowDelegate.isActive && grid.gridColors["Active Border"] !== undefined
                    color: "transparent"
                    border.color: grid.gridColors["Active Border"] || "transparent"
                }

                MouseArea {
                    anchors.fill: parent
                    hoverEnabled: true
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    onClicked: function(mouse) {
                        // Clicking the grid takes keyboard focus away from the
                        // EditBox fields so that Delete/Insert/Ctrl+D act on
                        // rows, and Ctrl+A selects rows instead of text.
                        grid.takeGridFocus()

                        if (mouse.button === Qt.RightButton) {
                            // Right-clicking a row that is already part of the
                            // selection keeps that selection; otherwise make the
                            // row the selection first.
                            const pos = rowDelegate.mapToItem(grid, mouse.x, mouse.y)
                            rowMenu.contextDocRow = rowDelegate.docRow
                            if (!rowDelegate.isSelected)
                                gridModel.selectSingle(rowMenu.contextDocRow)
                            rowMenu.popup(pos.x, pos.y)
                            return
                        }

                        if (mouse.modifiers & Qt.ShiftModifier)
                            gridModel.selectRangeVisible(index)
                        else if (mouse.modifiers & Qt.ControlModifier)
                            gridModel.toggleSelect(rowDelegate.docRow)
                        else
                            gridModel.selectSingle(rowDelegate.docRow)
                    }
                }

                RowLayout {
                    anchors.fill: parent
                    spacing: 8

                    Item {
                        id: foldGutter
                        Layout.minimumWidth: grid.colFold
                        Layout.maximumWidth: grid.colFold
                        Layout.fillHeight: true

                        // Deeply nested folds share the last lane so the marker
                        // always fits inside the fixed-width gutter.
                        readonly property int laneLimit: 2
                        readonly property int laneSpacing: 3
                        readonly property int markerX: 6 + Math.min(model.foldDepth, laneLimit) * laneSpacing
                        readonly property int guideCount: Math.min(model.foldDepth, laneLimit + 1)

                        Repeater {
                            model: foldGutter.guideCount

                            Item {
                                required property int index
                                readonly property bool endsHere: rowDelegate.foldEnd
                                                                   && index === foldGutter.guideCount - 1
                                x: 6 + index * foldGutter.laneSpacing
                                width: 1
                                height: foldGutter.height

                                Rectangle {
                                    width: 1
                                    height: parent.endsHere ? Math.floor(parent.height / 2) + 1 : parent.height
                                    color: themeVM.outline
                                }
                                Rectangle {
                                    visible: parent.endsHere
                                    y: Math.floor(parent.height / 2)
                                    width: foldGutter.laneSpacing
                                    height: 1
                                    color: themeVM.outline
                                }
                            }
                        }
                        Rectangle {
                            visible: rowDelegate.foldStart && !rowDelegate.foldClosed
                            x: foldGutter.markerX
                            y: Math.floor(parent.height / 2)
                            width: 1
                            height: parent.height - y
                            color: themeVM.outline
                        }
                        Button {
                            id: foldMarker
                            objectName: "subtitleGridFoldMarker"
                            visible: rowDelegate.foldStart
                            x: foldGutter.markerX - 6
                            anchors.verticalCenter: parent.verticalCenter
                            width: 13
                            height: 14
                            padding: 0
                            topInset: 0
                            bottomInset: 0
                            leftInset: 0
                            rightInset: 0
                            focusPolicy: Qt.NoFocus
                            hoverEnabled: true
                            text: rowDelegate.foldClosed ? "+" : "\u2212"
                            Accessible.name: rowDelegate.foldClosed ? i18n.t("Open Fold") : i18n.t("Close Fold")
                            ToolTip.text: Accessible.name
                            ToolTip.visible: hovered
                            ToolTip.delay: 450
                            background: Rectangle {
                                radius: themeVM.radiusSmall
                                border.color: foldMarker.hovered ? themeVM.primary : themeVM.outline
                                color: grid.gridColors[rowDelegate.foldClosed ? "Background/Closed Fold" : "Background/Open Fold"]
                                       || (foldMarker.down ? themeVM.surfaceContainerHighest
                                           : foldMarker.hovered || rowDelegate.foldClosed ? themeVM.primaryContainer
                                           : themeVM.surfaceContainer)
                            }
                            contentItem: Text {
                                text: foldMarker.text
                                color: foldMarker.hovered || rowDelegate.foldClosed ? themeVM.onPrimaryContainer
                                       : themeVM.onSurface
                                font.pixelSize: 12
                                horizontalAlignment: Text.AlignHCenter
                                verticalAlignment: Text.AlignVCenter
                            }
                            onClicked: {
                                grid.takeGridFocus()
                                gridModel.toggleFoldAtDocRow(rowDelegate.docRow)
                            }
                        }
                    }
                    RowLayout {
                        Layout.minimumWidth: grid.colRow
                        Layout.maximumWidth: grid.colRow
                        spacing: 3

                        Label {
                            objectName: "subtitleGridRowNumber"
                            text: rowDelegate.docRow + 1
                            Layout.fillWidth: true
                            font.family: grid.gridFontFamily
                            font.pointSize: grid.gridFontSize
                            color: rowDelegate.foregroundOverride || (model.isComment ? themeVM.rowComment : themeVM.primary)
                        }
                        Label {
                            objectName: "subtitleGridFoldHiddenCount"
                            visible: rowDelegate.foldClosed && model.foldedHiddenCount > 0
                            text: "+" + model.foldedHiddenCount
                            Layout.preferredWidth: grid.foldCountWidth
                            Layout.maximumWidth: grid.foldCountWidth
                            font.pixelSize: 10
                            fontSizeMode: Text.HorizontalFit
                            minimumPixelSize: 7
                            horizontalAlignment: Text.AlignRight
                            color: themeVM.primary
                        }
                    }
                    Label {
                        text: model.startTime
                        Layout.preferredWidth: grid.colTime
                        font.family: grid.gridFontFamily
                        font.pointSize: grid.gridFontSize
                        color: rowDelegate.foregroundOverride || (model.isComment ? themeVM.rowComment : themeVM.onSurface)
                    }
                    Label {
                        text: model.endTime
                        Layout.preferredWidth: grid.colTime
                        font.family: grid.gridFontFamily
                        font.pointSize: grid.gridFontSize
                        color: rowDelegate.foregroundOverride || (model.isComment ? themeVM.rowComment : themeVM.onSurface)
                    }
                    Label {
                        text: model.layer
                        Layout.preferredWidth: grid.colLayer
                        font.family: grid.gridFontFamily
                        font.pointSize: grid.gridFontSize
                        color: rowDelegate.foregroundOverride || (model.isComment ? themeVM.rowComment : themeVM.onSurface)
                    }
                    Label {
                        text: model.styleName
                        Layout.preferredWidth: grid.colStyle
                        font.family: grid.gridFontFamily
                        font.pointSize: grid.gridFontSize
                        color: rowDelegate.foregroundOverride || (model.isComment ? themeVM.rowComment : themeVM.onSurface)
                        elide: Text.ElideRight
                    }
                    Label {
                        text: model.actor
                        Layout.preferredWidth: grid.colActor
                        font.family: grid.gridFontFamily
                        font.pointSize: grid.gridFontSize
                        color: rowDelegate.foregroundOverride || (model.isComment ? themeVM.rowComment : themeVM.onSurfaceVariant)
                        elide: Text.ElideRight
                    }
                    Label {
                        text: model.effect
                        Layout.preferredWidth: grid.colEffect
                        font.family: grid.gridFontFamily
                        font.pointSize: grid.gridFontSize
                        color: rowDelegate.foregroundOverride || (model.isComment ? themeVM.rowComment : themeVM.onSurfaceVariant)
                        elide: Text.ElideRight
                    }
                    Item {
                        Layout.minimumWidth: grid.colCps
                        Layout.maximumWidth: grid.colCps
                        Layout.fillHeight: true
                        readonly property int cps: model.cps
                        readonly property real warningFraction: grid.cpsFraction(cps)
                        readonly property color warningColor: grid.gridColors["CPS Error"] || themeVM.danger
                        readonly property color normalText: rowDelegate.foregroundOverride
                                                            || (model.isComment ? themeVM.rowComment : themeVM.onSurface)

                        Rectangle {
                            objectName: "subtitleGridCpsBackground"
                            anchors.fill: parent
                            opacity: parent.warningFraction
                            color: parent.warningColor
                        }
                        Label {
                            objectName: "subtitleGridCps"
                            anchors.centerIn: parent
                            text: parent.cps < 0 ? "" : String(parent.cps)
                            font.family: grid.gridFontFamily
                            font.pointSize: grid.gridFontSize
                            // Original CPS text fades to black as the warning saturates.
                            color: Qt.rgba(parent.normalText.r * (1 - parent.warningFraction),
                                           parent.normalText.g * (1 - parent.warningFraction),
                                           parent.normalText.b * (1 - parent.warningFraction), 1)
                        }
                    }
                    Label {
                        objectName: "subtitleGridText"
                        text: model.displayText
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        font.family: grid.gridFontFamily
                        font.pointSize: grid.gridFontSize
                        color: rowDelegate.foregroundOverride || (model.isComment ? themeVM.rowComment : themeVM.onSurface)
                        elide: Text.ElideRight
                    }
                }
            }
        }
    }
}
