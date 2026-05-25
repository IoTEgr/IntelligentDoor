// DynamicIslandToast.qml — 顶部胶囊气泡（浅色主题），宽度随文案变化，水平居中
import QtQuick 2.15

Item {
    id: root

    /// 父级一般为 rotatedRoot，用于限制最大宽度并整体居中
    readonly property real maxPillW: parent && parent.width > 0 ? parent.width - 28 : 600

    implicitWidth: pill.width
    implicitHeight: pill.height

    readonly property real textPadH: 40
    readonly property real chromeW: accent.width + row.spacing + textPadH

    /// positive: true 偏成功/中性，false 偏告警
    function show(text, positive, durationMs) {
        msgText.text = text
        var ok = positive !== false
        accent.color = ok ? "#34C759" : "#FF3B30"
        glyph.text = ok ? "✓" : "!"
        glyph.color = "#FFFFFF"

        function applyPillWidth() {
            var cap = root.maxPillW - chromeW
            var tw = Math.max(msgMetrics.width, msgText.contentWidth, text.length * 15)
            tw = Math.min(Math.max(tw, 1), cap)
            msgClip.width = tw
            pill.width = Math.min(Math.max(chromeW + tw, 112), root.maxPillW)
        }
        applyPillWidth()
        Qt.callLater(applyPillWidth)

        animOut.stop()
        animIn.stop()
        root.opacity = 0
        root.scale = 0.92
        animIn.start()

        hideTimer.interval = durationMs !== undefined ? durationMs : 2400
        hideTimer.restart()
    }

    opacity: 0
    scale: 0.92
    visible: opacity > 0.02 || animIn.running || animOut.running

    ParallelAnimation {
        id: animIn
        NumberAnimation {
            target: root
            property: "opacity"
            to: 1
            duration: 320
            easing.type: Easing.OutCubic
        }
        NumberAnimation {
            target: root
            property: "scale"
            to: 1
            duration: 440
            easing.type: Easing.OutBack
            easing.overshoot: 1.08
        }
    }

    SequentialAnimation {
        id: animOut
        ParallelAnimation {
            NumberAnimation {
                target: root
                property: "opacity"
                to: 0
                duration: 260
                easing.type: Easing.InCubic
            }
            NumberAnimation {
                target: root
                property: "scale"
                to: 0.94
                duration: 260
                easing.type: Easing.InCubic
            }
        }
    }

    Timer {
        id: hideTimer
        repeat: false
        onTriggered: animOut.start()
    }

    Rectangle {
        id: pill
        height: 46
        radius: height / 2
        color: "#FFFFFF"
        border.width: 1
        border.color: "#E5E5EA"
        width: Math.min(Math.max(chromeW + msgClip.width, 112), root.maxPillW)

        Row {
            id: row
            anchors.centerIn: parent
            spacing: 10

            Rectangle {
                id: accent
                width: 26
                height: 26
                radius: 13
                color: "#34C759"

                Text {
                    id: glyph
                    anchors.centerIn: parent
                    text: "✓"
                    color: "#FFFFFF"
                    font.pixelSize: 14
                    font.bold: true
                }
            }

            /// 用 TextMetrics 量宽度，避免 Text.implicitWidth 与 Row 布局循环；兼容无 maximumWidth 的旧 Qt
            Item {
                id: msgClip
                readonly property real cap: Math.max(1, root.maxPillW - root.chromeW)
                implicitWidth: Math.min(Math.max(msgMetrics.width, 1), cap)
                implicitHeight: Math.max(msgMetrics.height, 22)
                width: implicitWidth
                height: implicitHeight

                TextMetrics {
                    id: msgMetrics
                    font: msgText.font
                    text: msgText.text
                }

                Text {
                    id: msgText
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width
                    text: ""
                    color: "#1C1C1E"
                    font.pixelSize: 14
                    font.bold: false
                    wrapMode: Text.NoWrap
                    maximumLineCount: 1
                    elide: Text.ElideRight
                    verticalAlignment: Text.AlignVCenter
                }
            }
        }
    }
}
