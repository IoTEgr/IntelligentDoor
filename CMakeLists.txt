cmake_minimum_required(VERSION 3.14)

project(IntelligentDoor VERSION 0.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Qt5 需要 AUTOMOC/AUTORCC/AUTOUIC
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

# ── Qt5 模块 ──────────────────────────────────────────────
find_package(Qt5 5.15 REQUIRED COMPONENTS
    Core
    Gui
    Quick
    Network
    Sql
    QuickControls2
)
# SerialPort 在树莓派上必需，桌面端可选
find_package(Qt5 QUIET COMPONENTS SerialPort)
find_package(Qt5 QUIET COMPONENTS VirtualKeyboard)

# ── 外部库检测 ────────────────────────────────────────────
# OpenCV (人脸识别)
# 不在此处强制 components —— 部分 buildroot OpenCV4 没构建 objdetect/face,
# 强制 components 会导致 find_package 整组失败。改为后续基于头文件存在性
# 单独探测每个子模块并定义对应宏。
find_package(OpenCV 4 QUIET)
if(NOT OpenCV_FOUND)
    find_package(OpenCV QUIET)
endif()

# GStreamer (摄像头管道 + RTP 音视频传输) —— 核心必须
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
    # 必需：核心库 + appsink (OpenCV AI 帧消费) + video (GstVideoInfo 帧解析)
    pkg_check_modules(GST QUIET
        gstreamer-1.0
        gstreamer-app-1.0
        gstreamer-video-1.0
    )

    # 可选：GL 集成（qmlglsink/glupload 走 GPU 零拷贝路径）
    # 部分 buildroot 没编 gstreamer-gl，此处独立探测，缺失时降级到 CPU 路径
    pkg_check_modules(GST_GL QUIET gstreamer-gl-1.0)
endif()

# ── C++ 源文件 ────────────────────────────────────────────
set(CPP_SOURCES
    main.cpp
    src/NtpService.h          src/NtpService.cpp
    src/FingerprintService.h  src/FingerprintService.cpp
    src/UserService.h         src/UserService.cpp
    src/CameraService.h       src/CameraService.cpp
    src/FaceRknnEngine.h      src/FaceRknnEngine.cpp
    src/FaceRecognitionService.h src/FaceRecognitionService.cpp
    src/IntercomService.h     src/IntercomService.cpp
    src/GpioService.h         src/GpioService.cpp
    src/Zw101TouchService.h   src/Zw101TouchService.cpp
    src/TtsService.h          src/TtsService.cpp
)

# ── QML 资源文件 ──────────────────────────────────────────
# 注意：单独使用 qml/**/*.qml 时，CMake 往往不会匹配 qml/Main.qml（根目录下的 .qml），
# 会导致 qrc 缺少入口文件 → QQmlApplicationEngine 报 qrc:/qml/Main.qml 不存在。
file(GLOB QML_TOP RELATIVE ${CMAKE_CURRENT_SOURCE_DIR}
    "qml/*.qml"
)
file(GLOB_RECURSE QML_SUB RELATIVE ${CMAKE_CURRENT_SOURCE_DIR}
    "qml/**/*.qml"
)
set(QML_FILES ${QML_TOP} ${QML_SUB})
list(REMOVE_DUPLICATES QML_FILES)
file(GLOB_RECURSE RES_FILES
    RELATIVE ${CMAKE_CURRENT_SOURCE_DIR}
    qml/assets/*.png
    qml/assets/*.jpg
    qml/assets/*.wav
)

# 生成 qml.qrc
set(QRC_CONTENT "<!DOCTYPE RCC><RCC version=\"1.0\">\n<qresource>\n")
foreach(f ${QML_FILES} ${RES_FILES})
    string(APPEND QRC_CONTENT "  <file>${f}</file>\n")
endforeach()
string(APPEND QRC_CONTENT "</qresource>\n</RCC>")
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/qml.qrc "${QRC_CONTENT}")

add_executable(appIntelligentDoor
    ${CPP_SOURCES}
    ${CMAKE_CURRENT_BINARY_DIR}/qml.qrc
)

target_include_directories(appIntelligentDoor PRIVATE src)

# ── 链接库 ────────────────────────────────────────────────
target_link_libraries(appIntelligentDoor PRIVATE
    Qt5::Core
    Qt5::Gui
    Qt5::Quick
    Qt5::Network
    Qt5::Sql
    Qt5::QuickControls2
)

if(Qt5VirtualKeyboard_FOUND)
    target_link_libraries(appIntelligentDoor PRIVATE Qt5::VirtualKeyboard)
    target_compile_definitions(appIntelligentDoor PRIVATE HAS_QT_VIRTUALKEYBOARD)
    message(STATUS "Qt VirtualKeyboard: linked (set QT_IM_MODULE=qtvirtualkeyboard at runtime)")
else()
    message(STATUS "Qt VirtualKeyboard: NOT FOUND — install qt5-virtualkeyboard / Qt5VirtualKeyboard for on-screen keyboard")
endif()

# 条件链接 SerialPort
if(Qt5SerialPort_FOUND)
    target_link_libraries(appIntelligentDoor PRIVATE Qt5::SerialPort)
    target_compile_definitions(appIntelligentDoor PRIVATE HAS_SERIALPORT)
endif()

# 条件链接 OpenCV
if(OpenCV_FOUND)
    target_include_directories(appIntelligentDoor PRIVATE ${OpenCV_INCLUDE_DIRS})
    target_link_libraries(appIntelligentDoor PRIVATE ${OpenCV_LIBS})
    target_compile_definitions(appIntelligentDoor PRIVATE HAS_OPENCV)
    message(STATUS "OpenCV found: ${OpenCV_VERSION} (${OpenCV_INCLUDE_DIRS})")

    # ── 子模块单独探测 ────────────────────────────────────────────────────
    # 人脸级联检测（objdetect）—— 标准模块，但 buildroot 可能未编入
    find_path(_OCV_OBJDETECT_HDR
        NAMES opencv2/objdetect.hpp
        HINTS ${OpenCV_INCLUDE_DIRS}
        NO_DEFAULT_PATH
    )
    if(_OCV_OBJDETECT_HDR)
        target_compile_definitions(appIntelligentDoor PRIVATE HAS_OPENCV_OBJDETECT)
        message(STATUS "  OpenCV objdetect: enabled")
    else()
        message(WARNING "  OpenCV objdetect: NOT FOUND - face detection disabled")
    endif()

    # 人脸识别 LBPH（face contrib 模块）—— 通常需要 opencv_contrib
    find_path(_OCV_FACE_HDR
        NAMES opencv2/face.hpp
        HINTS ${OpenCV_INCLUDE_DIRS}
        NO_DEFAULT_PATH
    )
    if(_OCV_FACE_HDR)
        target_compile_definitions(appIntelligentDoor PRIVATE HAS_OPENCV_FACE)
        message(STATUS "  OpenCV face   : enabled (optional legacy)")
    else()
        message(STATUS "  OpenCV face   : NOT FOUND (ArcFace 流水线不依赖)")
    endif()

    # RKNN（板端 NPU）：与 rknpu2 安装到 staging 的 rknn_api + librknnrt 对齐
    find_path(_RKNN_API_HDR rknn_api.h
        PATHS
            "${CMAKE_SYSROOT}/usr/include/rknn"
            "${CMAKE_CURRENT_SOURCE_DIR}/../../external/rknpu2/runtime/RK356X/Linux/librknn_api/include/rknn"
        NO_DEFAULT_PATH
    )
    find_library(_RKNN_RT_LIB rknnrt
        PATHS
            "${CMAKE_SYSROOT}/usr/lib"
        NO_DEFAULT_PATH
    )
    if(_RKNN_API_HDR AND _RKNN_RT_LIB)
        get_filename_component(_RKNN_INCLUDE_ROOT "${_RKNN_API_HDR}" DIRECTORY)
        target_include_directories(appIntelligentDoor PRIVATE "${_RKNN_INCLUDE_ROOT}")
        target_link_libraries(appIntelligentDoor PRIVATE "${_RKNN_RT_LIB}")
        target_compile_definitions(appIntelligentDoor PRIVATE HAS_RKNN)
        message(STATUS "  RKNN runtime  : enabled (${_RKNN_RT_LIB})")
    else()
        message(STATUS "  RKNN runtime  : NOT FOUND (仅桌面/无 sysroot 构建；人脸 RKNN 禁用)")
    endif()
else()
    message(WARNING "OpenCV not found - face recognition disabled")
endif()

# 条件链接 GStreamer —— 摄像头服务必需
if(GST_FOUND)
    target_include_directories(appIntelligentDoor PRIVATE ${GST_INCLUDE_DIRS})
    target_link_libraries(appIntelligentDoor PRIVATE ${GST_LIBRARIES})
    target_compile_definitions(appIntelligentDoor PRIVATE HAS_GSTREAMER)
    message(STATUS "GStreamer found: camera pipeline + RTP enabled")
    message(STATUS "  GStreamer include: ${GST_INCLUDE_DIRS}")
    message(STATUS "  GStreamer libs:    ${GST_LIBRARIES}")

    # 可选：GL 直渲（qmlglsink + glupload）。缺失时 CameraService 走 CPU 路径
    if(GST_GL_FOUND)
        target_include_directories(appIntelligentDoor PRIVATE ${GST_GL_INCLUDE_DIRS})
        target_link_libraries(appIntelligentDoor PRIVATE ${GST_GL_LIBRARIES})
        target_compile_definitions(appIntelligentDoor PRIVATE HAS_GST_GL)
        message(STATUS "  GStreamer GL : enabled (qmlglsink GPU path)")
    else()
        message(STATUS "  GStreamer GL : NOT FOUND - CameraService falls back to CPU appsink path")
    endif()
else()
    # 摄像头服务依赖 GStreamer 核心库，无 GStreamer 无法构建
    message(FATAL_ERROR
        "GStreamer not found but CameraService requires it. "
        "Need: gstreamer-1.0 gstreamer-app-1.0 gstreamer-video-1.0 (.pc files). "
        "On host: install libgstreamer1.0-dev libgstreamer-plugins-base1.0-dev. "
        "On buildroot: enable BR2_PACKAGE_GSTREAMER1 + gst1-plugins-base."
    )
endif()

# ── 头文件搜索路径 ────────────────────────────────────────
target_include_directories(appIntelligentDoor PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)

install(TARGETS appIntelligentDoor
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
