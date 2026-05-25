// FloatingNameKeyboard.qml
// 嵌入式姓名软键盘：在旋转后的界面内绘制，避免 Wayland 下系统虚拟键盘方向/崩溃问题。
// 支持英文大小写、数字、空格、退格；顶部条可拖动位置；中文请从其它应用复制后粘贴。
import QtQuick 2.15
import QtQuick.Controls 2.15
import QtQuick.Layouts 1.15

Item {
    id: root
    visible: false
    opacity: visible ? 1 : 0
    Behavior on opacity { NumberAnimation { duration: 160; easing.type: Easing.OutQuad } }

    property TextField target: null
    property bool shiftUpper: false
    /// 相对默认居中位置的横向偏移（与 anchors.horizontalCenterOffset 一致）
    property real dragOffsetX: 0
    /// 相对默认贴底的向上偏移（越大键盘越靠上）
    property real dragOffsetY: 0

    /// 供外层为 Column 预留底边距，避免键盘遮挡按钮（含上移后的空隙）
    readonly property int footPadding: visible ? Math.round(height) + 14 + Math.round(dragOffsetY) : 0

    width: parent ? parent.width : 400
    height: frame.height

    function clampDrag() {
        if (!parent)
            return
        var pw = parent.width
        var ph = parent.height
        var marg = 6
        var maxX = Math.max(0, (pw - root.width) / 2 - marg)
        root.dragOffsetX = Math.max(-maxX, Math.min(maxX, root.dragOffsetX))
        var maxUp = Math.max(0, ph - root.height - 32)
        root.dragOffsetY = Math.max(0, Math.min(maxUp, root.dragOffsetY))
    }

    function bindTo(field) {
        root.dragOffsetX = 0
        root.dragOffsetY = 0
        root.target = field
        root.visible = field !== null
        if (field)
            root.shiftUpper = false
    }

    function hideKeyboard() {
        root.visible = false
        root.target = null
        root.shiftUpper = false
        root.dragOffsetX = 0
        root.dragOffsetY = 0
    }

    function appendChar(ch) {
        if (!root.target)
            return
        var t = root.target
        var s = t.text
        var pos = t.cursorPosition
        t.text = s.slice(0, pos) + ch + s.slice(pos)
        t.cursorPosition = pos + ch.length
        Qt.callLater(function () {
            if (root.target)
                root.target.forceActiveFocus()
        })
    }

    function backspace() {
        if (!root.target)
            return
        var t = root.target
        var s = t.text
        var pos = t.cursorPosition
        if (pos <= 0)
            return
        t.text = s.slice(0, pos - 1) + s.slice(pos)
        t.cursorPosition = pos - 1
        Qt.callLater(function () {
            if (root.target)
                root.target.forceActiveFocus()
        })
    }

    Rectangle {
        id: frame
        width: parent.width
        height: keyCol.implicitHeight + 20
        radius: 18
        color: "#FAFAFA"
        border.width: 1
        border.color: "#D8DDE6"
        z: 500

        Rectangle {
            anchors.fill: parent
            anchors.margins: -4
            radius: parent.radius + 4
            color: "#18000000"
            z: -1
        }

        ColumnLayout {
            id: keyCol
            anchors.fill: parent
            anchors.margins: 10
            spacing: 6

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 26
                radius: 8
                color: "#E8EAED"
                border.width: 1
                border.color: "#D1D5DB"

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 8
                    anchors.rightMargin: 8
                    spacing: 6

                    Label {
                        text: "⋮⋮"
                        font.pixelSize: 14
                        color: "#9CA3AF"
                        Layout.alignment: Qt.AlignVCenter
                    }
                    Label {
                        text: "拖动调整位置"
                        font.pixelSize: 11
                        color: "#6B7280"
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                    }
                }

                MouseArea {
                    id: dragArea
                    anchors.fill: parent
                    property real pressParentX
                    property real pressParentY
                    property real startOX
                    property real startOY

                    onPressed: {
                        var pt = dragArea.mapToItem(root.parent, mouseX, mouseY)
                        pressParentX = pt.x
                        pressParentY = pt.y
                        startOX = root.dragOffsetX
                        startOY = root.dragOffsetY
                    }
                    onPositionChanged: {
                        if (!pressed || !root.parent)
                            return
                        var pt = dragArea.mapToItem(root.parent, mouseX, mouseY)
                        root.dragOffsetX = startOX + (pt.x - pressParentX)
                        root.dragOffsetY = startOY - (pt.y - pressParentY)
                        root.clampDrag()
                    }
                    onReleased: root.clampDrag()
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 6
                Label {
                    text: "英文 / 数字（中文可粘贴）"
                    font.pixelSize: 11
                    color: "#6B7280"
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }
                ToolButton {
                    text: "完成"
                    font.pixelSize: 13
                    font.bold: true
                    focusPolicy: Qt.NoFocus
                    Layout.preferredWidth: 56
                    background: Rectangle {
                        radius: 8
                        color: parent.pressed ? "#E5E7EB" : "#FFFFFF"
                        border.color: "#D1D5DB"
                        border.width: 1
                    }
                    onClicked: {
                        if (root.target)
                            root.target.focus = false
                        root.hideKeyboard()
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 5
                Repeater {
                    model: ["1", "2", "3", "4", "5", "6", "7", "8", "9", "0"]
                    delegate: ToolButton {
                        text: modelData
                        font.pixelSize: 14
                        focusPolicy: Qt.NoFocus
                        Layout.fillWidth: true
                        implicitHeight: 36
                        background: Rectangle {
                            radius: 8
                            color: parent.pressed ? "#E5E7EB" : "#FFFFFF"
                            border.color: "#D1D5DB"
                            border.width: 1
                        }
                        onClicked: root.appendChar(modelData)
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 5
                Repeater {
                    model: root.shiftUpper
                           ? ["Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P"]
                           : ["q", "w", "e", "r", "t", "y", "u", "i", "o", "p"]
                    delegate: ToolButton {
                        text: modelData
                        font.pixelSize: 14
                        focusPolicy: Qt.NoFocus
                        Layout.fillWidth: true
                        implicitHeight: 36
                        background: Rectangle {
                            radius: 8
                            color: parent.pressed ? "#E5E7EB" : "#FFFFFF"
                            border.color: "#D1D5DB"
                            border.width: 1
                        }
                        onClicked: root.appendChar(modelData)
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 5
                ToolButton {
                    text: root.shiftUpper ? "小写" : "大写"
                    font.pixelSize: 12
                    focusPolicy: Qt.NoFocus
                    Layout.preferredWidth: 52
                    background: Rectangle {
                        radius: 8
                        color: parent.pressed ? "#E5E7EB" : "#FFFFFF"
                        border.color: "#D1D5DB"
                        border.width: 1
                    }
                    onClicked: {
                        root.shiftUpper = !root.shiftUpper
                        Qt.callLater(function () {
                            if (root.target)
                                root.target.forceActiveFocus()
                        })
                    }
                }
                Repeater {
                    model: root.shiftUpper
                           ? ["A", "S", "D", "F", "G", "H", "J", "K", "L"]
                           : ["a", "s", "d", "f", "g", "h", "j", "k", "l"]
                    delegate: ToolButton {
                        text: modelData
                        font.pixelSize: 14
                        focusPolicy: Qt.NoFocus
                        Layout.fillWidth: true
                        implicitHeight: 36
                        background: Rectangle {
                            radius: 8
                            color: parent.pressed ? "#E5E7EB" : "#FFFFFF"
                            border.color: "#D1D5DB"
                            border.width: 1
                        }
                        onClicked: root.appendChar(modelData)
                    }
                }
                ToolButton {
                    text: "⌫"
                    font.pixelSize: 16
                    focusPolicy: Qt.NoFocus
                    Layout.preferredWidth: 44
                    background: Rectangle {
                        radius: 8
                        color: parent.pressed ? "#E5E7EB" : "#FFFFFF"
                        border.color: "#D1D5DB"
                        border.width: 1
                    }
                    onClicked: root.backspace()
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 5
                Repeater {
                    model: root.shiftUpper
                           ? ["Z", "X", "C", "V", "B", "N", "M"]
                           : ["z", "x", "c", "v", "b", "n", "m"]
                    delegate: ToolButton {
                        text: modelData
                        font.pixelSize: 14
                        focusPolicy: Qt.NoFocus
                        Layout.fillWidth: true
                        implicitHeight: 36
                        background: Rectangle {
                            radius: 8
                            color: parent.pressed ? "#E5E7EB" : "#FFFFFF"
                            border.color: "#D1D5DB"
                            border.width: 1
                        }
                        onClicked: root.appendChar(modelData)
                    }
                }
                ToolButton {
                    text: "空格"
                    font.pixelSize: 12
                    focusPolicy: Qt.NoFocus
                    Layout.fillWidth: true
                    background: Rectangle {
                        radius: 8
                        color: parent.pressed ? "#E5E7EB" : "#FFFFFF"
                        border.color: "#D1D5DB"
                        border.width: 1
                    }
                    onClicked: root.appendChar(" ")
                }
            }
        }
    }
}
