// StatusBar.qml
// 底部状态消息栏 — 显示系统提示、操作结果

import QtQuick 2.15

Rectangle {
    id: root
    height: 32
    color: "#1A1D23"
    radius: 0

    property alias text: msgText.text
    property color textColor: "#FFFFFF"

    function showMessage(message, isError) {
        msgText.text = message
        msgText.color = isError ? "#FF3B30" : root.textColor
        showAnim.start()
        autoHide.restart()
    }

    function showInfo(message) {
        showMessage(message, false)
    }

    function showError(message) {
        showMessage(message, true)
    }

    opacity: 0

    OpacityAnimator {
        id: showAnim
        target: root
        from: 0; to: 1; duration: 200
    }

    Timer {
        id: autoHide
        interval: 4000
        onTriggered: {
            hideAnim.start()
        }
    }

    OpacityAnimator {
        id: hideAnim
        target: root
        from: 1; to: 0; duration: 300
    }

    Text {
        id: msgText
        anchors.centerIn: parent
        text: ""
        font.pixelSize: 15
        color: root.textColor
    }

    // 网络状态指示
    Row {
        anchors { right: parent.right; verticalCenter: parent.verticalCenter; rightMargin: 12 }
        spacing: 6

        Rectangle {
            width: 6; height: 6; radius: 3
            color: "#34C759" // 简化：总是显示在线
        }

        Text {
            text: "在线"
            font.pixelSize: 13
            color: "#7A8499"
        }
    }
}
