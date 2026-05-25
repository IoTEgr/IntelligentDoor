// ButtonPanel.qml
// 6 宫格按钮（铺满面板）+ 全屏覆盖弹窗
import QtQuick 2.15
import QtQuick.Layouts 1.15

Item {
    id: root

    // 图标资源路径前缀
    property string iconBase: "qrc:/qml/assets/icons/"

    /// 人脸/指纹录入时绑定的用户 ID（由 HomePage 用户面板调用 beginUser* 设置）
    property int enrollTargetUserId: -1
    /// 用户管理覆盖层打开时禁止宫格（HomePage 绑定 userMgmt.modalActive）
    property bool interactionBlocked: false
    /// 验证/录入成功展示后，勿用 statusText 覆盖浮层文案
    property bool faceOverlayStatusLocked: false
    /// 录入成功展示中，忽略 spurious hideTimer 触发的 onClosed
    property bool enrollSuccessFlowActive: false
    /// 用户已点取消：丢弃 worker 迟到的 enrollSuccess
    property bool enrollCanceled: false
    /// 验证成功 UI 已展示（与左侧绿框同步）
    property bool verifySuccessShown: false

    // ── 按钮信号（供外部监听）─────────────────────────────
    signal phoneClicked()
    signal faceClicked()
    signal fingerprintClicked()
    signal passwordClicked()
    signal userClicked()
    signal shutdownClicked()
    /// 点击「用户」打开右侧新建用户面板（由 HomePage 连接）
    signal newUserDialogRequested()
    /// 管理员流程下为用户设置密码成功
    signal userPasswordConfigured(int userId)

    ListModel {
        id: buttonModel
        ListElement { btnLabel: "电话"; icon1: "dianhua01.png";   icon2: "dianhua02.png";   action: "phone" }
        ListElement { btnLabel: "人脸"; icon1: "renlian01.png";   icon2: "renlian02.png";   action: "face" }
        ListElement { btnLabel: "指纹"; icon1: "newzhiwen01.png"; icon2: "newzhiwen02.png"; action: "fingerprint" }
        ListElement { btnLabel: "密码"; icon1: "mima01.png";      icon2: "mima02.png";      action: "password" }
        ListElement { btnLabel: "用户"; icon1: "useradd01.png";   icon2: "useradd02.png";   action: "user" }
        ListElement { btnLabel: "关机"; icon1: "guanji01.png";    icon2: "guanji02.png";    action: "shutdown" }
    }

    GridLayout {
        id: btnGrid
        anchors.fill: parent
        anchors.margins: 8
        columns: 3
        rows: 2
        columnSpacing: 8
        rowSpacing: 8

        Repeater {
            model: buttonModel
            Item {
                id: btnDelegate
                property string btnLabel: model.btnLabel
                property string icon1: model.icon1
                property string icon2: model.icon2
                property string action: model.action

                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumWidth: 1
                Layout.minimumHeight: 1

                ActionButton {
                    anchors.fill: parent
                    anchors.margins: 4
                    iconSize: Math.min(btnDelegate.width, btnDelegate.height) * 0.52
                    defaultIcon: root.iconBase + btnDelegate.icon1
                    pressedIcon: root.iconBase + btnDelegate.icon2
                    label: btnDelegate.btnLabel
                    labelColor: "#1A1D23"
                    onClicked: root.handleButton(btnDelegate.action)
                }
            }
        }
    }

    // ── 弹窗覆盖层（铺满整个按钮卡片区域）──────────────────

    FingerprintOverlay {
        id: fingerprintOverlay
        anchors.fill: parent
        z: 10

        onClosed: console.log("[ButtonPanel] Fingerprint overlay closed")
    }

    // 密码面板模式: "verify" 验证密码 | "setForUser" 设置用户密码
    property string pinMode: "verify"
    property int    pinTargetUserId: -1

    // 管理员验证模式：先人脸验证管理员，再执行目标操作
    property bool   adminVerifyMode: false
    property int    adminVerifyTargetUserId: -1  // 目标用户 ID (设置密码用)

    PinPadOverlay {
        id: pinPadOverlay
        anchors.fill: parent
        z: 10

        onPinSubmitted: {
            var pin = arguments[0]
            console.log("[ButtonPanel] PIN submitted, mode:", root.pinMode)
            if (root.pinMode === "setForUser" && root.pinTargetUserId > 0) {
                var uidPin = root.pinTargetUserId
                UserService.setPin(uidPin, pin)
                pinPadOverlay.showSuccess("密码设置成功 ✓")
                root.userPasswordConfigured(uidPin)
                root.pinMode = "verify"
                root.pinTargetUserId = -1
            } else {
                // 验证模式：检查用户密码 + 默认密码 200208
                let userId = UserService.findUserByPin(pin)
                if (userId >= 0) {
                    pinPadOverlay.showSuccess("验证成功 ✓")
                    GpioService.unlock()
                    root.unlockSucceeded()
                    TtsService.speak("密码验证通过")
                } else if (pin === "200208") {
                    pinPadOverlay.showSuccess("验证成功 ✓")
                    GpioService.unlock()
                    root.unlockSucceeded()
                    TtsService.speak("密码验证通过")
                } else {
                    pinPadOverlay.showError("密码错误")
                    TtsService.speak("密码错误，请重试")
                }
            }
        }
        onClosed: {
            root.pinMode = "verify"
            root.pinTargetUserId = -1
        }
    }

    FaceOverlay {
        id: faceOverlay
        anchors.fill: parent
        z: 10

        onClosed: {
            var userCancel = faceOverlay.userInitiatedClose
            faceOverlay.userInitiatedClose = false
            root.faceOverlayStatusLocked = false

            if (faceOverlay.suppressCancelOnClose) {
                faceOverlay.suppressCancelOnClose = false
                console.log("[ButtonPanel] faceOverlay closed (success path)")
                return
            }
            if (root.enrollSuccessFlowActive) {
                console.log("[ButtonPanel] faceOverlay closed ignored (enroll success flow)")
                return
            }
            // hideTimer 误触发：录入仍在进行，不关流程、不 cancel
            if (!userCancel && root.enrollTargetUserId >= 0 && FaceRecognitionService.enrolling) {
                console.log("[ButtonPanel] faceOverlay spurious close during enroll → restore")
                faceOverlay.resetPendingTimers()
                faceOverlay.show(true)
                return
            }
            if (!userCancel) {
                console.log("[ButtonPanel] faceOverlay closed (non-user, ignored)")
                return
            }
            console.log("[ButtonPanel] faceOverlay closed (user cancel)")
            root.enrollCanceled = true
            root.enrollSuccessFlowActive = false
            root.enrollUiFlowAborted()
            enrollSuccessUiTimer.stop()
            enrollCloseOverlayTimer.stop()
            enrollDismissTimer.stop()
            var hadEnrollUser = root.enrollTargetUserId >= 0
            if (FaceRecognitionService.verifying)
                FaceRecognitionService.cancelVerify()
            if (FaceRecognitionService.enrolling)
                FaceRecognitionService.cancelEnroll()
            root.enrollTargetUserId = -1
            if (hadEnrollUser)
                root.returnToUserManagement()
            if (root.adminVerifyMode) {
                root.adminVerifyMode = false
                root.adminVerifyTargetUserId = -1
            }
        }
    }

    ShutdownOverlay {
        id: shutdownOverlay
        anchors.fill: parent
        z: 20   // 最高层，覆盖其他弹窗
    }

    // ── C++ 服务信号连接 ──────────────────────────────────
    Connections {
        target: FingerprintService
        function onVerifySuccess(fingerId, confidence) {
            root.finishFingerprintVerifyWelcome(fingerId)
        }
        function onVerifyFailed(reason) {
            fingerprintOverlay.showError(reason)
            TtsService.speak("指纹验证失败，请重试")
        }
        function onEnrollSuccess(fingerId) {
            fingerprintOverlay.showSuccess("指纹录入成功 ✓")
            TtsService.speak("指纹录入成功")
            if (root.enrollTargetUserId > 0) {
                UserService.addFingerprint(root.enrollTargetUserId, fingerId)
            }
        }
        function onEnrollFailed(reason) {
            fingerprintOverlay.showError(reason)
            TtsService.speak("指纹录入失败，请重试")
        }
        function onNeedSecondPress() {
            TtsService.speak("请松开并再次按压手指")
        }
        function onStatusTextChanged() {
            fingerprintOverlay.updateStatus(FingerprintService.statusText)
        }
    }

    Timer {
        id: faceVerifyDismissTimer
        interval: 1000
        repeat: false
        onTriggered: {
            console.log("[ButtonPanel] faceVerifyDismissTimer → dismiss overlay")
            faceOverlay.dismissAfterSuccess()
            FaceRecognitionService.clearVerifyResultHud()
            root.verifySuccessShown = false
            root.faceOverlayStatusLocked = false
            if (FaceRecognitionService.passiveWatch) {
                FaceRecognitionService.resumePassiveWatch()
            } else {
                FaceRecognitionService.stopDetection(false)
            }
            root.faceVerifyFlowFinished()
        }
    }

    Timer {
        id: unlockToastTimer
        interval: 200
        repeat: false
        onTriggered: {
            console.log("[ButtonPanel] unlockToastTimer → island toast")
            root.unlockSucceeded()
        }
    }

    Connections {
        target: FaceRecognitionService
        function onVerifySuccess(userId, similarity) {
            if (root.adminVerifyMode) {
                if (userId >= 0 && UserService.isAdmin(userId)) {
                    faceOverlay.showSuccess("管理员验证成功 ✓")
                    TtsService.speak("管理员验证通过")
                    root.adminVerifyMode = false
                    adminPinTimer.start()
                } else {
                    faceOverlay.showError("非管理员，无权操作")
                    TtsService.speak("非管理员，无权操作")
                    root.adminVerifyMode = false
                    root.adminVerifyTargetUserId = -1
                }
            } else {
                root.finishFaceVerifyWelcome(userId)
            }
        }
        function onVerifyFailed(reason) {
            faceOverlay.showError(reason)
            if (root.adminVerifyMode) {
                TtsService.speak("管理员验证失败")
                root.adminVerifyMode = false
                root.adminVerifyTargetUserId = -1
            }
        }
        function onEnrollProgress(current, total) {
            faceOverlay.setEnrollProgress(current, total)
            faceOverlay.updateStatus(FaceRecognitionService.statusText)
        }
        function onEnrollSuccess(faceId) {
            if (root.enrollCanceled) {
                console.log("[ButtonPanel] ignore enrollSuccess (user canceled)")
                return
            }
            enrollCloseOverlayTimer.stop()
            enrollDismissTimer.stop()
            root.enrollSuccessFlowActive = true
            root.faceOverlayStatusLocked = true
            var total = FaceRecognitionService.enrollFrameCount
            if (!faceOverlay.visible || faceOverlay.opacity < 0.1) {
                console.log("[ButtonPanel] enrollSuccess: re-show overlay for success UI")
                faceOverlay.resetPendingTimers()
                faceOverlay.show(true)
            }
            faceOverlay.setEnrollProgress(total, total)
            faceOverlay.showSuccess("人脸录入成功 ✓", false)
            console.log("[ButtonPanel] face enroll done faceId=", faceId,
                        "frames=", total, "→ success UI", enrollSuccessUiTimer.interval, "ms")
            enrollSuccessUiTimer.restart()
        }
        function onEnrollFailed(reason) {
            faceOverlay.showError(reason)
            TtsService.speak("人脸录入失败，请重试")
        }
        function onStatusTextChanged() {
            if (!root.faceOverlayStatusLocked && FaceRecognitionService.verifying)
                root.updateFaceVerifyOverlayStatus()
            else if (!root.faceOverlayStatusLocked)
                faceOverlay.updateStatus(FaceRecognitionService.statusText)
        }
        function onFaceRectChanged() {
            root.updateFaceVerifyOverlayStatus()
        }
        function onVerifyPreviewChanged() {
            if (!root.faceOverlayStatusLocked)
                root.updateFaceVerifyOverlayStatus()
        }
        function onFaceInViewChanged() {
            root.syncPassiveFaceOverlay()
        }
        function onPassiveWatchChanged() {
            if (!FaceRecognitionService.passiveWatch)
                root.syncPassiveFaceOverlay()
        }
    }

    Connections {
        target: Zw101TouchService
        function onFingerPressed() {
            root.beginFingerprintVerifyFromTouch()
        }
    }

    /// 录入完成后先展示成功文案，再回用户管理并关浮层
    Timer {
        id: enrollSuccessUiTimer
        interval: 900
        repeat: false
        onTriggered: {
            console.log("[ButtonPanel] enrollSuccessUiTimer → return to user mgmt")
            root.enrollSuccessFlowActive = false
            root.returnToUserManagement()
            root.forceCloseFaceOverlay()
        }
    }

    Timer {
        id: enrollCloseOverlayTimer
        interval: 200
        repeat: false
        onTriggered: {
            console.log("[ButtonPanel] enrollCloseOverlayTimer backup forceClose")
            root.enrollSuccessFlowActive = false
            root.forceCloseFaceOverlay()
        }
    }

    Timer {
        id: enrollDismissTimer
        interval: 2500
        repeat: false
        onTriggered: {
            console.log("[ButtonPanel] enrollDismissTimer backup")
            if (faceOverlay.visible)
                root.forceCloseFaceOverlay()
        }
    }

    signal enrollUiFlowAborted()
    signal returnToUserManagement()
    signal unlockSucceeded()
    signal faceVerifyFlowFinished()

    function finishFingerprintVerifyWelcome(fingerId) {
        fingerprintOverlay.showSuccess("指纹验证成功 ✓")
        GpioService.unlock()
        root.unlockSucceeded()
        var displayName = ""
        var userId = UserService.findUserByFingerprint(fingerId)
        if (userId >= 0) {
            var u = UserService.getUser(userId)
            if (u.name && u.name.length > 0)
                displayName = u.name
        }
        var msg = displayName.length > 0 ? ("欢迎，" + displayName) : "指纹验证通过"
        console.log("[ButtonPanel] fingerprint verify TTS:", msg)
        TtsService.speak(msg)
        Qt.callLater(function () { fingerprintOverlay.hide() })
    }

    function finishFaceVerifyWelcome(userId) {
        if (root.verifySuccessShown)
            return
        root.verifySuccessShown = true
        root.faceOverlayStatusLocked = true

        var displayName = ""
        if (userId >= 0) {
            var u = UserService.getUser(userId)
            if (u.name && u.name.length > 0)
                displayName = u.name
        }
        var rightMsg = displayName.length > 0 ? ("识别成功\n" + displayName) : "人脸验证成功 ✓"
        faceOverlay.showSuccess(rightMsg, false)

        GpioService.unlock()
        root.unlockSucceeded()
        faceVerifyDismissTimer.restart()

        var welcome = displayName.length > 0 ? ("欢迎，" + displayName) : "欢迎"
        console.log("[ButtonPanel] face verify TTS (deferred):", welcome)
        faceVerifyTtsDefer.text = welcome
        faceVerifyTtsDefer.restart()
    }

    Timer {
        id: faceVerifyTtsDefer
        interval: 400
        repeat: false
        property string text: ""
        onTriggered: {
            if (text.length > 0)
                TtsService.speak(text)
            text = ""
        }
    }

    function updateFaceVerifyOverlayStatus() {
        if (!FaceRecognitionService.verifying || root.faceOverlayStatusLocked)
            return
        if (FaceRecognitionService.faceRect.width <= 0) {
            faceOverlay.updateStatus("请正对摄像头…")
            return
        }
        var sim = FaceRecognitionService.verifyPreviewSimilarity
        if (sim < 0) {
            faceOverlay.updateStatus("请正视摄像头…")
            return
        }
        if (!FaceRecognitionService.verifyPreviewPass)
            faceOverlay.updateStatus("正在识别…")
    }

    function forceCloseFaceOverlay() {
        console.log("[ButtonPanel] forceCloseFaceOverlay visible=", faceOverlay.visible,
                    "opacity=", faceOverlay.opacity)
        root.faceOverlayStatusLocked = false
        faceOverlay.forceClose()
    }

    function dismissFaceEnrollOverlayIfVisible() {
        forceCloseFaceOverlay()
    }

    // ── 由 HomePage 用户面板调起：录入 / 设置密码 ─────────────
    function beginUserFaceEnroll(userId) {
        root.faceOverlayStatusLocked = false
        root.enrollSuccessFlowActive = false
        root.enrollCanceled = false
        root.enrollUiFlowAborted()
        enrollSuccessUiTimer.stop()
        enrollCloseOverlayTimer.stop()
        enrollDismissTimer.stop()
        faceVerifyDismissTimer.stop()
        unlockToastTimer.stop()
        if (FaceRecognitionService.verifying)
            FaceRecognitionService.cancelVerify()
        if (FaceRecognitionService.enrolling)
            FaceRecognitionService.cancelEnroll()
        root.enrollTargetUserId = userId
        var total = FaceRecognitionService.enrollFrameCount
        faceOverlay.resetPendingTimers()
        faceOverlay.setEnrollProgress(0, total)
        faceOverlay.show(true)
        FaceRecognitionService.startEnroll(userId)
        console.log("[ButtonPanel] beginUserFaceEnroll userId=", userId, "frames=", total)
    }

    function dismissFaceEnrollOverlay() {
        faceOverlay.dismissAfterSuccess()
    }

    function cancelEnrollDismissTimer() {
        enrollDismissTimer.stop()
        enrollCloseOverlayTimer.stop()
        enrollSuccessUiTimer.stop()
    }

    function beginFingerprintVerifyFromTouch() {
        if (root.interactionBlocked)
            return
        if (FingerprintService.verifying || FingerprintService.enrolling)
            return
        fingerprintOverlay.show(false)
        FingerprintService.startVerify()
    }

    function syncPassiveFaceOverlay() {
        if (root.interactionBlocked || root.enrollSuccessFlowActive)
            return
        if (root.verifySuccessShown || root.faceOverlayStatusLocked)
            return
        if (FaceRecognitionService.enrolling)
            return
        var show = FaceRecognitionService.passiveWatch && FaceRecognitionService.faceInView
        if (show) {
            if (!faceOverlay.visible || faceOverlay.opacity < 0.1) {
                root.verifySuccessShown = false
                root.faceOverlayStatusLocked = false
                faceOverlay.resetPendingTimers()
                faceOverlay.show(false)
                faceOverlay.updateStatus("请正对摄像头…")
            }
        } else if (FaceRecognitionService.passiveWatch && !root.faceOverlayStatusLocked) {
            if (faceOverlay.visible)
                faceOverlay.forceClose()
        }
    }

    function beginUserFingerprintEnroll(userId) {
        root.enrollTargetUserId = userId
        fingerprintOverlay.show(true)
        if (!FingerprintService.connected) {
            fingerprintOverlay.showError("指纹模块未连接\n请检查 /dev/ttyS* 与波特率 57600")
            console.warn("[ButtonPanel] fingerprint serial not connected")
            return
        }
        FingerprintService.startEnroll(userId)
        console.log("[ButtonPanel] beginUserFingerprintEnroll userId=", userId,
                    "status=", FingerprintService.statusText)
    }

    function beginUserPasswordSetup(userId) {
        root.pinMode = "setForUser"
        root.pinTargetUserId = userId
        pinPadOverlay.show()
    }

    // ── 按钮分发 ──────────────────────────────────────────

    // 管理员验证成功后延迟打开密码设置面板（等 faceOverlay 关闭动画完成）
    Timer {
        id: adminPinTimer
        interval: 1600 // 略长于 faceOverlay successTimer (1500ms)
        onTriggered: {
            if (root.adminVerifyTargetUserId > 0) {
                root.pinMode = "setForUser"
                root.pinTargetUserId = root.adminVerifyTargetUserId
                root.adminVerifyTargetUserId = -1
                pinPadOverlay.show()
            }
        }
    }

    function handleButton(action) {
        if (root.interactionBlocked) {
            console.log("[ButtonPanel] ignored (user management open):", action)
            return
        }
        console.log("[ButtonPanel]", action, "clicked")

        switch (action) {
        case "phone":
            root.phoneClicked()
            // startCall() 会自动建立 TCP 连接再发送呼叫请求
            IntercomService.startCall()
            break
        case "face":
            root.verifySuccessShown = false
            faceVerifyDismissTimer.stop()
            root.faceOverlayStatusLocked = false
            root.enrollUiFlowAborted()
            enrollSuccessUiTimer.stop()
            faceVerifyDismissTimer.stop()
            unlockToastTimer.stop()
            root.enrollTargetUserId = -1
            if (FaceRecognitionService.enrolling)
                FaceRecognitionService.cancelEnroll()
            faceOverlay.resetPendingTimers()
            faceOverlay.show(false)
            faceOverlay.updateStatus("请正对摄像头…")
            if (!FaceRecognitionService.verifying)
                FaceRecognitionService.startVerify()
            break
        case "fingerprint":
            root.beginFingerprintVerifyFromTouch()
            break
        case "password":
            pinPadOverlay.show()
            break
        case "user":
            root.newUserDialogRequested()
            break
        case "shutdown":
            root.shutdownClicked()
            shutdownOverlay.show()
            break
        }
    }
}
