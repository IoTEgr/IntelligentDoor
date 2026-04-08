// Main.qml — 应用入口，负责窗口宿主 + 虚拟键盘层
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.VirtualKeyboard

import "pages"

Window {
    id:      window
    width:   1024
    height:  600
    visible: true
    title:   qsTr("智能门锁控制面板")

    // ── 主页内容 ──────────────────────────────────────────
    HomePage {
        id:           homePage
        anchors.fill: parent
    }

    // ── 虚拟键盘（最顶层）─────────────────────────────────
    InputPanel {
        id:    inputPanel
        z:     99
        x:     0
        y:     window.height
        width: window.width

        states: State {
            name: "visible"
            when: inputPanel.active
            PropertyChanges {
                inputPanel.y: window.height - inputPanel.height
            }
        }

        transitions: Transition {
            from: ""; to: "visible"; reversible: true
            NumberAnimation {
                properties: "y"
                duration:   250
                easing.type: Easing.InOutQuad
            }
        }
    }
}
