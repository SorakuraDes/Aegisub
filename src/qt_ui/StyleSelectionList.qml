import QtQuick
import QtQuick.Controls.Material
import QtQuick.Layouts

ListView {
    id: root
    property var selectedRows: []
    property int anchorRow: -1
    signal rowChosen(int row)
    signal rowActivated(int row)

    clip: true
    boundsBehavior: Flickable.StopAtBounds
    keyNavigationEnabled: false
    ScrollBar.vertical: ScrollBar {}
    Accessible.role: Accessible.List

    function choose(row, modifiers) {
        if (row < 0 || row >= count)
            return
        let next = []
        if ((modifiers & Qt.ShiftModifier) && anchorRow >= 0) {
            for (let i = Math.min(anchorRow, row); i <= Math.max(anchorRow, row); ++i)
                next.push(i)
        } else if (modifiers & Qt.ControlModifier) {
            next = selectedRows.slice()
            const index = next.indexOf(row)
            if (index < 0)
                next.push(row)
            else
                next.splice(index, 1)
            anchorRow = row
        } else {
            next = [row]
            anchorRow = row
        }
        selectedRows = next
        currentIndex = row
        positionViewAtIndex(row, ListView.Contain)
        rowChosen(row)
    }

    function resetSelection(row) {
        selectedRows = row >= 0 && row < count ? [row] : []
        anchorRow = selectedRows.length ? row : -1
        currentIndex = anchorRow
    }

    Keys.onPressed: event => {
        if (event.key === Qt.Key_Up || event.key === Qt.Key_Down) {
            choose(Math.max(0, Math.min(count - 1, currentIndex + (event.key === Qt.Key_Up ? -1 : 1))),
                   event.modifiers & Qt.ShiftModifier)
            event.accepted = true
        } else if (event.key === Qt.Key_Space) {
            choose(currentIndex, Qt.ControlModifier)
            event.accepted = true
        } else if (event.key === Qt.Key_A && (event.modifiers & Qt.ControlModifier)) {
            selectedRows = Array.from({length: count}, (_, row) => row)
            event.accepted = true
        } else if (event.key === Qt.Key_Return && currentIndex >= 0) {
            rowActivated(currentIndex)
            event.accepted = true
        }
    }

    delegate: Rectangle {
        required property int index
        required property string modelData
        width: root.width
        height: 32
        readonly property bool selected: root.selectedRows.includes(index)
        color: selected ? themeVM.primaryContainer
                        : (index % 2 ? themeVM.surfaceContainer : themeVM.surfaceContainerLow)
        border.color: root.activeFocus && root.currentIndex === index ? themeVM.primary : "transparent"
        Accessible.role: Accessible.ListItem
        Accessible.name: modelData
        Accessible.selected: selected

        Label {
            anchors.fill: parent
            anchors.leftMargin: 10
            anchors.rightMargin: 12
            verticalAlignment: Text.AlignVCenter
            text: modelData
            textFormat: Text.PlainText
            color: selected ? themeVM.onPrimaryContainer : themeVM.onSurface
            elide: Text.ElideRight
        }
        MouseArea {
            anchors.fill: parent
            onClicked: mouse => {
                root.forceActiveFocus(Qt.MouseFocusReason)
                root.choose(index, mouse.modifiers)
            }
            onDoubleClicked: root.rowActivated(index)
        }
    }
}
