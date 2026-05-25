// CameraPanel.qml
// 左侧摄像头画面组件 —— 双路径自适应（GPU qmlglsink / CPU image provider）
//
// 路径 A（C++ 编译时 HAS_GST_GL）：
//   v4l2src (DMA-BUF) → tee → glupload → qmlglsink → Qt Quick GL 场景
//   QML 通过 bindVideoItem() 把 GL 容器绑定为 qmlglsink widget。
//
// 路径 B（无 gstreamer-gl）：
//   v4l2src → videoconvert → BGR appsink → QImage → image://camera/<seq>
//   QML 用普通 Image 元素通过 image provider 拉帧（CameraService.frameUrl
//   每帧自增触发重新加载）。
//
// 选择由 CameraService.hasGlPath 决定，对外接口完全一致。
import QtQuick 2.15
// GstGLVideoItem 由 qmlglsink 所属的 GStreamer qmlgl 插件在运行时注册。
// main.cpp 在 QQmlApplicationEngine 创建前通过 gst_plugin_feature_load("qmlglsink")
// 确保 org.freedesktop.gstreamer.GLVideoItem 模块在 QML 解析时已就绪。
// 若插件不可用，CAMERA_FORCE_CPU=1 被设置，hasGlPath=false，此 Item 不可见也不渲染。
import org.freedesktop.gstreamer.GLVideoItem 1.0

Item {
    id: root

    property bool useLiveCamera: CameraService.active

    // ── 路径 A：GL 视频容器（qmlglsink 的 widget 绑定目标）─────────────────
    // 使用 GstGLVideoItem 而非普通 Item：
    //   - 实现了 GstGLVideoItemInterface，qmlglsink 的 "widget" 属性可安全绑定
    //   - 普通 QQuickItem 传入时 Rockchip BSP qmlglsink 的强转不检查 null → SIGSEGV
    // hasGlPath 在 GL 管道崩溃降级后变为 false（NOTIFY），visible 绑定自动隐藏此容器。
    GstGLVideoItem {
        id: videoContainer
        objectName: "cameraVideoContainer"
        anchors.fill: parent
        visible: root.useLiveCamera && CameraService.hasGlPath
    }

    // ── 路径 B：CPU image provider 渲染（QImage → QML Image）─────────────
    Image {
        id: cpuImage
        anchors.fill: parent
        visible: root.useLiveCamera && !CameraService.hasGlPath
        fillMode: Image.PreserveAspectFit
        smooth: true
        cache: false
        asynchronous: false
        // CameraService.frameUrl 形如 "image://camera/<seq>"，每帧 seq 自增
        // 触发 Image 重新 request，从而拉取最新一帧
        source: CameraService.frameUrl
    }

    Component.onCompleted: {
        if (CameraService.hasCamera) {
            if (CameraService.hasGlPath) {
                // GPU 路径：先绑定 qmlglsink 再启动管道
                CameraService.bindVideoItem(videoContainer)
            }
            startTimer.start()
        }
    }

    // GL 路径崩溃降级后的处理：hasGlPathChanged 触发时重新检查是否需要绑定
    Connections {
        target: CameraService
        function onHasGlPathChanged() {
            // GL 降级为 CPU：cpuImage 的 source 绑定会自动生效，无需额外操作
            console.log("[CameraPanel] hasGlPath changed to " + CameraService.hasGlPath +
                        ", display mode updated")
        }
        function onActiveChanged() {
            if (CameraService.active) {
                console.log("[CameraPanel] camera active → passive face watch")
                FaceRecognitionService.startPassiveWatch()
            }
        }
    }

    // ── 录入：网格 + 扫描线（不显示 YOLO 框，避免框不跟脸）────────────────
    Item {
        id: enrollScanHud
        anchors.fill: parent
        z: 11
        visible: CameraService.active
                 && (FaceRecognitionService.enrolling
                     || (FaceRecognitionService.faceInView && !FaceRecognitionService.enrolling))
        clip: true

        readonly property int gridCols: 8
        readonly property int gridRows: 10

        Repeater {
            model: enrollScanHud.gridCols + 1
            Rectangle {
                x: index * (enrollScanHud.width / enrollScanHud.gridCols)
                width: 1
                height: enrollScanHud.height
                color: "#402563EB"
            }
        }
        Repeater {
            model: enrollScanHud.gridRows + 1
            Rectangle {
                y: index * (enrollScanHud.height / enrollScanHud.gridRows)
                width: enrollScanHud.width
                height: 1
                color: "#402563EB"
            }
        }

        Rectangle {
            id: enrollScanBeam
            width: parent.width
            height: Math.max(3, parent.height * 0.06)
            y: 0
            gradient: Gradient {
                GradientStop { position: 0.0; color: "#002563EB" }
                GradientStop { position: 0.5; color: "#992563EB" }
                GradientStop { position: 1.0; color: "#002563EB" }
            }
        }

        SequentialAnimation {
            id: enrollScanLoop
            loops: Animation.Infinite
            running: false
            NumberAnimation {
                target: enrollScanBeam
                property: "y"
                from: 0
                to: enrollScanHud.height - enrollScanBeam.height
                duration: 2200
                easing.type: Easing.InOutSine
            }
            PropertyAction {
                target: enrollScanBeam
                property: "y"
                value: 0
            }
        }

        function restartScanFromTop() {
            enrollScanLoop.stop()
            enrollScanBeam.y = 0
            enrollScanLoop.start()
        }

        onVisibleChanged: {
            if (visible)
                Qt.callLater(enrollScanHud.restartScanFromTop)
            else
                enrollScanLoop.stop()
        }

        Connections {
            target: FaceRecognitionService
            function onEnrollingChanged() {
                if (FaceRecognitionService.enrolling && enrollScanHud.visible)
                    enrollScanHud.restartScanFromTop()
            }
        }

        Rectangle {
            anchors.centerIn: parent
            width: Math.min(parent.width, parent.height) * 0.72
            height: width * 1.15
            radius: 12
            color: "transparent"
            border.width: 2
            border.color: "#662563EB"
        }
    }

    // ── 人脸框 HUD（已改为扫描特效，不再绘制 YOLO 框）────────────────────
    Item {
        id: faceHud
        anchors.fill: parent
        z: 12
        visible: false

        // GL 路径下 AI 帧与 qmlglsink 同裁剪/分辨率，归一化框可直接映射；CPU 回退仍用旧翻转以兼容 640×360。
        readonly property rect nrGeom: {
            var nr = FaceRecognitionService.faceRect
            if (!nr || nr.width <= 0 || nr.height <= 0)
                return Qt.rect(0, 0, 0, 0)
            var w = faceHud.width
            var h = faceHud.height
            if (CameraService.hasGlPath) {
                return Qt.rect(nr.x * w, nr.y * h, nr.width * w, nr.height * h)
            }
            var fx = 1.0 - nr.x - nr.width
            var fy = 1.0 - nr.y - nr.height
            return Qt.rect(fx * w, fy * h, nr.width * w, nr.height * h)
        }

        // 录入：白框；验证：检测中白框，识别通过为绿框+姓名，不匹配为红框。
        readonly property color hudBorderColor: {
            if (FaceRecognitionService.enrolling)
                return "#FFFFFF"
            if (FaceRecognitionService.verifyPreviewPass)
                return "#34C759"
            if (FaceRecognitionService.verifyPreviewSimilarity >= 0
                    && !FaceRecognitionService.verifyPreviewPass)
                return "#FF3B30"
            return "#FFFFFF"
        }

        Rectangle {
            x: faceHud.nrGeom.x
            y: faceHud.nrGeom.y
            width: faceHud.nrGeom.width
            height: faceHud.nrGeom.height
            visible: faceHud.nrGeom.width > 4 && faceHud.nrGeom.height > 4
            color: "transparent"
            border.width: 3
            border.color: faceHud.hudBorderColor
            radius: 6
        }

        Rectangle {
            id: tagBg
            readonly property string hudLine: {
                if (FaceRecognitionService.enrolling)
                    return "录入中"
                if (FaceRecognitionService.verifyPreviewPass) {
                    var name = FaceRecognitionService.verifyPreviewMatchedName
                    if (name && name.length > 0)
                        return name
                    return "验证通过"
                }
                if (FaceRecognitionService.verifyPreviewSimilarity >= 0
                        && !FaceRecognitionService.verifyPreviewPass)
                    return "未知人员"
                return ""
            }

            height: visible ? tagTxt.implicitHeight + 12 : 0
            width: visible ? Math.min(faceHud.width - 16, Math.max(tagTxt.implicitWidth + 24, 72)) : 0
            x: faceHud.nrGeom.x + faceHud.nrGeom.width / 2 - width / 2
            y: Math.max(8, faceHud.nrGeom.y - height - 6)
            radius: 10
            color: "#FFFFFF"
            border.width: 1
            border.color: "#59CCCCCC"
            visible: faceHud.nrGeom.width > 4 && tagBg.hudLine.length > 0

            Text {
                id: tagTxt
                anchors.centerIn: parent
                text: tagBg.hudLine
                color: "#1C1C1E"
                font.pixelSize: 13
                font.bold: true
                horizontalAlignment: Text.AlignHCenter
                width: parent.width - 16
            }
        }
    }

    Timer {
        id: startTimer
        interval: 300
        repeat: false
        onTriggered: {
            console.log("[CameraPanel] Starting GStreamer pipeline (glPath=" +
                        CameraService.hasGlPath + ")")
            CameraService.start()
        }
    }

    // ── 占位背景（无摄像头/未启动时显示）───────────────────────────────────
    Rectangle {
        id: placeholder
        anchors.fill: parent
        color: "#0D1117"
        visible: !root.useLiveCamera

        // 扫描线动效
        Rectangle {
            id: scanLine
            width: parent.width; height: 2
            color: "#2080FF"; opacity: 0.35; y: 0

            SequentialAnimation on y {
                running: placeholder.visible
                loops: Animation.Infinite
                NumberAnimation { to: placeholder.height; duration: 2800; easing.type: Easing.InOutSine }
                NumberAnimation { to: 0; duration: 0 }
            }
        }

        // 网格线
        Canvas {
            anchors.fill: parent; opacity: 0.06
            onPaint: {
                const ctx = getContext("2d")
                const step = 32
                ctx.strokeStyle = "#FFFFFF"; ctx.lineWidth = 0.5
                for (let x = 0; x <= width; x += step) {
                    ctx.beginPath(); ctx.moveTo(x, 0); ctx.lineTo(x, height); ctx.stroke()
                }
                for (let y = 0; y <= height; y += step) {
                    ctx.beginPath(); ctx.moveTo(0, y); ctx.lineTo(width, y); ctx.stroke()
                }
            }
        }

        // 摄像头图标
        Column {
            anchors.centerIn: parent; spacing: 12

            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                text: "📷"; font.pixelSize: 48
            }

            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                text: CameraService.statusText
                color: "#7A8BA0"
                font.pixelSize: 16
            }

            Row {
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: 5
                Repeater {
                    model: 3
                    Rectangle {
                        id: dotItem
                        property int index: model.index
                        width: 6; height: 6; radius: 3
                        color: "#2080FF"; opacity: 0.3

                        SequentialAnimation on opacity {
                            running: placeholder.visible
                            loops: Animation.Infinite
                            PauseAnimation  { duration: dotItem.index * 300 }
                            NumberAnimation { to: 1.0; duration: 400 }
                            NumberAnimation { to: 0.3; duration: 400 }
                        }
                    }
                }
            }
        }
    }

    // ── REC 角标 ────────────────────────────────────────────────────────────
    Row {
        anchors { top: parent.top; left: parent.left; margins: 12 }
        spacing: 6
        visible: root.useLiveCamera

        Rectangle {
            width: 8; height: 8; radius: 4; color: "#FF3B30"
            SequentialAnimation on opacity {
                running: root.useLiveCamera; loops: Animation.Infinite
                NumberAnimation { to: 0; duration: 600 }
                NumberAnimation { to: 1; duration: 600 }
            }
        }
        Text { text: "REC"; color: "#FF3B30"; font { pixelSize: 11; bold: true } }
    }

    // ── 时间戳水印 ──────────────────────────────────────────────────────────
    Text {
        id: tsText
        anchors { bottom: parent.bottom; left: parent.left; margins: 10 }
        text: Qt.formatDateTime(new Date(), "yyyy-MM-dd  hh:mm:ss")
        color: "#80FFFFFF"; font.pixelSize: 13

        Timer {
            interval: 1000; running: true; repeat: true
            onTriggered: tsText.text = Qt.formatDateTime(new Date(), "yyyy-MM-dd  hh:mm:ss")
        }
    }

    // ── 实测帧率（appsink 采样）───────────────────────────────────────────────
    Text {
        anchors { bottom: parent.bottom; right: parent.right; margins: 10 }
        text: {
            if (!CameraService.active)
                return ""
            var fps = CameraService.measuredFps
            var s = (Math.round(fps * 10) / 10).toFixed(1)
            return CameraService.captureWidth + "×" + CameraService.captureHeight
                   + " · " + s + " fps"
        }
        color: "#80FFFFFF"; font.pixelSize: 13
    }
}
