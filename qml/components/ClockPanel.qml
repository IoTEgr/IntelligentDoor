// ClockPanel.qml
// 时间/日期显示面板
pragma ComponentBehavior: Bound

import QtQuick

Item {
    id: root
    Text {
        id: timeText
        anchors { horizontalCenter: parent.horizontalCenter; top: parent.top; topMargin: 24 }
        text: Qt.formatTime(new Date(), "hh:mm:ss")
        font { pixelSize: 44; bold: true; family: "PingFang SC"; letterSpacing: 2 }
        color: "#1A1D23"
    }

    Text {
        id: dateText
        anchors { horizontalCenter: parent.horizontalCenter; top: timeText.bottom; topMargin: 6 }
        text: Qt.formatDate(new Date(), "yyyy年MM月dd日") + "  " + root.weekday()
        font { pixelSize: 13; family: "PingFang SC" }
        color: "#7A8499"
    }

    Timer {
        interval: 1000; running: true; repeat: true
        onTriggered: {
            timeText.text = Qt.formatTime(new Date(), "hh:mm:ss")
            dateText.text = Qt.formatDate(new Date(), "yyyy年MM月dd日") + "  " + root.weekday()
        }
    }

    function weekday(): string {
        const days = ["星期日","星期一","星期二","星期三","星期四","星期五","星期六"]
        return days[new Date().getDay()]
    }
}
