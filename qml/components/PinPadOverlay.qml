// PinPadOverlay.qml
// 数字密码键盘弹窗 — 覆盖按钮区域

import QtQuick 2.15

Rectangle {
    id: root
    color: "#F0FFFFFF"
    radius: 18
    visible: false

    property string enteredPin: ""
    property int maxLength: 6
    property string audioBase: "qrc:/qml/assets/audio/"

    signal closed()
    signal pinSubmitted(string pin)

    function show() {
        root.enteredPin = ""
        if (!root.visible) root.visible = true
        root.enabled = true
        statusText.text = "请输入密码"
        statusText.color = "#1A1D23"
        root.scale = 0.88
        scaleAnim.restart()
        root.opacity = 1
    }

    function hide() {
        root.enabled = false
        root.enteredPin = ""
        root.opacity = 0
        hideTimer.restart()
    }

    function showSuccess(message) {
        statusText.text = message
        statusText.color = "#34C759"
        successTimer.start()
    }

    function showError(message) {
        statusText.text = message
        statusText.color = "#FF3B30"
        root.enteredPin = ""
    }

    opacity: 0
    scale:   1.0
    enabled: false

    Behavior on opacity { NumberAnimation { duration: 180; easing.type: Easing.InOutQuad } }
    NumberAnimation { id: scaleAnim; target: root; property: "scale"; from: 0.88; to: 1.0; duration: 220; easing.type: Easing.OutBack }

    Timer { id: hideTimer;    interval: 200; onTriggered: root.closed() }
    Timer { id: successTimer; interval: 1500; onTriggered: root.hide() }

    Column {
        anchors.centerIn: parent
        spacing: 12
        width: parent.width - 32

        // 标题
        Text {
            id: statusText
            anchors.horizontalCenter: parent.horizontalCenter
            text: "请输入密码"
            font { pixelSize: 20; bold: true }
            color: "#1A1D23"
        }

        // 密码圆点显示
        Row {
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: 12

            Repeater {
                model: root.maxLength
                Rectangle {
                    id: pinDot
                    property int index: model.index
                    width: 14; height: 14; radius: 7
                    border.color: "#2563EB"; border.width: 1.5
                    color: pinDot.index < root.enteredPin.length ? "#2563EB" : "transparent"

                    Behavior on color { ColorAnimation { duration: 100 } }
                }
            }
        }

        // 数字键盘 3x4 网格
        Grid {
            anchors.horizontalCenter: parent.horizontalCenter
            columns: 3
            columnSpacing: 8
            rowSpacing: 8

            Repeater {
                model: ["1","2","3","4","5","6","7","8","9","←","0","✓"]

                Rectangle {
                    id: keyBtn
                    property string modelData: model.modelData
                    property int index: model.index

                    width: Math.min((root.width - 80) / 3, 72)
                    height: width * 0.65
                    radius: 10
                    color: keyMa.pressed ? "#E5E7EB" : "#FFFFFF"
                    border.color: "#D1D5DB"; border.width: 1

                    Behavior on color { ColorAnimation { duration: 80 } }

                    Text {
                        anchors.centerIn: parent
                        text: keyBtn.modelData
                        font {
                            pixelSize: keyBtn.modelData === "←" || keyBtn.modelData === "✓" ? 22 : 26
                            bold: keyBtn.modelData === "✓"
                        }
                        color: keyBtn.modelData === "✓" ? "#2563EB"
                             : keyBtn.modelData === "←" ? "#FF3B30"
                             : "#1A1D23"
                    }

                    MouseArea {
                        id: keyMa
                        anchors.fill: parent
                        onClicked: {
                            if (keyBtn.modelData === "←") {
                                if (root.enteredPin.length > 0)
                                    root.enteredPin = root.enteredPin.substring(0, root.enteredPin.length - 1)
                            } else if (keyBtn.modelData === "✓") {
                                if (root.enteredPin.length >= 4)
                                    root.pinSubmitted(root.enteredPin)
                            } else {
                                if (root.enteredPin.length < root.maxLength)
                                    root.enteredPin += keyBtn.modelData
                            }
                        }
                    }
                }
            }
        }

        // 取消按钮
        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter
            width: 100; height: 32; radius: 16
            color: "#FF3B30"
            Text {
                anchors.centerIn: parent
                text: "取消"; color: "#FFFFFF"
                font { pixelSize: 16; bold: true }
            }
            MouseArea { anchors.fill: parent; onClicked: root.hide() }
        }
    }

    // 点击背景关闭
    MouseArea { anchors.fill: parent; z: -1; onClicked: root.hide() }
}
