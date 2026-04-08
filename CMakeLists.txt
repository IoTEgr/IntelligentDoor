cmake_minimum_required(VERSION 3.16)

project(SmartHomePanel VERSION 0.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 REQUIRED COMPONENTS Quick VirtualKeyboard)

qt_standard_project_setup(REQUIRES 6.10)

qt_add_executable(appSmartHomePanel
    main.cpp
)
file(GLOB_RECURSE ALL_RES
    RELATIVE ${CMAKE_CURRENT_SOURCE_DIR}
    qml/assets/*.png
    qml/assets/*.jpg
    qml/assets/*.wav
)
qt_add_qml_module(appSmartHomePanel
    URI SmartHomePanel
    QML_FILES
        qml/Main.qml
        qml/layouts/MainLayout.qml
        qml/components/CardContainer.qml
        qml/components/ActionButton.qml
        qml/components/CameraPanel.qml
        qml/components/ClockPanel.qml
        qml/components/ButtonPanel.qml
        qml/pages/HomePage.qml
    RESOURCES ${ALL_RES}
)

# Qt for iOS sets MACOSX_BUNDLE_GUI_IDENTIFIER automatically since Qt 6.1.
# If you are developing for iOS or macOS you should consider setting an
# explicit, fixed bundle identifier manually though.
set_target_properties(appSmartHomePanel PROPERTIES
#    MACOSX_BUNDLE_GUI_IDENTIFIER com.example.appSmartHomePanel
    MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
    MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}
    MACOSX_BUNDLE TRUE
    WIN32_EXECUTABLE TRUE
)

target_link_libraries(appSmartHomePanel
    PRIVATE Qt6::Quick Qt6::VirtualKeyboard
)

install(TARGETS appSmartHomePanel
    BUNDLE DESTINATION .
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
# macOS: 每次编译后用开发者证书重新签名，保持签名身份稳定，避免 TCC 权限每次弹窗
if(APPLE)
    add_custom_command(TARGET app${PROJECT_NAME} POST_BUILD
        COMMAND codesign --force --deep --sign EB50180745CE790FB0E60DC45AE6F42808D7F494 $<TARGET_BUNDLE_DIR:app${PROJECT_NAME}>
        COMMENT "Re-signing app${PROJECT_NAME}.app with developer identity..."
    )
endif()