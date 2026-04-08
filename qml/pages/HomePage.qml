// HomePage.qml
// 业务页面：只负责数据/事件，布局全部委托 MainLayout
pragma ComponentBehavior: Bound

import QtQuick
import "../layouts"

MainLayout {
    id: root

    gutter:     16
    cardRadius: 18

    // backgroundImage: "../assets/images/deviceback.png"

    // 三个插槽直接指向对应的 QML 文件，彻底避免跨上下文 bound component 问题
    cameraSlot: "../components/CameraPanel.qml"
    clockSlot:  "../components/ClockPanel.qml"
    buttonSlot: "../components/ButtonPanel.qml"
}

