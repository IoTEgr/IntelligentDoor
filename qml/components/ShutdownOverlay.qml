// 关机确认覆盖层 — 显示确认/取消按钮，确认后在 RPi 上执行系统关机
import QtQuick 2.15

Item {
    id: root
    visible: false

    opacity: 0
    enabled: false

    Behavior on opacity { NumberAnimation { duration: 180; easing.type: Easing.InOutQuad } }

    // ── 公开方法 ──────────────────────────────────────────
    function show() {
        if (!root.visible) root.visible = true
        root.enabled = true
        root._executing = false
        countdownTimer.remaining = 30
        countdownTimer.restart()
        card.scale = 0.82
        slideIn.restart()
        root.opacity = 1
    }

    function hide() {
        root.enabled = false
        slideOut.restart()
    }

    // ── 内部状态 ──────────────────────────────────────────
    property bool _executing: false  // 已确认，正在执行关机

    // ── 遮罩背景 ─────────────────────────────────────────
    Rectangle {
        anchors.fill: parent
        color: "#CC000000"   // 半透明黑色
        // 点击遮罩区域（非弹窗区）取消
        MouseArea {
            anchors.fill: parent
            onClicked: {
                if (!root._executing) root.hide()
            }
        }
    }

    // ── 弹窗卡片 ─────────────────────────────────────────
    Rectangle {
        id: card
        anchors.centerIn: parent
        width:  320
        height: 260
        radius: 20
        color:  "#1C1E26"
        border.color: "#FF4757"
        border.width: 1.5

        // 顶部红色条
        Rectangle {
            anchors { top: parent.top; left: parent.left; right: parent.right }
            height: 6
            radius: 20
            color: "#FF4757"
            // 只让上圆角显示
            Rectangle {
                anchors { bottom: parent.bottom; left: parent.left; right: parent.right }
                height: parent.height / 2
                color: parent.color
            }
        }

        // 电源图标
        Item {
            id: iconArea
            anchors { top: parent.top; topMargin: 28; horizontalCenter: parent.horizontalCenter }
            width: 64; height: 64

            // 外圈脉冲
            Rectangle {
                id: pulse
                anchors.centerIn: parent
                width: 64; height: 64; radius: 32
                color: "transparent"
                border.color: "#FF4757"
                border.width: 1.5
                opacity: 0

                SequentialAnimation on opacity {
                    running: root.visible && !root._executing
                    loops: Animation.Infinite
                    NumberAnimation { to: 0.6; duration: 800; easing.type: Easing.OutQuad }
                    NumberAnimation { to: 0;   duration: 800; easing.type: Easing.InQuad }
                }
                NumberAnimation on width {
                    running: root.visible && !root._executing
                    loops: Animation.Infinite
                    from: 64; to: 88; duration: 1600; easing.type: Easing.OutQuad
                }
                NumberAnimation on height {
                    running: root.visible && !root._executing
                    loops: Animation.Infinite
                    from: 64; to: 88; duration: 1600; easing.type: Easing.OutQuad
                }
                NumberAnimation on radius {
                    running: root.visible && !root._executing
                    loops: Animation.Infinite
                    from: 32; to: 44; duration: 1600; easing.type: Easing.OutQuad
                }
            }

            // 电源圆圈
            Rectangle {
                anchors.centerIn: parent
                width: 52; height: 52; radius: 26
                color: "transparent"
                border.color: root._executing ? "#FFA500" : "#FF4757"
                border.width: 2.5

                Behavior on border.color {
                    ColorAnimation { duration: 300 }
                }

                // 电源竖线
                Rectangle {
                    anchors { top: parent.top; topMargin: 6; horizontalCenter: parent.horizontalCenter }
                    width: 3; height: 18; radius: 1.5
                    color: root._executing ? "#FFA500" : "#FF4757"
                    Behavior on color { ColorAnimation { duration: 300 } }
                }

                // 电源弧形（用旋转矩形模拟缺口）
                Rectangle {
                    anchors.centerIn: parent
                    width: parent.width - 8
                    height: parent.height - 8
                    radius: (parent.width - 8) / 2
                    color: "#1C1E26"  // 与背景同色，遮盖底部弧

                    // 只遮住顶部1/3，留出底部圆弧
                    Rectangle {
                        anchors { top: parent.top; left: parent.left; right: parent.right }
                        height: parent.height * 0.55
                        color: "#1C1E26"
                    }
                }
            }
        }

        // 主标题
        Text {
            id: titleText
            anchors { top: iconArea.bottom; topMargin: 14; horizontalCenter: parent.horizontalCenter }
            text: root._executing ? "正在关机..." : "确认关机？"
            color: "#FFFFFF"
            font { pixelSize: 22; weight: Font.Medium }
        }

        // 副标题/倒计时
        Text {
            id: subtitleText
            anchors { top: titleText.bottom; topMargin: 6; horizontalCenter: parent.horizontalCenter }
            text: root._executing
                  ? "设备即将断电，请稍候"
                  : (countdownTimer.remaining > 0
                     ? "将在 " + countdownTimer.remaining + " 秒后自动取消"
                     : "")
            color: "#8892A4"
            font.pixelSize: 14
        }

        // 按钮区
        Row {
            id: buttonRow
            anchors {
                bottom: parent.bottom; bottomMargin: 22
                horizontalCenter: parent.horizontalCenter
            }
            spacing: 16
            visible: !root._executing

            // 取消按钮
            Rectangle {
                width: 116; height: 40; radius: 10
                color: cancelMa.containsMouse ? "#2A2D38" : "#252830"
                border.color: "#3A3F4E"; border.width: 1

                Behavior on color { ColorAnimation { duration: 150 } }

                Text {
                    anchors.centerIn: parent
                    text: "取消"
                    color: "#A0AABB"
                    font.pixelSize: 17
                }
                MouseArea {
                    id: cancelMa
                    anchors.fill: parent
                    hoverEnabled: true
                    onClicked: root.hide()
                }
            }

            // 确认关机按钮
            Rectangle {
                width: 116; height: 40; radius: 10
                color: confirmMa.containsMouse ? "#FF6070" : "#FF4757"
                Behavior on color { ColorAnimation { duration: 150 } }

                Text {
                    anchors.centerIn: parent
                    text: "确认关机"
                    color: "#FFFFFF"
                    font { pixelSize: 17; weight: Font.Medium }
                }
                MouseArea {
                    id: confirmMa
                    anchors.fill: parent
                    hoverEnabled: true
                    onClicked: root.executeShutdown()
                }
            }
        }

        // 执行中旋转加载圈
        Item {
            anchors {
                bottom: parent.bottom; bottomMargin: 22
                horizontalCenter: parent.horizontalCenter
            }
            width: 36; height: 36
            visible: root._executing

            Rectangle {
                anchors.centerIn: parent
                width: 28; height: 28; radius: 14
                color: "transparent"
                border.color: "#FFA500"; border.width: 3
                // 用渐变盖住3/4弧
                Rectangle {
                    anchors { top: parent.top; left: parent.left }
                    width: parent.width / 2 + 1
                    height: parent.height / 2 + 1
                    color: "#1C1E26"
                }
            }

            RotationAnimator {
                target: parent
                running: root._executing
                from: 0; to: 360; duration: 900
                loops: Animation.Infinite
            }
        }
    }

    // ── 入场/出场动画 ────────────────────────────────────
    NumberAnimation {
        id: slideIn
        target: card
        property: "scale"
        from: 0.80; to: 1.0
        duration: 220
        easing.type: Easing.OutBack
        easing.overshoot: 1.2
    }

    SequentialAnimation {
        id: slideOut
        NumberAnimation {
            target: card; property: "scale"
            from: 1.0; to: 0.82
            duration: 160; easing.type: Easing.InCubic
        }
        ScriptAction { script: { root.opacity = 0; root._executing = false } }
    }

    // ── 倒计时（30秒无操作自动取消）────────────────────────
    Timer {
        id: countdownTimer
        property int remaining: 30
        interval: 1000
        repeat: true
        onTriggered: {
            remaining--
            if (remaining <= 0) {
                stop()
                root.hide()
            }
        }
    }

    // ── 关机执行逻辑 ─────────────────────────────────────
    function executeShutdown() {
        root._executing = true
        countdownTimer.stop()

        // 延迟 1.5 秒显示动画后执行关机
        shutdownDelay.start()
    }

    Timer {
        id: shutdownDelay
        interval: 1500
        repeat: false
        onTriggered: {
            console.log("[Shutdown] Executing system shutdown")
            // 目标板（RK3568 buildroot）以 root 直接运行，无需 sudo
            // 推荐方案：在 main.cpp 注册 ShutdownHelper QObject 调用 system("poweroff")
            // 此处先退出应用，由 systemd service 或启动脚本配合执行 poweroff
            shutdownProcess.start()
        }
    }

    Timer {
        id: shutdownProcess
        interval: 100
        repeat: false
        onTriggered: {
            Qt.quit()
        }
    }
}
