// HomePage.qml — 主布局 + 右侧半屏用户管理覆盖层
import QtQuick 2.15
import "../layouts"
import "../components"

Item {
    id: pageRoot
    anchors.fill: parent

  /// 避免 Loader.onLoaded 与 Component.onCompleted 重复 connect 导致开锁提示弹两次
    property var _wiredButtonPanel: null
    property bool _enrollUiFinishing: false

    /// 由 Main.qml 连接 DynamicIslandToast
    signal requestIslandToast(string text, bool positive, int durationMs)

    function abortEnrollFinishTimers() {
        finishEnrollUiTimer.stop()
        restoreUserOverlay.stop()
    }

    function finishEnrollUi() {
        if (_enrollUiFinishing) {
            console.log("[HomePage] finishEnrollUi skipped (re-entrant)")
            return
        }
        _enrollUiFinishing = true
        console.log("[HomePage] finishEnrollUi draftUserId=", userMgmt.draftUserId,
                    "pendingSubFlow=", userMgmt.needsRestoreAfterSubFlow(),
                    "userMgmt.visible=", userMgmt.visible,
                    "userMgmt.opacity=", userMgmt.opacity)
        abortEnrollFinishTimers()
        var bp = (ml.buttonLoaderItem && ml.buttonLoaderItem.item) ? ml.buttonLoaderItem.item : null
        if (bp)
            bp.cancelEnrollDismissTimer()
        // 必须先恢复用户管理（z 更高），再关录入浮层，否则录入成功页会一直挡在右侧
        if (userMgmt.needsRestoreAfterSubFlow() || userMgmt.draftUserId >= 0) {
            userMgmt.showAfterSubFlow()
            console.log("[HomePage] userMgmt.showAfterSubFlow done opacity=", userMgmt.opacity)
        } else {
            console.warn("[HomePage] finishEnrollUi: no draft user to restore")
        }
        if (bp) {
            bp.forceCloseFaceOverlay()
            console.log("[HomePage] face overlay force-closed")
        } else {
            console.warn("[HomePage] finishEnrollUi: ButtonPanel not loaded")
        }
        FaceRecognitionService.stopDetection(false)
        _enrollUiFinishing = false
    }

    function wireButtonPanel() {
        if (!ml.buttonLoaderItem || !ml.buttonLoaderItem.item)
            return
        var bp = ml.buttonLoaderItem.item
        if (_wiredButtonPanel === bp)
            return
        _wiredButtonPanel = bp
        bp.newUserDialogRequested.connect(userMgmt.openNewUser)
        userMgmt.profileSaveSucceeded.connect(function (returnedToUserList) {
            if (returnedToUserList)
                pageRoot.requestIslandToast("修改成功", true, 2200)
            else
                pageRoot.requestIslandToast("保存成功", true, 2200)
        })
        bp.userPasswordConfigured.connect(function (uid) {
            if (userMgmt.draftUserId === uid)
                userMgmt.showAfterSubFlow()
            pageRoot.requestIslandToast("密码设置成功", true, 2200)
        })
        bp.enrollUiFlowAborted.connect(pageRoot.abortEnrollFinishTimers)
        bp.returnToUserManagement.connect(pageRoot.finishEnrollUi)
        bp.unlockSucceeded.connect(function () {
            pageRoot.requestIslandToast("门锁已开", true, 2400)
        })
        bp.faceVerifyFlowFinished.connect(function () {
            if (userMgmt.visible)
                userMgmt.hide()
            pageRoot.abortEnrollFinishTimers()
        })
    }

    readonly property real mainGutter: 16
    /// 与 MainLayout 右栏（时钟+按钮）同宽：RowLayout 内宽 − 左栏(55%) − 列间距
    readonly property real layoutInnerW: width - 2 * mainGutter
    readonly property real cameraColumnW: Math.round(layoutInnerW * 0.55)
    readonly property real rightPanelWidth: layoutInnerW - cameraColumnW - mainGutter

    MainLayout {
        id: ml
        anchors.fill: parent
        gutter: pageRoot.mainGutter
        cardRadius: 18
        cameraSlot: "../components/CameraPanel.qml"
        clockSlot:  "../components/ClockPanel.qml"
        buttonSlot: "../components/ButtonPanel.qml"
    }

    UserManagementOverlay {
        id: userMgmt
        z: 200
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.right: parent.right
        anchors.topMargin: mainGutter
        anchors.bottomMargin: mainGutter
        anchors.rightMargin: mainGutter
        width: rightPanelWidth

        onRequestAddFace: {
            if (ml.buttonLoaderItem && ml.buttonLoaderItem.item)
                ml.buttonLoaderItem.item.beginUserFaceEnroll(userMgmt.draftUserId)
        }
        onRequestAddFingerprint: {
            if (ml.buttonLoaderItem && ml.buttonLoaderItem.item)
                ml.buttonLoaderItem.item.beginUserFingerprintEnroll(userMgmt.draftUserId)
        }
        onRequestAddPassword: {
            if (ml.buttonLoaderItem && ml.buttonLoaderItem.item)
                ml.buttonLoaderItem.item.beginUserPasswordSetup(userMgmt.draftUserId)
        }
    }

    Binding {
        target: ml.buttonLoaderItem.item
        property: "interactionBlocked"
        value: userMgmt.modalActive
        when: ml.buttonLoaderItem && ml.buttonLoaderItem.item
    }

    /// 录入成功：短暂展示成功文案后回到用户管理
    Timer {
        id: finishEnrollUiTimer
        interval: 900
        repeat: false
        onTriggered: pageRoot.finishEnrollUi()
    }

    Timer {
        id: restoreUserOverlay
        interval: 900
        repeat: false
        onTriggered: pageRoot.finishEnrollUi()
    }

    Component.onCompleted: wireButtonPanel()

    Connections {
        target: ml.buttonLoaderItem
        function onLoaded() {
            pageRoot.wireButtonPanel()
        }
    }

    Connections {
        target: FaceRecognitionService
        function onEnrollUiFinishRequested() {
            console.log("[HomePage] enrollUiFinishRequested (persist only, UI already restored)")
        }
    }

    Connections {
        target: FingerprintService
        function onEnrollSuccess(fingerId) {
            if (userMgmt.needsRestoreAfterSubFlow())
                restoreUserOverlay.start()
        }
    }
}
