import QtQuick
import QtQuick.Controls.Material
import QtQuick.Layouts

Rectangle {
    id: titleBarRoot
    objectName: "mainTitleBar"

    property Item menuBarItem: null
    readonly property Item menuSlot: menuHost
    property string titleText: ""
    property bool isMaximized: false
    property bool windowActive: true
    property bool showBottomDivider: false
    property bool hasOpenPopup: false

    signal minimizeClicked()
    signal maximizeRestoreClicked()
    signal closeClicked()

    // Forward MenuBar API so tests inspecting window.menuBar continue to work.
    readonly property int count: menuBarItem ? menuBarItem.count : 0
    function menuAt(index) {
        return menuBarItem ? menuBarItem.menuAt(index) : null
    }

    implicitHeight: themeVM.titleBarHeight
    height: implicitHeight
    color: themeVM.surfaceContainer

    component TitleBarControlButton: Button {
        id: ctrlBtn
        property string iconSource: ""
        property string tooltipText: ""
        property bool isCloseButton: false
        property bool windowActive: true

        Layout.preferredWidth: 44
        Layout.fillHeight: true
        flat: true
        display: AbstractButton.IconOnly
        focusPolicy: Qt.NoFocus
        padding: 0
        leftPadding: 0
        rightPadding: 0
        topPadding: 0
        bottomPadding: 0
        leftInset: 0
        rightInset: 0
        topInset: 0
        bottomInset: 0

        readonly property bool isHot: (hovered || pressed) && enabled
        readonly property color restIconColor: windowActive ? themeVM.onSurface : themeVM.onSurfaceVariant

        icon.source: iconSource
        icon.width: 16
        icon.height: 16
        icon.color: isCloseButton && isHot ? "#FFFFFF" : restIconColor
        contentItem.opacity: isCloseButton && isHot ? 1.0 : (windowActive ? 1.0 : 0.62)

        Accessible.role: Accessible.Button
        Accessible.name: tooltipText

        background: Rectangle {
            radius: 0
            color: {
                if (ctrlBtn.isCloseButton) {
                    if (ctrlBtn.pressed) return "#A82417"
                    if (ctrlBtn.hovered) return "#C42B1C"
                    return "transparent"
                }
                if (ctrlBtn.pressed) return themeVM.outlineVariant
                if (ctrlBtn.hovered) return themeVM.surfaceContainerHighest
                return "transparent"
            }
            Behavior on color { ColorAnimation { duration: 110 } }
        }

        HoverHandler {
            id: ctrlHover
        }

        ToolTip {
            visible: ctrlHover.hovered && ctrlBtn.tooltipText.length > 0
            text: ctrlBtn.tooltipText
            delay: 450
            contentItem: Text {
                text: ctrlBtn.tooltipText
                font.pixelSize: 12
                color: themeVM.onSurface
            }
            background: Rectangle {
                radius: themeVM.radiusSmall
                color: themeVM.surfaceContainerHighest
                border.color: themeVM.outlineVariant
                border.width: 1
            }
        }
    }

    RowLayout {
        anchors.fill: parent
        spacing: 0

        Item { Layout.preferredWidth: 8 }

        Image {
            id: appIcon
            objectName: "titleBarAppIcon"
            Layout.preferredWidth: 18
            Layout.preferredHeight: 18
            Layout.alignment: Qt.AlignVCenter
            source: "qrc:/icons/aegisub_app_icon.svg"
            sourceSize.width: 36
            sourceSize.height: 36
            smooth: true
            fillMode: Image.PreserveAspectFit
            opacity: titleBarRoot.windowActive ? 1.0 : 0.72
        }

        Item { Layout.preferredWidth: 6 }

        Item {
            id: menuHost
            objectName: "titleBarMenuHost"
            Layout.preferredWidth: titleBarRoot.menuBarItem ? titleBarRoot.menuBarItem.implicitWidth : 0
            Layout.fillHeight: true
        }

        Item {
            id: titleDragArea
            objectName: "titleBarDragArea"
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumWidth: 24

            Text {
                id: titleLabel
                objectName: "titleBarTitleLabel"
                readonly property bool framelessNonInteractive: true
                anchors.fill: parent
                anchors.leftMargin: 10
                anchors.rightMargin: 10
                text: titleBarRoot.titleText
                font.pixelSize: 12
                color: titleBarRoot.windowActive ? themeVM.onSurface : themeVM.onSurfaceVariant
                opacity: titleBarRoot.windowActive ? 1.0 : 0.62
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
                elide: Text.ElideMiddle
            }
        }

        TitleBarControlButton {
            id: minimizeButton
            objectName: "titleBarMinimizeButton"
            iconSource: "qrc:/icons/minimize.svg"
            tooltipText: i18n.t("Minimize")
            windowActive: titleBarRoot.windowActive
            onClicked: titleBarRoot.minimizeClicked()
        }

        TitleBarControlButton {
            id: maximizeButton
            objectName: "titleBarMaximizeButton"
            iconSource: titleBarRoot.isMaximized
                ? "qrc:/icons/filter_none.svg"
                : "qrc:/icons/check_box_outline_blank.svg"
            tooltipText: titleBarRoot.isMaximized ? i18n.t("Restore") : i18n.t("Maximize")
            windowActive: titleBarRoot.windowActive
            onClicked: titleBarRoot.maximizeRestoreClicked()
        }

        TitleBarControlButton {
            id: closeButton
            objectName: "titleBarCloseButton"
            iconSource: "qrc:/icons/close.svg"
            tooltipText: i18n.t("Close")
            isCloseButton: true
            windowActive: titleBarRoot.windowActive
            onClicked: titleBarRoot.closeClicked()
        }
    }

    Rectangle {
        visible: titleBarRoot.showBottomDivider
        anchors.bottom: parent.bottom
        anchors.left: parent.left
        anchors.right: parent.right
        height: 1
        color: themeVM.outlineVariant
    }
}
