// CameraPanel.qml
// 左侧摄像头画面组件（树莓派 RTSP / 本地占位）
pragma ComponentBehavior: Bound

import QtQuick

Item {
    id: root

    // ── 公开属性 ──────────────────────────────────────────
    // 连接树莓派摄像头时将 streamUrl 改为实际 RTSP 地址
    // 例如: "rtsp://192.168.1.100:8554/stream"
    property string streamUrl:   ""
    property bool   isConnected: false

    // ── 占位背景 ──────────────────────────────────────────
    Rectangle {
        id:           placeholder
        anchors.fill: parent
        color:        "#0D1117"
        radius:       0        // 由外层 CardContainer 控制圆角

        // 扫描线动效（模拟监控感）
        Rectangle {
            id:       scanLine
            width:    parent.width
            height:   2
            color:    "#2080FF"
            opacity:  0.35
            y:        0

            SequentialAnimation on y {
                running: !root.isConnected
                loops:   Animation.Infinite
                NumberAnimation { to: placeholder.height; duration: 2800; easing.type: Easing.InOutSine }
                NumberAnimation { to: 0;                  duration: 0   }
            }
        }

        // 网格线（摄像头质感）
        Canvas {
            anchors.fill: parent
            opacity:      0.06
            onPaint: {
                const ctx  = getContext("2d")
                const step = 32
                ctx.strokeStyle = "#FFFFFF"
                ctx.lineWidth   = 0.5
                for (let x = 0; x <= width; x += step) {
                    ctx.beginPath(); ctx.moveTo(x, 0); ctx.lineTo(x, height); ctx.stroke()
                }
                for (let y = 0; y <= height; y += step) {
                    ctx.beginPath(); ctx.moveTo(0, y); ctx.lineTo(width, y); ctx.stroke()
                }
            }
        }

        // 摄像头图标
        Column {
            anchors.centerIn: parent
            spacing:          12
            visible:          !root.isConnected

            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                text:       "📷"
                font.pixelSize: 48
            }

            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                text:       root.streamUrl === "" ? "摄像头未配置" : "连接中..."
                color:      "#7A8BA0"
                font.pixelSize: 13
                font.family:    "PingFang SC"
            }

            // 连接状态指示点
            Row {
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: 5
                Repeater {
                    model: 3
                    Rectangle {
                        id:    dotItem
                        required property int index

                        width:   6; height: 6; radius: 3
                        color:   "#2080FF"
                        opacity: 0.3

                        SequentialAnimation on opacity {
                            running: !root.isConnected
                            loops:   Animation.Infinite
                            PauseAnimation        { duration: dotItem.index * 300 }
                            NumberAnimation       { to: 1.0; duration: 400 }
                            NumberAnimation       { to: 0.3; duration: 400 }
                        }
                    }
                }
            }
        }
    }

    // ── REC 角标 ──────────────────────────────────────────
    Row {
        anchors {
            top:    parent.top
            left:   parent.left
            margins: 12
        }
        spacing: 6
        visible: root.isConnected

        Rectangle {
            width: 8; height: 8; radius: 4
            color: "#FF3B30"
            SequentialAnimation on opacity {
                running: root.isConnected; loops: Animation.Infinite
                NumberAnimation { to: 0; duration: 600 }
                NumberAnimation { to: 1; duration: 600 }
            }
        }
        Text { text: "REC"; color: "#FF3B30"; font.pixelSize: 11; font.bold: true }
    }

    // ── 时间戳水印 ────────────────────────────────────────
    Text {
        anchors {
            bottom:       parent.bottom
            left:         parent.left
            margins:      10
        }
        text:         Qt.formatDateTime(new Date(), "yyyy-MM-dd  hh:mm:ss")
        color:        "#80FFFFFF"
        font.pixelSize: 10
        font.family:    "Courier New"

        Timer {
            interval: 1000; running: true; repeat: true
            onTriggered: parent.text = Qt.formatDateTime(new Date(), "yyyy-MM-dd  hh:mm:ss")
        }
    }
}
