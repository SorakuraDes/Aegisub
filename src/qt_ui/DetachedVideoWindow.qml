import QtQuick
import QtQuick.Controls.Material

Window {
    id: root
    objectName: "detachedVideoWindow"
    readonly property bool detachedVideoHotkeys: true
    required property bool hotkeysBlocked
    readonly property Item panel: panelLoader.item
    signal returnRequested()

    title: i18n.t("Video: %s").replace("%s", videoVM.videoName)
    color: themeVM.surface
    flags: Qt.Window | Qt.WindowMinMaxButtonsHint | Qt.WindowCloseButtonHint
    minimumWidth: 360
    minimumHeight: 140
    Material.theme: themeVM.darkMode ? Material.Dark : Material.Light
    Material.accent: themeVM.primary
    Material.background: themeVM.surfaceContainer
    Material.foreground: themeVM.onSurface

    function present(panelWidth, panelHeight) {
        const maximized = videoVM.restoreDetachedGeometry(root, transientParent, panelWidth, panelHeight)
        visibility = maximized ? Window.Maximized : Window.Windowed
    }

    function rememberGeometry() {
        if (visible)
            videoVM.rememberDetachedGeometry(root)
    }

    function finishPresentation() {
        if (panel)
            panel.finishInteraction()
        rememberGeometry()
    }

    onXChanged: Qt.callLater(rememberGeometry)
    onYChanged: Qt.callLater(rememberGeometry)
    onVisibilityChanged: Qt.callLater(rememberGeometry)
    onClosing: function(event) {
        event.accepted = false
        returnRequested()
    }

    Loader {
        id: panelLoader
        anchors.fill: parent
        active: videoVM.detached
        sourceComponent: VideoPanel {
            detached: true
            presentationActive: videoVM.detached
        }
        onLoaded: item.focusViewport()
    }
}
