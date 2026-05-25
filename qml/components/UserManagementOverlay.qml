// UserManagementOverlay.qml — 新建/编辑用户、用户列表与删除；姓名用 FloatingNameKeyboard。
import QtQuick 2.15
import QtQuick.Controls 2.15
import QtQuick.Layouts 1.15

Rectangle {
    id: root
    color: "#F2FFFFFF"
    radius: 20
    border.width: 1
    border.color: "#E0E4EC"
    clip: true
    visible: false
    opacity: 0
    enabled: false

    property string iconBase: "qrc:/qml/assets/icons/"
    /// 当前表单绑定的用户 id（新建时在首次「添加人脸/指纹/密码」时分配；-1 未建库）
    property int draftUserId: -1
    property bool _pendingSubFlow: false
    /// 用户列表页
    property bool showUserListPage: false
    /// 从列表进入，编辑已有用户（取消时不删库）
    property bool editingExisting: false
    /// 用户管理模态打开：用于禁用下层宫格，避免空白区点击穿透触发「人脸」等
    readonly property bool modalActive: visible && enabled && opacity > 0.1

    signal requestAddFace()
    signal requestAddFingerprint()
    signal requestAddPassword()
    /// returnedToUserList=true：从列表「管理」保存后回到用户列表；false：新建用户保存后关浮层
    signal profileSaveSucceeded(bool returnedToUserList)

    ListModel {
        id: userListModel
    }

    property bool _skipOpacityBehavior: false

    Behavior on opacity {
        enabled: !root._skipOpacityBehavior
        NumberAnimation { duration: 180; easing.type: Easing.InOutQuad }
    }
    NumberAnimation {
        id: scaleAnim
        target: root
        property: "scale"
        from: 0.96
        to: 1.0
        duration: 220
        easing.type: Easing.OutCubic
    }
    Timer {
        id: hideTimer
        interval: 200
        onTriggered: {
            root.visible = false
            root.enabled = false
            root.showUserListPage = false
            root.editingExisting = false
            root.draftUserId = -1
            nameField.text = ""
            FaceRecognitionService.resumePassiveWatch()
        }
    }

    Timer {
        id: nameFocusSinkTimer
        interval: 50
        onTriggered: {
            if (!nameField.activeFocus && nameKb.visible)
                nameKb.hideKeyboard()
        }
    }

    function refreshUserListModel() {
        userListModel.clear()
        var arr = UserService.users
        for (var i = 0; i < arr.length; ++i) {
            var u = arr[i]
            userListModel.append({
                                     "uid": u.id,
                                     "uname": u.name,
                                     "isAdm": u.isAdmin
                                 })
        }
    }

    function ensureDraftUser() {
        if (draftUserId < 0) {
            draftUserId = UserService.addUser("")
            refreshSnapshot()
        }
    }

    function refreshSnapshot() {
        if (draftUserId >= 0)
            snap.update()
    }

    QtObject {
        id: snap
        property var map: ({})
        function update() {
            map = UserService.getUser(root.draftUserId)
        }
    }

    function openNewUser() {
        FaceRecognitionService.cancelVerify()
        FaceRecognitionService.cancelEnroll()
        FaceRecognitionService.suspendForUserManagement()
        nameKb.hideKeyboard()
        draftUserId = -1
        _pendingSubFlow = false
        editingExisting = false
        showUserListPage = false
        nameField.text = ""
        snap.map = {}
        if (!root.visible)
            root.visible = true
        root.enabled = true
        root.opacity = 1
    }

    function openManageUserList() {
        FaceRecognitionService.cancelVerify()
        FaceRecognitionService.cancelEnroll()
        FaceRecognitionService.suspendForUserManagement()
        nameKb.hideKeyboard()
        errText.visible = false
        refreshUserListModel()
        showUserListPage = true
        if (!root.visible)
            root.visible = true
        root.enabled = true
        root.opacity = 1
    }

    function openEditExistingUser(uid) {
        FaceRecognitionService.cancelVerify()
        FaceRecognitionService.cancelEnroll()
        FaceRecognitionService.suspendForUserManagement()
        nameKb.hideKeyboard()
        errText.visible = false
        _pendingSubFlow = false
        editingExisting = true
        showUserListPage = false
        draftUserId = uid
        var u = UserService.getUser(uid)
        nameField.text = u.name || ""
        snap.update()
    }

    function leaveListToNewUserForm() {
        FaceRecognitionService.suspendForUserManagement()
        nameKb.hideKeyboard()
        errText.visible = false
        showUserListPage = false
        editingExisting = false
        draftUserId = -1
        nameField.text = ""
        snap.map = {}
        _pendingSubFlow = false
    }

    /// 进入人脸/指纹/密码子流程：仅淡出，不清 draftUserId（完整 hide() 的 hideTimer 会重置表单）
    function hideForSubFlow() {
        nameKb.hideKeyboard()
        root.enabled = false
        root.opacity = 0
    }

    function hide() {
        nameKb.hideKeyboard()
        _pendingSubFlow = false
        root.enabled = false
        root.opacity = 0
        hideTimer.start()
    }

    function showAfterSubFlow() {
        _pendingSubFlow = false
        hideTimer.stop()
        root._skipOpacityBehavior = true
        root.visible = true
        root.enabled = true
        root.opacity = 1
        root.scale = 1
        root._skipOpacityBehavior = false
        FaceRecognitionService.resumePassiveWatch()
        refreshSnapshot()
        console.log("[UserMgmt] showAfterSubFlow draftUserId=", draftUserId,
                    "opacity=", root.opacity)
    }

    function needsRestoreAfterSubFlow() {
        return _pendingSubFlow && draftUserId >= 0
    }

    function saveUser() {
        var name = nameField.text.trim()
        if (!name.length) {
            errText.text = "请填写姓名"
            errText.visible = true
            return
        }
        if (draftUserId < 0) {
            errText.text = "请先添加人脸、指纹或密码中至少一项"
            errText.visible = true
            return
        }
        if (!UserService.setUserName(draftUserId, name)) {
            errText.text = "保存姓名失败"
            errText.visible = true
            return
        }
        refreshSnapshot()
        var u = snap.map
        if (!u.hasFace && !u.hasFingerprint && !u.hasPin) {
            UserService.removeUser(draftUserId)
            draftUserId = -1
            errText.text = "请至少录入人脸、指纹或密码中的一项"
            errText.visible = true
            return
        }
        errText.visible = false
        nameKb.hideKeyboard()
        var backToList = editingExisting
        draftUserId = -1
        editingExisting = false
        snap.map = {}
        nameField.text = ""
        if (backToList) {
            showUserListPage = true
            refreshUserListModel()
            profileSaveSucceeded(true)
        } else {
            showUserListPage = false
            hide()
            profileSaveSucceeded(false)
        }
    }

    function returnToUserListFromEdit() {
        nameKb.hideKeyboard()
        errText.visible = false
        editingExisting = false
        draftUserId = -1
        snap.map = {}
        nameField.text = ""
        _pendingSubFlow = false
        showUserListPage = true
        refreshUserListModel()
    }

    function deleteCurrentUser() {
        if (draftUserId < 0)
            return
        console.log("[UserMgmt] deleteCurrentUser id=", draftUserId)
        UserService.removeUser(draftUserId)
        draftUserId = -1
        editingExisting = false
        showUserListPage = false
        snap.map = {}
        nameField.text = ""
        hide()
    }

    function cancelUser() {
        nameKb.hideKeyboard()
        errText.visible = false
        if (editingExisting) {
            returnToUserListFromEdit()
            return
        }
        if (draftUserId >= 0) {
            console.log("[UserMgmt] cancelUser remove draft id=", draftUserId)
            UserService.removeUser(draftUserId)
        }
        draftUserId = -1
        snap.map = {}
        nameField.text = ""
        _pendingSubFlow = false
        showUserListPage = false
        hide()
    }

    Connections {
        target: UserService
        function onUsersChanged() {
            refreshSnapshot()
            if (root.showUserListPage)
                root.refreshUserListModel()
        }
    }

    // Rectangle 本身不挡触摸；底层 MouseArea 吸收空白区点击，防止穿透到下层「人脸」宫格
    MouseArea {
        anchors.fill: parent
        z: -1
        acceptedButtons: Qt.AllButtons
        propagateComposedEvents: false
    }

    Item {
        anchors.fill: parent
        anchors.margins: 20
        anchors.bottomMargin: 20

        // ── 表单页（避免 StackLayout 双页等高引发布局 Polish loop）────
        ColumnLayout {
            anchors.fill: parent
            visible: !root.showUserListPage
            spacing: 10

            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                visible: root.editingExisting
                Button {
                    text: "‹ 返回"
                    font.pixelSize: 14
                    flat: true
                    onClicked: root.returnToUserListFromEdit()
                }
                Label {
                    text: "编辑用户"
                    font.pixelSize: 18
                    font.bold: true
                    color: "#1A1D23"
                }
                Label {
                    text: "#" + draftUserId
                    font.pixelSize: 16
                    font.bold: true
                    color: "#5C6370"
                }
                Item {
                    Layout.fillWidth: true
                }
            }

            Label {
                visible: !root.editingExisting
                text: "新建用户"
                font.pixelSize: 20
                font.bold: true
                color: "#1A1D23"
                Layout.alignment: Qt.AlignHCenter
            }

            Label {
                visible: !root.editingExisting
                text: draftUserId >= 0 ? ("用户编号  " + draftUserId)
                                      : ("将分配编号  " + UserService.nextUserId)
                font.pixelSize: 14
                color: "#5C6370"
                Layout.alignment: Qt.AlignHCenter
            }

            Label {
                text: "姓名"
                font.pixelSize: 14
                color: "#1A1D23"
            }

            TextField {
                id: nameField
                Layout.fillWidth: true
                Layout.preferredHeight: 48
                placeholderText: "请输入姓名（必填）"
                font.pixelSize: 16
                color: "#1A1D23"
                selectByMouse: true
                readOnly: true
                cursorVisible: true
                inputMethodHints: Qt.ImhNone
                background: Rectangle {
                    radius: 10
                    border.color: nameField.activeFocus ? "#2563EB" : "#D1D5DB"
                    border.width: 1
                    color: "#FFFFFF"
                }
                onActiveFocusChanged: {
                    if (activeFocus) {
                        nameFocusSinkTimer.stop()
                        nameKb.bindTo(nameField)
                    } else {
                        nameFocusSinkTimer.restart()
                    }
                }
                Keys.onPressed: {
                    if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                        event.accepted = true
                        nameKb.hideKeyboard()
                        nameField.focus = false
                    }
                }
            }

            Label {
                text: "开锁方式（至少录入一项）"
                font.pixelSize: 13
                color: "#7A8499"
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 12

                Image {
                    source: root.iconBase + "faceadd.png"
                    width: 40
                    height: 40
                    fillMode: Image.PreserveAspectFit
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    font.pixelSize: 14
                    color: "#1A1D23"
                    text: {
                        if (draftUserId < 0)
                            return "未录入 人脸"
                        var u = snap.map
                        if (u && u.hasFace && u.faceIds && u.faceIds.length)
                            return "已录入 人脸 #" + u.faceIds[0]
                        return "未录入 人脸"
                    }
                }
                Button {
                    text: root.editingExisting ? "重录" : "添加"
                    font.pixelSize: 14
                    onClicked: {
                        errText.visible = false
                        ensureDraftUser()
                        root._pendingSubFlow = true
                        root.hideForSubFlow()
                        root.requestAddFace()
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 12

                Image {
                    source: root.iconBase + "fingeradd.png"
                    width: 40
                    height: 40
                    fillMode: Image.PreserveAspectFit
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    font.pixelSize: 14
                    color: "#1A1D23"
                    text: {
                        if (draftUserId < 0)
                            return "未录入 指纹"
                        var u = snap.map
                        if (u && u.hasFingerprint && u.fingerprintIds && u.fingerprintIds.length)
                            return "已录入 指纹 #" + u.fingerprintIds[0]
                        return "未录入 指纹"
                    }
                }
                Button {
                    text: root.editingExisting ? "重录" : "添加"
                    font.pixelSize: 14
                    onClicked: {
                        errText.visible = false
                        ensureDraftUser()
                        root._pendingSubFlow = true
                        root.hideForSubFlow()
                        root.requestAddFingerprint()
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 12

                Image {
                    source: root.iconBase + "add.png"
                    width: 40
                    height: 40
                    fillMode: Image.PreserveAspectFit
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    font.pixelSize: 14
                    color: "#1A1D23"
                    text: {
                        if (draftUserId < 0)
                            return "未录入 密码"
                        var u = snap.map
                        if (u && u.hasPin)
                            return "已录入 密码"
                        return "未录入 密码"
                    }
                }
                Button {
                    text: "设置"
                    font.pixelSize: 14
                    onClicked: {
                        errText.visible = false
                        ensureDraftUser()
                        root._pendingSubFlow = true
                        root.hideForSubFlow()
                        root.requestAddPassword()
                    }
                }
            }

            Label {
                id: errText
                visible: false
                text: ""
                color: "#FF3B30"
                font.pixelSize: 13
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }

            Button {
                visible: !root.editingExisting
                Layout.fillWidth: true
                Layout.preferredHeight: 46
                text: "管理用户"
                font.pixelSize: 15
                font.bold: true
                flat: true
                contentItem: Text {
                    text: parent.text
                    font: parent.font
                    color: "#2563EB"
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
                background: Rectangle {
                    radius: 10
                    color: parent.down ? "#DBEAFE" : "#EFF6FF"
                    border.width: 1
                    border.color: "#2563EB"
                }
                onClicked: root.openManageUserList()
            }

            Button {
                visible: root.editingExisting
                Layout.fillWidth: true
                Layout.preferredHeight: 48
                text: "删除此用户"
                font.pixelSize: 16
                font.bold: true
                background: Rectangle {
                    radius: 12
                    color: parent.down ? "#B91C1C" : "#DC2626"
                }
                contentItem: Text {
                    text: parent.text
                    font: parent.font
                    color: "#FFFFFF"
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
                onClicked: root.deleteCurrentUser()
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 12

                Button {
                    text: "取消"
                    Layout.fillWidth: true
                    Layout.preferredHeight: 52
                    font.pixelSize: 17
                    font.bold: true
                    background: Rectangle {
                        radius: 12
                        color: parent.down ? "#D70015" : "#FF3B30"
                    }
                    contentItem: Text {
                        text: parent.text
                        font: parent.font
                        color: "#FFFFFF"
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                    onClicked: root.cancelUser()
                }

                Button {
                    text: "保存"
                    Layout.fillWidth: true
                    Layout.preferredHeight: 52
                    font.pixelSize: 17
                    font.bold: true
                    background: Rectangle {
                        radius: 12
                        color: parent.down ? "#15803D" : "#22C55E"
                    }
                    contentItem: Text {
                        text: parent.text
                        font: parent.font
                        color: "#FFFFFF"
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                    onClicked: root.saveUser()
                }
            }
        }

        // ── 用户列表页 ───────────────────────────────────
        ColumnLayout {
            anchors.fill: parent
            visible: root.showUserListPage
            spacing: 12

            RowLayout {
                Layout.fillWidth: true
                Button {
                    text: "‹ 返回"
                    font.pixelSize: 14
                    flat: true
                    onClicked: root.leaveListToNewUserForm()
                }
                Item {
                    Layout.fillWidth: true
                }
            }

            Label {
                text: "用户列表"
                font.pixelSize: 20
                font.bold: true
                color: "#1A1D23"
            }

            Label {
                visible: userListModel.count === 0
                text: "暂无用户，请先新建用户"
                font.pixelSize: 14
                color: "#7A8499"
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }

            ScrollView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

                ListView {
                    id: userListView
                    anchors.fill: parent
                    model: userListModel
                    spacing: 8

                    delegate: Rectangle {
                        width: userListView.width
                        height: rowL.implicitHeight + 16
                        radius: 12
                        color: "#FFFFFF"
                        border.width: 1
                        border.color: "#E5E7EB"

                        RowLayout {
                            id: rowL
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            anchors.margins: 12
                            spacing: 10

                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2
                                Label {
                                    text: (model.uname && model.uname.length) ? model.uname : ("用户 #" + model.uid)
                                    font.pixelSize: 16
                                    font.bold: true
                                    color: "#1A1D23"
                                    elide: Text.ElideRight
                                    Layout.fillWidth: true
                                }
                                Label {
                                    text: model.isAdm ? "管理员 · 编号 " + model.uid : "编号 " + model.uid
                                    font.pixelSize: 12
                                    color: "#7A8499"
                                }
                            }

                            Button {
                                text: "管理"
                                font.pixelSize: 14
                                Layout.preferredWidth: 72
                                Layout.preferredHeight: 36
                                background: Rectangle {
                                    radius: 8
                                    color: parent.down ? "#1D4ED8" : "#2563EB"
                                }
                                contentItem: Text {
                                    text: parent.text
                                    font: parent.font
                                    color: "#FFFFFF"
                                    horizontalAlignment: Text.AlignHCenter
                                    verticalAlignment: Text.AlignVCenter
                                }
                                onClicked: root.openEditExistingUser(model.uid)
                            }
                        }
                    }
                }
            }
        }
    }

    FloatingNameKeyboard {
        id: nameKb
        z: 2000
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.horizontalCenterOffset: nameKb.dragOffsetX
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 8 + nameKb.dragOffsetY
        width: parent.width - 24
    }
}
