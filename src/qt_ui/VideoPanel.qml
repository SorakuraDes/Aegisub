pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Material
import QtQuick.Layouts
import Aegisub 1.0

Item {
    id: root
    objectName: "videoPanel"
    readonly property string hotkeyContext: "Video"
    required property bool presentationActive
    property bool detached: false
    enabled: presentationActive

    function focusViewport() {
        videoSurface.forceActiveFocus()
    }

    function focusSeek() {
        seekSlider.forceActiveFocus(Qt.ShortcutFocusReason)
    }

    function finishInteraction() {
        videoContextMenu.close()
        visualOverlay.finishInteraction()
        videoSurface.finishInteraction()
    }

    component TransportButton: CompactIconButton {
        implicitWidth: 28
        implicitHeight: 28
        Layout.alignment: Qt.AlignVCenter
    }

    component VideoTool: CompactIconButton {
        implicitWidth: 28
        implicitHeight: 28
        onActiveFocusChanged: {
            if (activeFocus)
                toolViewport.revealTool(toolColumn.y + y, height)
        }
    }

    // Small text button for the vector clip subtool column: the toolbar is only
    // 36 px wide, so words are abbreviated instead of using icons.
    component ToolTextButton: Button {
        id: textControl
        property bool selected: false
        implicitWidth: 30
        implicitHeight: 18
        padding: 0
        leftPadding: 0
        rightPadding: 0
        topPadding: 0
        bottomPadding: 0
        leftInset: 0
        rightInset: 0
        topInset: 0
        bottomInset: 0
        flat: true
        contentItem: Label {
            text: textControl.text
            font.pixelSize: 9
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
            color: textControl.enabled
                ? (textControl.selected ? themeVM.onPrimaryContainer : themeVM.onSurface)
                : themeVM.onSurfaceVariant
        }
        background: Rectangle {
            radius: themeVM.radiusSmall
            color: textControl.selected ? themeVM.primaryContainer
                 : textControl.down ? themeVM.surfaceContainerHighest
                 : textControl.hovered ? themeVM.surfaceContainerHigh : "transparent"
            border.color: textControl.visualFocus ? themeVM.primary : "transparent"
        }
    }

    component VideoContextMenuItem: ShortcutMenuItem {
        property string commandId
        property string hotkeyContext: "Video"
        shortcutText: {
            hotkeyVM.revision
            return hotkeyVM.menuShortcut(commandId, hotkeyContext)
        }
        onTriggered: hotkeyVM.dispatch(commandId)
    }

    // The original video_context menu, in default_menu.json order.
    ContentWidthMenu {
        id: videoContextMenu
        objectName: "videoContextMenu"

        function contextCommandIds() {
            const ids = []
            const items = videoContextMenu.contentData
            for (let i = 0; i < items.length; ++i) {
                if (items[i] && items[i].commandId)
                    ids.push(items[i].commandId)
            }
            return ids
        }
        function triggerContextCommand(id) {
            const items = videoContextMenu.contentData
            for (let i = 0; i < items.length; ++i) {
                if (items[i] && items[i].commandId === id) {
                    items[i].triggered()
                    return true
                }
            }
            return false
        }

        VideoContextMenuItem { text: i18n.t("Save PNG snapshot"); commandId: "video/frame/save" }
        VideoContextMenuItem { text: i18n.t("Copy image to Clipboard"); commandId: "video/frame/copy" }
        MenuSeparator {}
        VideoContextMenuItem { text: i18n.t("Save PNG snapshot (no subtitles)"); commandId: "video/frame/save/raw" }
        VideoContextMenuItem { text: i18n.t("Copy image to Clipboard (no subtitles)"); commandId: "video/frame/copy/raw" }
        MenuSeparator {}
        VideoContextMenuItem { text: i18n.t("Save PNG snapshot (only subtitles)"); commandId: "video/frame/save/subs" }
        VideoContextMenuItem { text: i18n.t("Copy image to Clipboard (only subtitles)"); commandId: "video/frame/copy/subs" }
        MenuSeparator {}
        VideoContextMenuItem { text: i18n.t("Copy coordinates to Clipboard"); commandId: "video/copy_coordinates" }
        VideoContextMenuItem { text: i18n.t("Reset Video Pan"); commandId: "video/pan_reset" }
    }

    // Used by the main window for the video/copy_coordinates hotkey command.
    function copyCoordinatesToClipboard() {
        if (!videoVM.hasVideo)
            return false
        const point = videoSurface.hasHoverPosition
                    ? videoSurface.hoverScriptPoint(visualToolsVM.playResX, visualToolsVM.playResY)
                    : videoSurface.pointToScript(videoSurface.contentRect.x + videoSurface.contentRect.width / 2,
                                                 videoSurface.contentRect.y + videoSurface.contentRect.height / 2,
                                                 visualToolsVM.playResX, visualToolsVM.playResY)
        return videoVM.copyCoordinates(point.x, point.y)
    }

    // Opens the context menu at the current hover point (screenshots/tests).
    function openContextMenu() {
        const point = videoSurface.hasHoverPosition
                    ? videoSurface.mapToItem(root, videoSurface.hoverPosition.x, videoSurface.hoverPosition.y)
                    : videoSurface.mapToItem(root, videoSurface.width / 2, videoSurface.height / 2)
        videoContextMenu.popup(point.x, point.y)
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 1

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            Rectangle {
                Layout.minimumWidth: 36
                Layout.preferredWidth: 36
                Layout.maximumWidth: 36
                Layout.fillHeight: true
                visible: videoVM.hasVideo
                color: themeVM.surfaceContainer

                Flickable {
                    id: toolViewport
                    objectName: "videoToolViewport"
                    anchors.fill: parent
                    clip: true
                    contentWidth: width
                    contentHeight: toolColumn.implicitHeight + 6
                    flickableDirection: Flickable.VerticalFlick
                    boundsBehavior: Flickable.StopAtBounds
                    interactive: contentHeight > height

                    function revealTool(top, toolHeight) {
                        if (!interactive)
                            return
                        if (top < contentY)
                            contentY = top
                        else if (top + toolHeight > contentY + height)
                            contentY = top + toolHeight - height
                    }

                    ScrollBar.vertical: ScrollBar {
                        policy: ScrollBar.AsNeeded
                        width: 4
                        padding: 0
                    }

                    Column {
                        id: toolColumn
                        anchors.horizontalCenter: parent.horizontalCenter
                        y: 3
                        spacing: 2
                        ButtonGroup { id: toolGroup }
                        VideoTool {
                            text: i18n.t("Standard tool")
                            icon.source: "qrc:/icons/near_me.svg"
                            objectName: "visualStandardButton"
                            checkable: true
                            ButtonGroup.group: toolGroup
                            checked: visualToolsVM.activeTool === 0
                            onClicked: visualToolsVM.activeTool = 0
                        }
                        VideoTool {
                            text: i18n.t("Move subtitles")
                            icon.source: "qrc:/icons/open_with.svg"
                            objectName: "visualPositionButton"
                            checkable: true
                            ButtonGroup.group: toolGroup
                            checked: visualToolsVM.activeTool === 1
                            onClicked: visualToolsVM.activeTool = 1
                        }
                        VideoTool {
                            text: i18n.t("Animate subtitle position")
                            icon.source: "qrc:/icons/trending_flat.svg"
                            objectName: "visualMoveButton"
                            checkable: true
                            ButtonGroup.group: toolGroup
                            checked: visualToolsVM.activeTool === 2
                            onClicked: visualToolsVM.activeTool = 2
                        }
                        VideoTool {
                            text: i18n.t("Rotate subtitles around Z axis")
                            icon.source: "qrc:/icons/rotate_right.svg"
                            objectName: "visualRotateZButton"
                            checkable: true
                            ButtonGroup.group: toolGroup
                            checked: visualToolsVM.activeTool === 3
                            onClicked: visualToolsVM.activeTool = 3
                        }
                        VideoTool {
                            text: i18n.t("Scale subtitles")
                            icon.source: "qrc:/icons/aspect_ratio.svg"
                            objectName: "visualScaleButton"
                            checkable: true
                            ButtonGroup.group: toolGroup
                            checked: visualToolsVM.activeTool === 4
                            onClicked: visualToolsVM.activeTool = 4
                        }
                        VideoTool {
                            text: i18n.t("Rectangular clip")
                            icon.source: "qrc:/icons/crop.svg"
                            objectName: "visualClipButton"
                            checkable: true
                            ButtonGroup.group: toolGroup
                            checked: visualToolsVM.activeTool === 5
                            onClicked: visualToolsVM.activeTool = 5
                        }
                        VideoTool {
                            text: i18n.t("Rotate subtitles on the X and Y axes")
                            icon.source: "qrc:/icons/3d_rotation.svg"
                            objectName: "visualRotateXYButton"
                            checkable: true
                            ButtonGroup.group: toolGroup
                            checked: visualToolsVM.activeTool === VisualToolsViewModel.RotateXY
                            onClicked: visualToolsVM.activeTool = VisualToolsViewModel.RotateXY
                        }
                        VideoTool {
                            text: i18n.t("Clip subtitles to a vectorial area")
                            icon.source: "qrc:/icons/polyline.svg"
                            objectName: "visualVectorClipButton"
                            checkable: true
                            ButtonGroup.group: toolGroup
                            checked: visualToolsVM.activeTool === VisualToolsViewModel.VectorClip
                            onClicked: visualToolsVM.activeTool = VisualToolsViewModel.VectorClip
                        }
                        VideoTool {
                            text: i18n.t("Apply 3D perspective")
                            icon.source: "qrc:/icons/transform.svg"
                            objectName: "visualPerspectiveButton"
                            checkable: true
                            ButtonGroup.group: toolGroup
                            checked: visualToolsVM.activeTool === VisualToolsViewModel.Perspective
                            onClicked: visualToolsVM.activeTool = VisualToolsViewModel.Perspective
                        }
                        // Vector clip subtools (drag/line/bezier/convert/insert/remove),
                        // the \clip <-> \iclip toggle and the clear action.
                        Column {
                            objectName: "visualVectorClipTools"
                            width: parent.width
                            spacing: 1
                            visible: visualToolsVM.activeTool === VisualToolsViewModel.VectorClip
                            ToolTextButton {
                                objectName: "visualVectorClipDragButton"
                                text: i18n.t("drag")
                                selected: visualToolsVM.vectorClipMode === VisualToolsViewModel.VClipDrag
                                onClicked: visualToolsVM.vectorClipMode = VisualToolsViewModel.VClipDrag
                            }
                            ToolTextButton {
                                objectName: "visualVectorClipLineButton"
                                text: i18n.t("line")
                                selected: visualToolsVM.vectorClipMode === VisualToolsViewModel.VClipLine
                                onClicked: visualToolsVM.vectorClipMode = VisualToolsViewModel.VClipLine
                            }
                            ToolTextButton {
                                objectName: "visualVectorClipBezierButton"
                                text: i18n.t("bez")
                                selected: visualToolsVM.vectorClipMode === VisualToolsViewModel.VClipBicubic
                                onClicked: visualToolsVM.vectorClipMode = VisualToolsViewModel.VClipBicubic
                            }
                            ToolTextButton {
                                objectName: "visualVectorClipConvertButton"
                                text: i18n.t("conv")
                                selected: visualToolsVM.vectorClipMode === VisualToolsViewModel.VClipConvert
                                onClicked: visualToolsVM.vectorClipMode = VisualToolsViewModel.VClipConvert
                            }
                            ToolTextButton {
                                objectName: "visualVectorClipInsertButton"
                                text: i18n.t("ins")
                                selected: visualToolsVM.vectorClipMode === VisualToolsViewModel.VClipInsert
                                onClicked: visualToolsVM.vectorClipMode = VisualToolsViewModel.VClipInsert
                            }
                            ToolTextButton {
                                objectName: "visualVectorClipRemoveButton"
                                text: i18n.t("del")
                                selected: visualToolsVM.vectorClipMode === VisualToolsViewModel.VClipRemove
                                onClicked: visualToolsVM.vectorClipMode = VisualToolsViewModel.VClipRemove
                            }
                            ToolTextButton {
                                objectName: "visualVectorClipInverseButton"
                                text: visualToolsVM.vectorClipInverse ? "iclip" : "clip"
                                selected: visualToolsVM.vectorClipInverse
                                onClicked: visualToolsVM.toggleVectorClipInverse()
                            }
                            ToolTextButton {
                                objectName: "visualVectorClipClearButton"
                                text: i18n.t("clear")
                                enabled: visualToolsVM.hasVectorClip
                                onClicked: visualToolsVM.clearVectorClip()
                            }
                        }
                        VideoTool {
                            text: i18n.t("Clear rectangular clip")
                            icon.source: "qrc:/icons/close.svg"
                            objectName: "visualClearClipButton"
                            visible: visualToolsVM.activeTool === 5 && visualToolsVM.hasRectClip
                            onClicked: visualToolsVM.clearRectClip()
                        }
                    }
                }
            }

            VideoViewport {
                id: videoSurface
                objectName: "videoViewport"
                TapHandler { onTapped: videoSurface.forceActiveFocus(Qt.MouseFocusReason) }
                Binding on frame {
                    value: videoVM.currentImage
                    when: root.presentationActive
                }
                WheelHandler {
                    enabled: videoVM.hasVideo && root.presentationActive
                    blocking: false
                    onWheel: event => event.accepted = videoVM.wheelZoom(
                        event.angleDelta.y,
                        (event.modifiers & Qt.ControlModifier) !== 0,
                        root.detached)
                }
                zoomPercent: videoVM.zoomPercent
                aspectRatio: videoVM.displayAspectRatio
                panX: videoVM.panX
                panY: videoVM.panY
                onPanDragged: function(dx, dy) { videoVM.panBy(dx, dy) }
                onContextMenuRequested: function(x, y) {
                    const point = videoSurface.mapToItem(root, x, y)
                    videoContextMenu.popup(point.x, point.y)
                }
                clip: true
                Accessible.role: Accessible.Graphic
                Accessible.name: i18n.t("Video preview")
                Layout.fillWidth: true
                Layout.fillHeight: true

                // Overscan mask: drawn over the frame but below the visual
                // tools, and clipped with the viewport at any zoom level.
                Canvas {
                    id: overscanOverlay
                    objectName: "overscanOverlay"
                    anchors.fill: parent
                    enabled: false
                    visible: videoVM.hasVideo && videoVM.overscanMask
                             && videoSurface.contentRect.width > 0
                    onPaint: {
                        const ctx = getContext("2d")
                        ctx.reset()
                        if (!videoVM.overscanMask || !visible)
                            return
                        const ar = videoVM.displayAspectRatio
                        if (ar <= 0)
                            return
                        const r = videoSurface.contentRect
                        // BBC guidelines as used by the wx renderer; percentages
                        // are per side, so 3.5% leaves a 93% wide box.
                        const wide = ar > 1.75
                        const outerH = wide ? 0.035 : 0.033
                        const outerV = wide ? 0.035 : 0.035
                        const innerH = wide ? 0.10 : 0.067
                        const innerV = wide ? 0.05 : 0.05
                        const drawMask = function(hp, vp) {
                            const dx = r.width * hp
                            const dy = r.height * vp
                            ctx.fillStyle = "rgba(30,70,200,0.5)"
                            ctx.fillRect(r.left, r.top, r.width, dy)
                            ctx.fillRect(r.left, r.bottom - dy, r.width, dy)
                            ctx.fillRect(r.left, r.top + dy, dx, r.height - 2 * dy)
                            ctx.fillRect(r.right - dx, r.top + dy, dx, r.height - 2 * dy)
                            ctx.strokeStyle = "rgba(0,0,0,0.9)"
                            ctx.lineWidth = 1
                            ctx.strokeRect(r.left + dx + 0.5, r.top + dy + 0.5,
                                           r.width - 2 * dx - 1, r.height - 2 * dy - 1)
                        }
                        drawMask(outerH, outerV)
                        drawMask(innerH, innerV)
                    }
                }

                VisualOverlay {
                    id: visualOverlay
                    objectName: "visualOverlay"
                    anchors.fill: parent
                    viewport: videoSurface
                    viewModel: visualToolsVM
                    accentColor: preferencesVM.visualColors["Lines Primary"] || themeVM.primary
                    highlightColor: preferencesVM.visualColors["Highlight Primary"] || themeVM.secondary
                    secondaryColor: preferencesVM.visualColors["Lines Secondary"] || themeVM.onSurfaceVariant
                    secondaryHighlightColor: preferencesVM.visualColors["Highlight Secondary"] || themeVM.primary
                    shadedAreaAlpha: {
                        const alpha = preferencesVM.visualColors["Shaded Area Alpha"]
                        return alpha === undefined ? 115 / 255 : alpha
                    }
                }

                Label {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: 6
                    elide: Text.ElideMiddle
                    text: videoVM.videoName
                    // Contrast the glyph and its outline over arbitrary footage.
                    color: themeVM.onSurface
                    font.pixelSize: 10
                    style: Text.Outline
                    styleColor: themeVM.surface
                    visible: videoVM.hasVideo
                }
            }
        }

        Rectangle {
            id: transport
            readonly property bool compactFrame: width < 430
            Layout.fillWidth: true
            Layout.minimumHeight: 36
            Layout.preferredHeight: 36
            Layout.maximumHeight: 36
            color: themeVM.surfaceContainer

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 8
                anchors.rightMargin: 8
                anchors.topMargin: 0
                anchors.bottomMargin: 0
                spacing: 2

                TransportButton {
                    objectName: "videoPlayButton"
                    text: videoVM.isPlaying ? i18n.t("Pause") : i18n.t("Play")
                    icon.source: videoVM.isPlaying ? "qrc:/icons/pause.svg" : "qrc:/icons/play_arrow.svg"
                    onClicked: videoVM.togglePlay()
                }
                TransportButton {
                    text: i18n.t("Previous frame")
                    icon.source: "qrc:/icons/skip_previous.svg"
                    onClicked: videoVM.stepFrame(-1)
                }
                TransportButton {
                    text: i18n.t("Next frame")
                    icon.source: "qrc:/icons/skip_next.svg"
                    onClicked: videoVM.stepFrame(1)
                }

                Slider {
                    id: seekSlider
                    objectName: "videoSeekSlider"
                    Layout.alignment: Qt.AlignVCenter
                    Layout.fillWidth: true
                    Layout.minimumWidth: 32
                    Layout.maximumHeight: 28
                    leftPadding: 4
                    rightPadding: 4
                    from: 0
                    to: Math.max(0, videoVM.frameCount - 1)
                    stepSize: 1
                    snapMode: Slider.SnapAlways
                    Binding {
                        target: seekSlider
                        property: "value"
                        value: videoVM.currentFrame
                        when: !seekSlider.pressed
                    }
                    onMoved: videoVM.seekFrame(value)

                    // Keyframe ticks (Video/Slider/Show Keyframes), mapped from
                    // the 0-based effective keyframe frame numbers.
                    Canvas {
                        id: keyframeTicks
                        objectName: "keyframeTicks"
                        anchors.fill: parent
                        enabled: false
                        visible: videoVM.showSliderKeyframes && videoVM.hasVideo
                                 && videoVM.keyframeCount > 0
                        onPaint: {
                            const ctx = getContext("2d")
                            ctx.reset()
                            if (!visible)
                                return
                            const frames = videoVM.keyframeFrames
                            const span = seekSlider.to - seekSlider.from
                            if (span <= 0)
                                return
                            const padLeft = seekSlider.leftPadding
                            const padRight = seekSlider.rightPadding
                            const available = seekSlider.width - padLeft - padRight
                            if (available <= 0)
                                return
                            ctx.fillStyle = themeVM.kfLine
                            for (let i = 0; i < frames.length; ++i) {
                                const x = padLeft + (frames[i] - seekSlider.from) / span * available
                                ctx.fillRect(Math.round(x), seekSlider.height - 8, 1, 6)
                            }
                        }
                    }
                }

                Label {
                    Layout.alignment: Qt.AlignVCenter
                    text: videoVM.currentFrameIsKeyframe ? "KF" : ""
                    Layout.preferredWidth: 16
                    font.pixelSize: 10
                    font.bold: true
                    color: themeVM.kfLine
                    horizontalAlignment: Text.AlignHCenter
                }

                Label {
                    Layout.alignment: Qt.AlignVCenter
                    readonly property string frameText: "Frame " + (videoVM.currentFrame + 1) + " / " + videoVM.frameCount
                    text: frameText + (transport.compactFrame ? "\n" : "   ") + videoVM.currentTimeText
                    Accessible.name: frameText + "   " + videoVM.currentTimeText
                    font.pixelSize: 11
                    font.family: "Consolas"
                    color: themeVM.onSurface
                    horizontalAlignment: Text.AlignRight
                }

                Label {
                    Layout.alignment: Qt.AlignVCenter
                    visible: transport.width >= 500
                    text: visualToolsVM.hoverCoordText
                    Layout.preferredWidth: 74
                    elide: Text.ElideRight
                    font.pixelSize: 10
                    font.family: "Consolas"
                    color: themeVM.primary
                    horizontalAlignment: Text.AlignRight
                }

                ComboBox {
                    objectName: "detachedVideoZoom"
                    visible: root.detached
                    Layout.preferredWidth: 80
                    Layout.alignment: Qt.AlignVCenter
                    Accessible.name: i18n.t("Set Zoom")
                    model: [0, 25, 50, 75, 100, 125, 150, 200, 300, 400]
                    currentIndex: model.indexOf(videoVM.zoomPercent)
                    displayText: videoVM.zoomPercent === 0 ? i18n.t("Fit") : videoVM.zoomPercent + "%"
                    delegate: ItemDelegate {
                        required property int modelData
                        width: ListView.view.width
                        text: modelData === 0 ? i18n.t("Fit") : modelData + "%"
                    }
                    onActivated: videoVM.zoomPercent = model[currentIndex]
                }

                CheckBox {
                    Layout.alignment: Qt.AlignVCenter
                    text: i18n.t("Sync")
                    checked: videoVM.autoSeekToActiveLine
                    font.pixelSize: 11
                    implicitHeight: 28
                    padding: 0
                    topPadding: 0
                    bottomPadding: 0
                    topInset: 0
                    bottomInset: 0
                    spacing: 1
                    onToggled: videoVM.autoSeekToActiveLine = checked
                }
            }
        }
    }

    Connections {
        target: videoVM
        function onOverscanMaskChanged() { overscanOverlay.requestPaint() }
        function onAspectRatioChanged() { overscanOverlay.requestPaint() }
        function onKeyframeTimesChanged() { keyframeTicks.requestPaint() }
        function onShowSliderKeyframesChanged() { keyframeTicks.requestPaint() }
    }

    Connections {
        target: videoSurface
        function onContentRectChanged() {
            overscanOverlay.requestPaint()
            keyframeTicks.requestPaint()
        }
        function onZoomPercentChanged() { overscanOverlay.requestPaint() }
    }

    Label {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.bottomMargin: transport.height + 4
        anchors.leftMargin: 6
        anchors.rightMargin: 6
        visible: videoVM.lastError.length > 0
        text: videoVM.lastError
        color: themeVM.danger
        background: Rectangle { color: themeVM.surfaceContainer }
        font.pixelSize: 11
        wrapMode: Text.WordWrap
        horizontalAlignment: Text.AlignHCenter
    }
}
