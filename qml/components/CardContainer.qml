// CardContainer.qml
// 企业级通用阴影圆角卡片容器组件
pragma ComponentBehavior: Bound

import QtQuick

Rectangle {
    id: root

    // ── 公开属性 ──────────────────────────────────────────
    property int   cardRadius:      16
    property color cardColor:       "#FFFFFF"
    property int   shadowBlur:      20
    property int   shadowOffsetY:   4
    property color shadowColor:     "#1A000000"
    // 允许外部在卡片内部放置内容
    default property alias contentItem: innerContainer.data

    // ── 外层：模拟阴影（多层渐变矩形叠加）─────────────────
    radius:      cardRadius
    color:       "transparent"

    // 阴影层（bottom layer）
    Rectangle {
        id: shadowLayer
        anchors {
            fill:           parent
            topMargin:      -2
            bottomMargin:   -root.shadowOffsetY
            leftMargin:     -2
            rightMargin:    -2
        }
        radius:  root.cardRadius + 2
        color:   "transparent"

        layer.enabled: true
        layer.effect: null      // 纯色模拟；如引入 Qt5Compat.GraphicalEffects 可换 DropShadow

        Rectangle {
            anchors.fill: parent
            radius:       parent.radius
            color:        root.shadowColor
            opacity:      0.6
        }
        Rectangle {
            anchors {
                fill:           parent
                topMargin:      2
                bottomMargin:   -2
                leftMargin:     2
                rightMargin:    -2
            }
            radius:  root.cardRadius
            color:   root.shadowColor
            opacity: 0.3
        }
    }

    // 内容层
    Rectangle {
        id:           innerContainer
        anchors.fill: parent
        radius:       root.cardRadius
        color:        root.cardColor
        clip:         true
    }
}
