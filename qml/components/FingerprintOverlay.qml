// FingerprintOverlay.qml
// 指纹识别弹窗 — 覆盖在按钮区域上方

import QtQuick 2.15

Rectangle {
    id: root
    color: "#E0FFFFFF"
    radius: 18
    visible: false

    property string iconBase: "qrc:/qml/assets/icons/"
    property bool isEnrolling: false  // true=录入模式, false=验证模式

    signal closed()
    signal verifyRequested()
    signal enrollRequested(int fingerId)

    function show(enrollMode) {
        root.isEnrolling = enrollMode
        if (!root.visible) root.visible = true
        root.enabled = true
        statusText.text = enrollMode ? "请将手指放在传感器上 (录入)" : "请将手指放在传感器上"
        statusText.color = "#1A1D23"
        root.scale = 0.88
        scaleAnim.restart()
        root.opacity = 1
    }

    function hide() {
        if (FingerprintService.enrolling)
            FingerprintService.cancelEnroll()
        if (FingerprintService.verifying)
            FingerprintService.cancelVerify()
        root.enabled = false
        root.opacity = 0
        hideTimer.restart()
    }

    function updateStatus(text) {
        statusText.text = text
    }

    function showSuccess(message) {
        statusText.text = message
        statusText.color = "#34C759"
        successTimer.start()
    }

    function showError(message) {
        statusText.text = message
        statusText.color = "#FF3B30"
    }

    opacity: 0
    scale:   1.0
    enabled: false

    Behavior on opacity { NumberAnimation { duration: 180; easing.type: Easing.InOutQuad } }
    NumberAnimation { id: scaleAnim; target: root; property: "scale"; from: 0.88; to: 1.0; duration: 220; easing.type: Easing.OutBack }

    Timer { id: hideTimer;    interval: 200; onTriggered: root.closed() }
    Timer { id: successTimer; interval: 1500; onTriggered: root.hide() }

    // ── 内容 ──────────────────────────────────────────────
    Column {
        anchors.centerIn: parent
        spacing: 20

        // 指纹图标
        Image {
            anchors.horizontalCenter: parent.horizontalCenter
            source: root.iconBase + "finger256.png"
            width: 80; height: 80
            fillMode: Image.PreserveAspectFit

            // 脉冲动画
            SequentialAnimation on scale {
                running: root.visible
                loops: Animation.Infinite
                NumberAnimation { to: 1.1; duration: 800; easing.type: Easing.InOutSine }
                NumberAnimation { to: 1.0; duration: 800; easing.type: Easing.InOutSine }
            }
        }

        // 状态文字
        Text {
            id: statusText
            anchors.horizontalCenter: parent.horizontalCenter
            text: "请将手指放在传感器上"
            font.pixelSize: 18
            color: "#1A1D23"
            horizontalAlignment: Text.AlignHCenter
        }

        // 进度指示
        Row {
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: 8
            visible: root.isEnrolling

            Repeater {
                model: 2
                Rectangle {
                    id: stepDot
                    property int index: model.index
                    width: 12; height: 12; radius: 6
                    color: FingerprintService.enrollStep > stepDot.index ? "#2563EB" : "#D1D5DB"
                    border.color: "#2563EB"; border.width: 1
                }
            }
        }

        // 取消按钮
        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter
            width: 100; height: 36; radius: 18
            color: "#FF3B30"

            Text {
                anchors.centerIn: parent
                text: "取消"
                color: "#FFFFFF"
                font { pixelSize: 17; bold: true }
            }

            MouseArea {
                anchors.fill: parent
                onClicked: root.hide()
            }
        }
    }

    // 点击背景关闭
    MouseArea {
        anchors.fill: parent
        z: -1
        onClicked: root.hide()
    }
}
