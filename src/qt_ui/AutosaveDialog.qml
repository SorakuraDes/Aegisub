import QtQuick
import QtQuick.Controls.Material
import QtQuick.Layouts

// File -> Open Autosaved Subtitles...
//
// Lists the .ass files in Path/Auto/Save (?user/autosave by default), newest
// first, with modification time and size. Opening one goes through
// Main.qml's dirty guard and DocumentViewModel::openAutosave(), which loads the
// copy as an unnamed recovered document: the autosave file is never the Save
// target, so the original subtitles can never be overwritten by Ctrl+S.
Dialog {
    id: root
    objectName: "autosaveDialog"
    title: i18n.t("Open Autosave File")
    modal: true
    anchors.centerIn: Overlay.overlay
    width: 620
    height: 460
    padding: 16
    closePolicy: Popup.CloseOnEscape

    Material.theme: themeVM.darkMode ? Material.Dark : Material.Light
    Material.accent: themeVM.primary
    Material.background: themeVM.surfaceContainer
    Material.foreground: themeVM.onSurface

    background: Rectangle {
        color: themeVM.surfaceContainer
        radius: themeVM.radiusMedium
        border.width: 1
        border.color: themeVM.outline
    }

    signal openRequested(string path)

    property var files: []
    property int selectedIndex: -1
    readonly property string selectedPath:
        selectedIndex >= 0 && selectedIndex < files.length ? files[selectedIndex].path : ""

    function refresh() {
        files = documentVM.autosaveFiles()
        selectedIndex = files.length > 0 ? 0 : -1
        listView.currentIndex = selectedIndex
    }

    function openDialog() {
        refresh()
        open()
        if (files.length > 0)
            listView.forceActiveFocus()
    }

    function openSelected() {
        if (selectedPath.length === 0)
            return
        openRequested(selectedPath)
        close()
    }

    Shortcut {
        sequence: "Return"
        context: Qt.WindowShortcut
        enabled: root.visible && root.selectedPath.length > 0
        onActivated: root.openSelected()
    }

    contentItem: ColumnLayout {
        spacing: 10

        RowLayout {
            Layout.fillWidth: true
            Label {
                Layout.fillWidth: true
                text: i18n.t("Autosaved subtitles")
                color: themeVM.onSurface
                font.pixelSize: 14
                font.bold: true
            }
            Label {
                text: root.files.length + " " + i18n.t("file(s)")
                color: themeVM.onSurfaceVariant
                font.pixelSize: 11
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 180
            color: themeVM.surfaceContainerLow
            radius: themeVM.radiusSmall
            border.width: 1
            border.color: themeVM.outlineVariant
            clip: true

            ListView {
                id: listView
                objectName: "autosaveList"
                anchors.fill: parent
                anchors.margins: 1
                model: root.files
                clip: true
                spacing: 1
                currentIndex: root.selectedIndex
                onCurrentIndexChanged: root.selectedIndex = currentIndex
                ScrollBar.vertical: ScrollBar {}

                delegate: Rectangle {
                    required property int index
                    required property var modelData
                    width: listView.width
                    height: 46
                    color: index === root.selectedIndex ? themeVM.rowSelected
                                                        : (index % 2 === 0 ? themeVM.surfaceContainerLow
                                                                           : themeVM.surfaceContainer)
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 10
                        anchors.rightMargin: 10
                        spacing: 12

                        Label {
                            Layout.fillWidth: true
                            text: modelData.fileName
                            elide: Text.ElideMiddle
                            color: index === root.selectedIndex ? themeVM.onSurface : themeVM.onSurface
                            font.pixelSize: 12
                        }
                        Label {
                            text: modelData.modified
                            color: themeVM.onSurfaceVariant
                            font.pixelSize: 11
                        }
                        Label {
                            Layout.preferredWidth: 70
                            text: modelData.size
                            horizontalAlignment: Text.AlignRight
                            color: themeVM.onSurfaceVariant
                            font.pixelSize: 11
                        }
                    }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: {
                            root.selectedIndex = index
                            listView.currentIndex = index
                        }
                        onDoubleClicked: root.openSelected()
                    }
                }
            }

            Label {
                objectName: "autosaveEmptyLabel"
                anchors.centerIn: parent
                visible: root.files.length === 0
                text: i18n.t("No autosaved subtitle files were found.")
                color: themeVM.onSurfaceVariant
                font.pixelSize: 12
            }
        }

        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: i18n.t("The selected autosave opens as a recovered copy. "
                         + "Saving it will ask for a new file name, so the original file is never overwritten.")
            color: themeVM.onSurfaceVariant
            font.pixelSize: 11
        }

        Label {
            Layout.fillWidth: true
            visible: documentVM.autosaveDirectory().length > 0
            text: documentVM.autosaveDirectory()
            elide: Text.ElideMiddle
            color: themeVM.onSurfaceVariant
            font.pixelSize: 10
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: themeVM.outlineVariant
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Item { Layout.fillWidth: true }
            ToolDialogButton {
                objectName: "autosaveOpenButton"
                text: i18n.t("Open")
                primary: true
                enabled: root.selectedPath.length > 0
                onClicked: root.openSelected()
            }
            ToolDialogButton {
                objectName: "autosaveCancelButton"
                text: i18n.t("Cancel")
                onClicked: root.close()
            }
        }
    }
}
