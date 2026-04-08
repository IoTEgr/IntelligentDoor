// ButtonPanel.qml
// 6宫格功能按钮面板
pragma ComponentBehavior: Bound

import QtQuick

Item {
    id: root

    // 图标资源路径前缀
    property string iconBase: "qrc:/qt/qml/SmartHomePanel/qml/assets/icons/"

    ListModel {
        id: buttonModel
        ListElement { btnLabel: "电话"; icon1: "dianhua01.png";   icon2: "dianhua02.png"   }
        ListElement { btnLabel: "人脸"; icon1: "renlian01.png";   icon2: "renlian02.png"   }
        ListElement { btnLabel: "指纹"; icon1: "newzhiwen01.png"; icon2: "newzhiwen02.png" }
        ListElement { btnLabel: "密码"; icon1: "mima01.png";      icon2: "mima02.png"      }
        ListElement { btnLabel: "用户"; icon1: "useradd01.png";   icon2: "useradd02.png"   }
        ListElement { btnLabel: "关机"; icon1: "guanji01.png";    icon2: "guanji02.png"    }
    }

    Text {
        id: sectionTitle
        anchors { top: parent.top; left: parent.left; topMargin: 14; leftMargin: 16 }
        text: "功能操作"; color: "#7A8499"
        font { pixelSize: 11; family: "PingFang SC"; letterSpacing: 1.5 }
    }

    Rectangle {
        id: divider
        anchors {
            top: sectionTitle.bottom; topMargin: 8
            left: parent.left; right: parent.right
            leftMargin: 16; rightMargin: 16
        }
        height: 1; color: "#EEF0F5"
    }

    Grid {
        id: btnGrid
        anchors {
            top: divider.bottom; bottom: parent.bottom
            left: parent.left; right: parent.right
            margins: 8; topMargin: 12
        }
        columns: 3; rows: 2
        columnSpacing: 0; rowSpacing: 0

        Repeater {
            model: buttonModel
            Item {
                id:    btnDelegate
                required property string btnLabel
                required property string icon1
                required property string icon2

                width:  btnGrid.width  / 3
                height: btnGrid.height / 2

                ActionButton {
                    anchors.centerIn: parent
                    iconSize:    Math.min(parent.width, parent.height) * 0.42
                    defaultIcon: root.iconBase + btnDelegate.icon1
                    pressedIcon: root.iconBase + btnDelegate.icon2
                    label:       btnDelegate.btnLabel
                    labelColor:  "#1A1D23"
                    onClicked:   console.log("[Button]", btnDelegate.btnLabel, "clicked")
                }
            }
        }
    }
}
