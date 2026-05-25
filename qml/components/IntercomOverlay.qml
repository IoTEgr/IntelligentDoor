// IntercomOverlay.qml
// 对讲/视频电话弹窗 — 覆盖在左侧摄像头区域

import QtQuick 2.15

Rectangle {
    id: root
    color: "#F0000000"
    radius: 18
    visible: false

    property string iconBase: "qrc:/qml/assets/icons/"

    // 状态: idle / calling / incoming / inCall
    property string callState: "idle"

    signal closed()
    signal callRequested()
    signal acceptRequested()
    signal rejectRequested()
    signal hangUpRequested()

    opacity: 0
    scale:   1.0
    enabled: false

    Behavior on opacity { NumberAnimation { duration: 180; easing.type: Easing.InOutQuad } }
    NumberAnimation { id: scaleAnim; target: root; property: "scale"; from: 0.88; to: 1.0; duration: 220; easing.type: Easing.OutBack }
    Timer { id: hideTimer; interval: 200; onTriggered: root.closed() }

    property int callSeconds: 0
    Timer { id: callTimer; interval: 1000; repeat: true; onTriggered: root.callSeconds++ }

    function _doShow() {
        if (!root.visible) root.visible = true
        root.enabled = true
        root.scale = 0.88
        scaleAnim.restart()
        root.opacity = 1
    }

    function showCalling() {
        root.callState = "calling"
        _doShow()
    }

    function showIncoming(from) {
        root.callState = "incoming"
        callerText.text = "来电: " + from
        _doShow()
    }

    function showInCall() {
        root.callState = "inCall"
        if (root.opacity < 0.5) _doShow()
    }

    function hide() {
        root.callState = "idle"
        root.enabled = false
        callTimer.stop()
        root.opacity = 0
        hideTimer.restart()
    }

    function startCallTimer() {
        callSeconds = 0
        callTimer.start()
    }

    function formatTime(secs) {
        let m = Math.floor(secs / 60)
        let s = secs % 60
        return (m < 10 ? "0" : "") + m + ":" + (s < 10 ? "0" : "") + s
    }

    Column {
        anchors.centerIn: parent
        spacing: 20

        // 来电信息
        Text {
            id: callerText
            anchors.horizontalCenter: parent.horizontalCenter
            text: {
                if (root.callState === "calling") return "呼叫中..."
                if (root.callState === "incoming") return "来电"
                if (root.callState === "inCall") return "通话中 " + root.formatTime(root.callSeconds)
                return ""
            }
            font { pixelSize: 20; family: "PingFang SC"; bold: true }
            color: "#FFFFFF"
        }

        // 电话图标
        Image {
            anchors.horizontalCenter: parent.horizontalCenter
            source: root.iconBase + "dianhua02.png"
            width: 64; height: 64
            fillMode: Image.PreserveAspectFit
            visible: root.callState !== "inCall"

            // 呼叫中抖动动画
            SequentialAnimation on rotation {
                running: root.callState === "calling"
                loops: Animation.Infinite
                NumberAnimation { to: 15; duration: 100 }
                NumberAnimation { to: -15; duration: 200 }
                NumberAnimation { to: 0; duration: 100 }
                PauseAnimation { duration: 400 }
            }
        }

        // 通话时长
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            text: root.formatTime(root.callSeconds)
            font { pixelSize: 32; family: "Courier New"; bold: true }
            color: "#34C759"
            visible: root.callState === "inCall"
        }

        // 操作按钮
        Row {
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: 32

            // 接听 / 呼叫（来电时显示接听，idle 时显示呼叫）
            Rectangle {
                width: 56; height: 56; radius: 28
                color: "#34C759"
                visible: root.callState === "incoming"

                Image {
                    anchors.centerIn: parent
                    source: root.iconBase + "dianhua01.png"
                    width: 28; height: 28
                    fillMode: Image.PreserveAspectFit
                }
                MouseArea {
                    anchors.fill: parent
                    onClicked: root.acceptRequested()
                }
            }

            // 挂断 / 拒接
            Rectangle {
                width: 56; height: 56; radius: 28
                color: "#FF3B30"

                Image {
                    anchors.centerIn: parent
                    source: root.iconBase + "calloff.png"
                    width: 28; height: 28
                    fillMode: Image.PreserveAspectFit
                }
                MouseArea {
                    anchors.fill: parent
                    onClicked: {
                        if (root.callState === "incoming")
                            root.rejectRequested()
                        else
                            root.hangUpRequested()
                    }
                }
            }
        }
    }

    MouseArea { anchors.fill: parent; z: -1 }  // 防止穿透，不关闭
}
