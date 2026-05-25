// FaceOverlay.qml
// 人脸识别弹窗 — 覆盖在按钮区域

import QtQuick 2.15

Rectangle {
    id: root
    color: "#E0FFFFFF"
    radius: 18
    visible: false

    property string iconBase: "qrc:/qml/assets/icons/"
    property bool isEnrolling: false
    /// 成功关窗流程中：onClosed 勿再 cancel 识别/录入
    property bool suppressCancelOnClose: false
    /// 仅用户点「取消」时为 true；hideTimer 误触发时为 false
    property bool userInitiatedClose: false

    signal closed()
    signal verifyRequested()
    signal enrollRequested(int faceId)

    function resetPendingTimers() {
        hideTimer.stop()
        successTimer.stop()
    }

    function show(enrollMode) {
        resetPendingTimers()
        root.suppressCancelOnClose = false
        root.isEnrolling = enrollMode
        if (!root.visible)
            root.visible = true
        root.enabled = true
        successIcon.visible = false
        statusText.text = enrollMode ? "请面对摄像头 (录入人脸)" : "请面对摄像头"
        statusText.color = "#1A1D23"
        root.scale = 0.88
        scaleAnim.restart()
        root.opacity = 1
    }

    function requestCancel() {
        root.userInitiatedClose = true
        root.hide()
    }

    function hide() {
        if (root.isEnrolling && !root.userInitiatedClose && !root.suppressCancelOnClose) {
            console.log("[FaceOverlay] hide() blocked during enroll (not user cancel)")
            return
        }
        root.enabled = false
        root.opacity = 0
        hideTimer.restart()
    }

    function dismissAfterSuccess() {
        root.suppressCancelOnClose = true
        root.hide()
    }

    /// 录入收尾：不依赖 opacity，强制关窗（避免 visible=true 且 opacity=0 仍挡住交互）
    function forceClose() {
        root.suppressCancelOnClose = true
        hideTimer.stop()
        successTimer.stop()
        scaleAnim.stop()
        successIcon.visible = false
        root.isEnrolling = false
        root.enabled = false
        root.visible = false
        root.opacity = 0
        root.scale = 1
        root.suppressCancelOnClose = false
    }

    function updateStatus(text) {
        statusText.text = text
    }

    function setEnrollProgress(current, total) {
        if (!root.isEnrolling || total <= 0)
            return
        enrollProgress.width = (current / total) * enrollProgress.parent.width
    }

    /// autoHide=false 时仅更新 UI，不自动关窗（人脸录入成功由 HomePage 统一关窗）
    function showSuccess(message, autoHide) {
        statusText.text = message
        statusText.color = "#34C759"
        successIcon.visible = true
        if (autoHide !== false)
            successTimer.start()
    }

    function showError(message) {
        statusText.text = message
        statusText.color = "#FF3B30"
    }

    opacity: 0
    scale:   1.0
    enabled: false

    // opacity 用 Behavior 平滑淡入/淡出
    Behavior on opacity { NumberAnimation { duration: 180; easing.type: Easing.InOutQuad } }
    // scale 只在入场时执行（出场仅靠 opacity）
    NumberAnimation { id: scaleAnim; target: root; property: "scale"; from: 0.88; to: 1.0; duration: 220; easing.type: Easing.OutBack }

    // hide() 淡出结束后才 emit closed()
    Timer { id: hideTimer;    interval: 200; onTriggered: root.closed() }
    Timer { id: successTimer; interval: 1500; onTriggered: root.hide() }

    Column {
        anchors.centerIn: parent
        spacing: 16

        // 人脸图标
        Item {
            anchors.horizontalCenter: parent.horizontalCenter
            width: 90; height: 90

            Image {
                id: faceIcon
                anchors.fill: parent
                source: root.iconBase + "face256.png"
                fillMode: Image.PreserveAspectFit
            }

            // 扫描线动画
            Rectangle {
                id: faceScanLine
                width: parent.width
                height: 2
                color: "#2563EB"
                opacity: 0.6
                y: 0

                SequentialAnimation on y {
                    running: root.visible
                    loops: Animation.Infinite
                    NumberAnimation { to: 88; duration: 1500; easing.type: Easing.InOutSine }
                    NumberAnimation { to: 0;  duration: 0 }
                }
            }

            // 成功图标
            Text {
                id: successIcon
                anchors.centerIn: parent
                text: "✓"
                font.pixelSize: 48
                color: "#34C759"
                visible: false
            }
        }

        // 状态文字
        Text {
            id: statusText
            anchors.horizontalCenter: parent.horizontalCenter
            text: "请面对摄像头"
            font.pixelSize: 18
            color: "#1A1D23"
            horizontalAlignment: Text.AlignHCenter
            width: root.width - 40
            wrapMode: Text.WordWrap
        }

        // 进度条（录入模式）
        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter
            width: 150; height: 4; radius: 2
            color: "#E5E7EB"
            visible: root.isEnrolling

            Rectangle {
                id: enrollProgress
                width: 0; height: parent.height; radius: 2
                color: "#2563EB"

                Behavior on width { NumberAnimation { duration: 200 } }
            }
        }

        // 取消按钮
        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter
            width: 100; height: 36; radius: 18
            color: "#FF3B30"
            Text {
                anchors.centerIn: parent
                text: "取消"; color: "#FFFFFF"
                font { pixelSize: 17; bold: true }
            }
            MouseArea { anchors.fill: parent; onClicked: root.requestCancel() }
        }
    }

    MouseArea {
        anchors.fill: parent
        z: -1
        enabled: !root.isEnrolling
        onClicked: root.requestCancel()
    }
}
