// ActionButton.qml
// 企业级双状态图标按钮：defaultIcon(01) / pressedIcon(02)
pragma ComponentBehavior: Bound

import QtQuick

Item {
    id: root

    // ── 公开属性 ──────────────────────────────────────────
    property url   defaultIcon          // 01 后缀图片
    property url   pressedIcon          // 02 后缀图片
    property string label:      ""
    property color labelColor:  "#333333"
    property int   iconSize:    48

    signal clicked()

    // ── 尺寸自适应 ────────────────────────────────────────
    implicitWidth:  iconSize + 16
    implicitHeight: iconSize + (label !== "" ? labelText.implicitHeight + 6 : 0) + 16

    // ── 状态 ──────────────────────────────────────────────
    states: [
        State {
            name: "pressed"
            when: mouseArea.pressed
            PropertyChanges {
                iconImage.source: root.pressedIcon
                buttonBg.opacity: 0.12
                root.scale:       0.93
            }
        }
    ]

    transitions: Transition {
        NumberAnimation { properties: "scale, opacity"; duration: 100; easing.type: Easing.InOutQuad }
    }

    // ── 背景高亮圆 ────────────────────────────────────────
    Rectangle {
        id:           buttonBg
        anchors {
            horizontalCenter: parent.horizontalCenter
            top:              parent.top
        }
        width:   root.iconSize + 16
        height:  root.iconSize + 16
        radius:  width / 2
        color:   "#1A4A90D9"
        opacity: 0
        Behavior on opacity { NumberAnimation { duration: 150 } }
    }

    // ── 图标 ──────────────────────────────────────────────
    Image {
        id: iconImage
        anchors {
            horizontalCenter: parent.horizontalCenter
            top:              buttonBg.top
            topMargin:        8
        }
        width:            root.iconSize
        height:           root.iconSize
        source:           root.defaultIcon
        fillMode:         Image.PreserveAspectFit
        smooth:           true
        mipmap:           true
        antialiasing:     true
    }

    // ── 标签 ──────────────────────────────────────────────
    Text {
        id:          labelText
        anchors {
            horizontalCenter: parent.horizontalCenter
            top:              buttonBg.bottom
            topMargin:        4
        }
        text:              root.label
        color:             root.labelColor
        font.pixelSize:    11
        font.family:       "PingFang SC"
        horizontalAlignment: Text.AlignHCenter
        visible:           root.label !== ""
    }

    // ── 交互 ──────────────────────────────────────────────
    MouseArea {
        id:           mouseArea
        anchors.fill: parent
        onClicked:    root.clicked()
    }
}
