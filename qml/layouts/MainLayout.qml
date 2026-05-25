// MainLayout.qml
// 通用主布局：左右两栏，对外暴露三个插槽属性

import QtQuick 2.15
import QtQuick.Layouts 1.15
import "../components"

Item {
    id: root

    // ── 颜色/间距设计令牌（Design Tokens）─────────────────
    readonly property color bgColor:       "#F2F4F8"
    readonly property color cardColor:     "#FFFFFF"
    readonly property color primaryText:   "#1A1D23"
    readonly property color secondaryText: "#7A8499"
    readonly property color accentColor:   "#2563EB"
    property int   gutter:     16
    property int   cardRadius: 18

    // ── 插槽属性（由子页面赋值，传入 QML 文件相对路径）────
    property url cameraSlot:  ""
    property url clockSlot:   ""
    property url buttonSlot:  ""
    property url backgroundImage: ""   // 可选背景图，空时使用 bgColor
    /// 供 HomePage 连接「用户」等按钮信号（避免 Loader 内子项难以从外部访问）
    property alias buttonLoaderItem: buttonLoader

    // ── 背景 ──────────────────────────────────────────────
    Rectangle {
        anchors.fill: parent
        color:        root.bgColor
    }

    Image {
        anchors.fill: parent
        source:       root.backgroundImage
        fillMode:     Image.PreserveAspectCrop
        visible:      root.backgroundImage.toString() !== ""
        cache:        true
    }

    // ── 主布局：左右两栏 ──────────────────────────────────
    RowLayout {
        id:      mainRow
        anchors {
            fill:    parent
            margins: root.gutter
        }
        spacing: root.gutter

        // ════════════════════════════════════════════════
        // 左栏：摄像头卡片（占 55%）
        // ════════════════════════════════════════════════
        CardContainer {
            id:                    cameraCard
            Layout.fillHeight:     true
            Layout.preferredWidth: Math.round(mainRow.width * 0.55)
            cardRadius:            root.cardRadius
            cardColor:             "#0D1117"

            Loader {
                anchors.fill: parent
                source: root.cameraSlot
            }
        }

        // ════════════════════════════════════════════════
        // 右栏：时间卡片 + 按钮卡片（纵向）
        // ════════════════════════════════════════════════
        ColumnLayout {
            Layout.fillWidth:  true
            Layout.fillHeight: true
            spacing:           root.gutter

            // ── 时间 / 日期卡片 ──────────────────────────
            CardContainer {
                Layout.fillWidth:       true
                Layout.preferredHeight: 172
                cardRadius:             root.cardRadius
                cardColor:              root.cardColor

                Loader {
                    anchors.fill: parent
                    source: root.clockSlot
                }
            }

            // ── 功能按钮卡片 ─────────────────────────────
            CardContainer {
                Layout.fillWidth:  true
                Layout.fillHeight: true
                cardRadius:        root.cardRadius
                cardColor:         root.cardColor

                Loader {
                    id: buttonLoader
                    anchors.fill: parent
                    source: root.buttonSlot
                }
            }
        }
    }
}
