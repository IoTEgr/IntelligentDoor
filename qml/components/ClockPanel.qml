// ClockPanel.qml
// 时间/日期显示面板 — 使用 NtpService 获取精准网络时间

import QtQuick 2.15

Item {
    id: root

    /// 时间+日期约占卡片可用高度 ~90%
    readonly property real slotH: parent.height > 0 ? parent.height : 200
    readonly property real slotW: parent.width > 0 ? parent.width : 400
    readonly property int timePx: Math.max(26, Math.min(52, Math.floor(slotH * 0.30)))
    readonly property int datePx: Math.max(13, Math.min(22, Math.floor(slotH * 0.11)))
    readonly property int ntpPx: Math.max(9, Math.floor(slotH * 0.048))

    // NTP 同步状态指示点（右上角）
    Rectangle {
        id: syncDot
        anchors { right: parent.right; top: parent.top; margins: 12 }
        width: Math.max(8, Math.floor(slotH * 0.04))
        height: width
        radius: width / 2
        color: NtpService.synced ? "#34C759" : "#FF9500"

        MouseArea {
            anchors.fill: parent
            onClicked: NtpService.syncNow()
        }

        SequentialAnimation on opacity {
            running: !NtpService.synced
            loops: Animation.Infinite
            NumberAnimation { to: 0.3; duration: 800 }
            NumberAnimation { to: 1.0; duration: 800 }
        }
    }

    Text {
        id: syncLabel
        anchors { right: syncDot.left; rightMargin: 4; verticalCenter: syncDot.verticalCenter }
        text: NtpService.synced ? "NTP" : "同步中"
        font.pixelSize: root.ntpPx
        color: "#7A8499"
    }

    Column {
        anchors.centerIn: parent
        width: Math.min(slotW * 0.92, slotW - 24)
        spacing: Math.max(4, Math.floor(slotH * 0.028))

        Text {
            id: timeText
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            text: NtpService.currentTime
            font { pixelSize: root.timePx; bold: true; letterSpacing: 1 }
            color: "#1A1D23"
        }

        Text {
            id: dateText
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            text: NtpService.currentDate + "  " + NtpService.weekday
            font.pixelSize: root.datePx
            color: "#7A8499"
            wrapMode: Text.WordWrap
            maximumLineCount: 2
        }
    }
}
