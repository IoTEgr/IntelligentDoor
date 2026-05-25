// Main.qml — 应用入口，负责窗口宿主 + 全局状态
import QtQuick 2.15
import QtQuick.Window 2.15
import "pages"
import "components"

Window {
    id:      window
    visible: true
    title:   qsTr("智能门锁控制面板")
    visibility: Window.FullScreen

    // 屏幕实际尺寸（竖屏硬件：宽600 高1024）
    // 内容设计为横屏，需旋转 90°
    readonly property bool isPortrait: Screen.width < Screen.height
    readonly property int  designWidth:  1024
    readonly property int  designHeight: 600

    // ── 全局呼叫控制属性（供子组件读取）──────────────────
    property bool phoneCallActive: false

    // ── 旋转容器：内容始终按横屏 1024x600 设计 ───────────
    Item {
        id: rotatedRoot
        width:  window.isPortrait ? window.designWidth : Screen.width
        height: window.isPortrait ? window.designHeight : Screen.height

        anchors.centerIn: parent
        rotation: window.isPortrait ? 90 : 0
        transformOrigin: Item.Center

    // ── 主页内容 ──────────────────────────────────────────
    HomePage {
        id:           homePage
        anchors.fill: parent

        onRequestIslandToast: function (text, positive, durationMs) {
            islandToast.show(text, positive, durationMs)
        }
    }

    DynamicIslandToast {
        id: islandToast
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: parent.top
        anchors.topMargin: 10
        z: 250
    }

    // ── 对讲弹窗（叠加在左侧摄像头区域）──────────────────
    IntercomOverlay {
        id: intercomOverlay
        x:  16          // 左栏 margin
        y:  16
        width:  Math.round((rotatedRoot.width - 48) * 0.55)  // 与 MainLayout 左栏保持一致
        height: rotatedRoot.height - 32
        z: 60

        onCallRequested: IntercomService.startCall()
        onAcceptRequested: {
            IntercomService.acceptCall()
            intercomOverlay.showInCall()
            intercomOverlay.startCallTimer()
        }
        onRejectRequested: {
            IntercomService.rejectCall()
            intercomOverlay.hide()
        }
        onHangUpRequested: {
            IntercomService.hangUp()
            intercomOverlay.hide()
        }
    }

    // ── 底部状态栏 ────────────────────────────────────────
    StatusBar {
        id: statusBar
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        z: 50
    }

    // ── 全局服务状态监听 ──────────────────────────────────
    Connections {
        target: NtpService
        function onSyncError(message) {
            statusBar.showError("NTP 同步失败: " + message)
        }
    }

    Connections {
        target: IntercomService
        function onIncomingCall(from) {
            statusBar.showInfo("来电: " + from)
            intercomOverlay.showIncoming(from)
        }
        function onCallingChanged() {
            if (IntercomService.calling && !intercomOverlay.visible) {
                intercomOverlay.showCalling()
            }
        }
        function onCallAccepted() {
            intercomOverlay.showInCall()
            intercomOverlay.startCallTimer()
        }
        function onCallEnded() {
            statusBar.showInfo("通话结束")
            intercomOverlay.hide()
        }
        function onUnlockRequested() {
            statusBar.showInfo("收到远程开门请求")
        }
        function onErrorOccurred(message) {
            statusBar.showError("对讲错误: " + message)
        }
    }

    Connections {
        target: CameraService
        function onErrorOccurred(message) {
            statusBar.showError("摄像头: " + message)
        }
        function onActiveChanged() {
            if (CameraService.active) {
                islandToast.show("摄像头已连接", true, 2200)
                TtsService.speak("摄像头已连接")
            }
        }
    }

    // ── 全局函数：供 ButtonPanel 的 phone 按钮调用 ────────
    function showIntercom() {
        // 门禁机点击电话：主动发起 TCP 连接 + 呼叫
        intercomOverlay.showCalling()
        IntercomService.startCall()
    }

    Connections {
        target: GpioService
        // 关锁提示：与「开锁成功」灵动岛错开，避免连续两条胶囊像「弹了两次」
        function onDoorLocked() {
            if (!islandToast.visible || islandToast.opacity < 0.15)
                islandToast.show("门锁已关闭", true, 1800)
        }
    }

    // ── 密码验证成功 → 开锁 ───────────────────────────────
    // 密码 200208 作为默认密码，在 ButtonPanel 中验证

    // ── 启动初始化 ────────────────────────────────────────
    Component.onCompleted: {
        console.log("[Main] IntelligentDoor started")
        console.log("[Main] Window:", rotatedRoot.width, "x", rotatedRoot.height)

        // 摄像头由 CameraPanel.qml 的 Component.onCompleted 负责启动
        // 指纹模块在 main.cpp 中已启动
    }
    } // end rotatedRoot
}
