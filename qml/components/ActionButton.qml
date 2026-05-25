// ActionButton.qml
// 双状态图标按钮：defaultIcon(01) / pressedIcon(02)，支持铺满父项时内容居中

import QtQuick 2.15

Item {
    id: root

    property url defaultIcon
    property url pressedIcon
    property string label: ""
    property color labelColor: "#333333"
    property int iconSize: 48

    signal clicked()

    implicitWidth: iconSize + 16
    implicitHeight: iconSize + (label !== "" ? labelText.implicitHeight + 6 : 0) + 16

    states: [
        State {
            name: "pressed"
            when: mouseArea.pressed
            PropertyChanges {
                target: iconImage
                source: root.pressedIcon
            }
            PropertyChanges {
                target: buttonBg
                opacity: 0.12
            }
            PropertyChanges {
                target: root
                scale: 0.93
            }
        }
    ]

    transitions: Transition {
        ParallelAnimation {
            NumberAnimation {
                target: root
                property: "scale"
                duration: 100
                easing.type: Easing.InOutQuad
            }
            NumberAnimation {
                target: buttonBg
                property: "opacity"
                duration: 100
                easing.type: Easing.InOutQuad
            }
        }
    }

    Column {
        id: contentCol
        width: root.width > 0 ? root.width : implicitWidth
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.verticalCenter: parent.verticalCenter
        spacing: 4

        // 图标区占满单元格宽度，保证圆形图标在格子水平居中（Column 子项默认左对齐）
        Item {
            width: contentCol.width
            height: root.iconSize + 16

            Item {
                width: root.iconSize + 16
                height: root.iconSize + 16
                anchors.horizontalCenter: parent.horizontalCenter

                Rectangle {
                    id: buttonBg
                    anchors.centerIn: parent
                    width: root.iconSize + 16
                    height: root.iconSize + 16
                    radius: width / 2
                    color: "#1A4A90D9"
                    opacity: 0
                    Behavior on opacity { NumberAnimation { duration: 150 } }
                }

                Image {
                    id: iconImage
                    anchors.centerIn: parent
                    width: root.iconSize
                    height: root.iconSize
                    source: root.defaultIcon
                    fillMode: Image.PreserveAspectFit
                    smooth: true
                    mipmap: true
                    antialiasing: true
                }
            }
        }

        Text {
            id: labelText
            width: contentCol.width
            text: root.label
            color: root.labelColor
            font.pixelSize: Math.max(13, Math.round(Math.min(root.width, root.height) * 0.085))
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
            visible: root.label !== ""
        }
    }

    MouseArea {
        id: mouseArea
        anchors.fill: parent
        onClicked: root.clicked()
    }
}
