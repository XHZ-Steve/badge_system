cmake_minimum_required(VERSION 3.16)
project(BadgeSystem LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC OFF)

find_package(Qt6 REQUIRED COMPONENTS Sql Widgets Gui PrintSupport Concurrent Network Multimedia MultimediaWidgets HttpServer)
find_package(ZLIB REQUIRED)

# Keep the Windows resource compiler in the same MinGW toolchain as C++.
# A different windres found earlier on PATH can fail while preprocessing Qt's flags.
if(WIN32 AND MINGW)
    get_filename_component(BADGE_MINGW_BIN_DIR "${CMAKE_CXX_COMPILER}" DIRECTORY)
    set(BADGE_WINDRES "${BADGE_MINGW_BIN_DIR}/windres.exe")
    if(EXISTS "${BADGE_WINDRES}")
        set(CMAKE_RC_COMPILER "${BADGE_WINDRES}" CACHE FILEPATH
            "Resource compiler matching the active MinGW toolchain" FORCE)
    endif()
    enable_language(RC)
endif()

set(BADGE_INCLUDE_DIRS
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/core"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/network"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/mainwindow"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/widgets"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/dialogs"
)

add_executable(BadgeSystem WIN32
    src/main.cpp
    src/network/taskproto.h
    src/network/taskproto.cpp
    src/core/dbmanager.h
    src/core/dbmanager.cpp
    src/core/student.h
    src/core/personhistory.h
    src/core/xlsxreader.h
    src/core/xlsxreader.cpp
    src/core/accesscontrolimport.h
    src/core/accesscontrolimport.cpp
    src/core/photoimporter.h
    src/core/photoimporter.cpp
    src/core/rosterimporter.h
    src/core/rosterimporter.cpp
    src/core/rosterstaging.h
    src/core/rosterstaging.cpp
    src/core/badgemaker.h
    src/core/badgemaker.cpp
    src/network/netserver.h
    src/network/netserver.cpp
    src/network/netclient.h
    src/network/netclient.cpp
    src/network/proofuploadserver.h
    src/network/proofuploadserver.cpp
    src/network/mobileregistrationserver.h
    src/network/mobileregistrationserver.cpp
    src/ui/widgets/tableheaderbehavior.h
    src/ui/widgets/tableheaderbehavior.cpp
    src/ui/widgets/tablestatusdelegate.h
    src/ui/widgets/tablestatusdelegate.cpp
    src/ui/widgets/uikit.h
    src/ui/widgets/uikit.cpp
    src/ui/widgets/commandpalette.h
    src/ui/widgets/commandpalette.cpp
    src/ui/widgets/operationlogview.h
    src/ui/widgets/operationlogview.cpp
    src/ui/mainwindow/mainwindow.h
    src/ui/mainwindow/mainwindow.cpp
    src/ui/mainwindow/mainwindow_history.cpp
    src/ui/mainwindow/mainwindow_roster.cpp
    src/ui/mainwindow/mainwindow_spreadsheet.cpp
    src/ui/mainwindow/mainwindow_database.cpp
    src/ui/mainwindow/mainwindow_layout.cpp
    src/ui/mainwindow/mainwindow_settings.cpp
    src/ui/mainwindow/mainwindow_personnel_ui.cpp
    src/ui/mainwindow/mainwindow_personnel.cpp
    src/ui/mainwindow/mainwindow_personnel_import.cpp
    src/ui/mainwindow/mainwindow_filters.cpp
    src/core/studentfilter.h
    src/core/studentfilter.cpp
    src/ui/mainwindow/mainwindow_task_ui.cpp
    src/ui/mainwindow/mainwindow_registration_ui.cpp
    src/ui/mainwindow/mainwindow_badge_ui.cpp
    src/ui/mainwindow/mainwindow_media.cpp
    src/ui/mainwindow/mainwindow_face.cpp
    src/ui/mainwindow/mainwindow_web_registration.cpp
    src/ui/dialogs/studentdialog.h
    src/ui/dialogs/studentdialog.cpp
    src/core/studentimport.h
    src/core/studentimport.cpp
    src/ui/widgets/studenttableutils.h
    src/ui/widgets/studenttableutils.cpp
    src/ui/widgets/tasktableutils.h
    src/ui/widgets/tasktableutils.cpp
    src/ui/widgets/badgepreviewwidgets.h
    src/ui/widgets/badgepreviewwidgets.cpp
    src/ui/widgets/badgetaglineedit.h
    src/ui/widgets/badgetaglineedit.cpp
    src/ui/widgets/combofilter.h
    src/ui/widgets/combofilter.cpp
    src/ui/dialogs/printpreviewdialog.h
    src/ui/dialogs/printpreviewdialog.cpp
    src/network/registrationqr.h
    src/network/registrationqr.cpp
    src/network/registrationqrlink.h
    src/network/registrationqrlink.cpp
    src/ui/dialogs/registrationqrprintdialog.h
    src/ui/dialogs/registrationqrprintdialog.cpp
    third_party/qrcodegen/qrcodegen.hpp
    third_party/qrcodegen/qrcodegen.cpp
    src/ui/dialogs/roledialog.h
    src/ui/dialogs/roledialog.cpp
    src/network/networkaddresses.h
    src/network/networkaddresses.cpp
    resources/resources.qrc
    resources/ui_icons.qrc
)

target_include_directories(BadgeSystem PRIVATE ${BADGE_INCLUDE_DIRS})

if(WIN32)
    target_sources(BadgeSystem PRIVATE resources/app_icon.rc)
endif()

set_property(TARGET BadgeSystem APPEND PROPERTY LINK_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/tools/face_lookup.py"
    "${CMAKE_CURRENT_SOURCE_DIR}/tools/setup-face-registration.ps1"
    "${CMAKE_CURRENT_SOURCE_DIR}/tools/setup-web-camera.ps1")
add_custom_command(TARGET BadgeSystem POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:BadgeSystem>/tools"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/face_lookup.py"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/setup-face-registration.ps1"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/setup-web-camera.ps1"
        "$<TARGET_FILE_DIR:BadgeSystem>/tools/"
    VERBATIM)

target_link_libraries(BadgeSystem PRIVATE
    Qt6::Widgets
    Qt6::HttpServer
    Qt6::Sql
    Qt6::Gui
    Qt6::PrintSupport
    Qt6::Concurrent
    Qt6::Network
    Qt6::Multimedia
    Qt6::MultimediaWidgets
    ZLIB::ZLIB
)

if(WIN32)
    target_link_libraries(BadgeSystem PRIVATE dwmapi)
endif()

include(CTest)
if(BUILD_TESTING)
    # Compile data/utility headers without database or network implementation dependencies.
    add_library(BadgeDomainHeadersCheck OBJECT tests/domain_headers_check.cpp)
    target_include_directories(BadgeDomainHeadersCheck PRIVATE ${BADGE_INCLUDE_DIRS})
    target_link_libraries(BadgeDomainHeadersCheck PRIVATE Qt6::Core Qt6::Gui)
    add_executable(BadgeSystemCoreTests
        tests/core_tests.cpp
        src/network/taskproto.h
        src/network/taskproto.cpp
        src/core/dbmanager.h
        src/core/dbmanager.cpp
        src/core/accesscontrolimport.h
        src/core/accesscontrolimport.cpp
        src/core/photoimporter.h
        src/core/photoimporter.cpp
        src/core/badgemaker.h
        src/core/badgemaker.cpp
        src/core/rosterimporter.h
        src/core/rosterimporter.cpp
        src/core/rosterstaging.h
        src/core/rosterstaging.cpp
        src/core/xlsxreader.h
        src/core/xlsxreader.cpp
    )
    target_include_directories(BadgeSystemCoreTests PRIVATE ${BADGE_INCLUDE_DIRS})
    target_compile_definitions(BadgeSystemCoreTests PRIVATE
        BADGE_SYSTEM_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(BadgeSystemCoreTests PRIVATE Qt6::Core Qt6::Gui Qt6::Sql ZLIB::ZLIB)
    add_test(NAME BadgeSystemCoreTests COMMAND BadgeSystemCoreTests)
    set_tests_properties(BadgeSystemCoreTests PROPERTIES TIMEOUT 30)
    add_test(NAME BadgeSystemCoreUnitTests COMMAND BadgeSystemCoreTests --unit-only)
    add_test(NAME BadgeSystemXlsxSamples COMMAND BadgeSystemCoreTests --xlsx-samples)
    add_executable(BadgeProofUploadTests
        tests/proof_upload_server_test.cpp
        src/network/proofuploadserver.h
        src/network/proofuploadserver.cpp
    )
    target_include_directories(BadgeProofUploadTests PRIVATE ${BADGE_INCLUDE_DIRS})
    target_link_libraries(BadgeProofUploadTests PRIVATE Qt6::Core Qt6::Gui Qt6::Network)
    add_test(NAME BadgeProofUploadTests COMMAND BadgeProofUploadTests)
    add_executable(BadgeMobileRegistrationTests
        tests/mobile_registration_server_test.cpp
        src/network/mobileregistrationserver.h
        src/network/mobileregistrationserver.cpp
    )
    target_include_directories(BadgeMobileRegistrationTests PRIVATE ${BADGE_INCLUDE_DIRS})
    target_link_libraries(BadgeMobileRegistrationTests PRIVATE Qt6::Core Qt6::Network)
    add_test(NAME BadgeMobileRegistrationTests COMMAND BadgeMobileRegistrationTests)
    add_executable(BadgeTableHeaderTests
        tests/table_header_behavior_test.cpp
        src/ui/widgets/tableheaderbehavior.h
        src/ui/widgets/tableheaderbehavior.cpp
    )
    target_include_directories(BadgeTableHeaderTests PRIVATE ${BADGE_INCLUDE_DIRS})
    target_link_libraries(BadgeTableHeaderTests PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets)
    add_test(NAME BadgeTableHeaderTests COMMAND BadgeTableHeaderTests)
    set_tests_properties(BadgeTableHeaderTests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=windows")
    add_executable(BadgePrintPreviewTests
        tests/print_preview_dialog_test.cpp
        src/ui/dialogs/printpreviewdialog.h
        src/ui/dialogs/printpreviewdialog.cpp
        src/ui/widgets/uikit.h
        src/ui/widgets/uikit.cpp
        src/ui/widgets/tableheaderbehavior.h
        src/ui/widgets/tableheaderbehavior.cpp
        src/ui/widgets/tablestatusdelegate.h
        src/ui/widgets/tablestatusdelegate.cpp
        resources/ui_icons.qrc
    )
    target_include_directories(BadgePrintPreviewTests PRIVATE ${BADGE_INCLUDE_DIRS})
    target_link_libraries(BadgePrintPreviewTests PRIVATE Qt6::Widgets Qt6::PrintSupport)
    if(WIN32)
        target_link_libraries(BadgePrintPreviewTests PRIVATE dwmapi)
    endif()
    add_test(NAME BadgePrintPreviewTests COMMAND BadgePrintPreviewTests)
    set_tests_properties(BadgePrintPreviewTests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=windows")
    add_executable(BadgeFilterWidgetsTests
        tests/badge_filter_widgets_test.cpp
        src/ui/widgets/badgetaglineedit.h
        src/ui/widgets/badgetaglineedit.cpp
        src/ui/widgets/combofilter.h
        src/ui/widgets/combofilter.cpp
    )
    target_include_directories(BadgeFilterWidgetsTests PRIVATE ${BADGE_INCLUDE_DIRS})
    target_link_libraries(BadgeFilterWidgetsTests PRIVATE Qt6::Widgets)
    add_test(NAME BadgeFilterWidgetsTests COMMAND BadgeFilterWidgetsTests)
    set_tests_properties(BadgeFilterWidgetsTests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=windows")
    add_executable(BadgePreviewWidgetsTests
        tests/badge_preview_widgets_test.cpp
        src/ui/widgets/badgepreviewwidgets.h
        src/ui/widgets/badgepreviewwidgets.cpp
        src/ui/widgets/uikit.h
        src/ui/widgets/uikit.cpp
        src/ui/widgets/tableheaderbehavior.h
        src/ui/widgets/tableheaderbehavior.cpp
        src/ui/widgets/tablestatusdelegate.h
        src/ui/widgets/tablestatusdelegate.cpp
        resources/ui_icons.qrc
    )
    target_include_directories(BadgePreviewWidgetsTests PRIVATE ${BADGE_INCLUDE_DIRS})
    target_link_libraries(BadgePreviewWidgetsTests PRIVATE Qt6::Widgets)
    if(WIN32)
        target_link_libraries(BadgePreviewWidgetsTests PRIVATE dwmapi)
    endif()
    add_test(NAME BadgePreviewWidgetsTests COMMAND BadgePreviewWidgetsTests)
    set_tests_properties(BadgePreviewWidgetsTests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=windows")
    add_executable(BadgeStudentImportTests
        tests/student_import_test.cpp
        src/core/dbmanager.h
        src/core/dbmanager.cpp
        src/network/taskproto.h
        src/network/taskproto.cpp
        src/core/studentimport.h
        src/core/studentimport.cpp
        src/core/xlsxreader.h
        src/core/xlsxreader.cpp
    )
    target_include_directories(BadgeStudentImportTests PRIVATE ${BADGE_INCLUDE_DIRS})
    target_link_libraries(BadgeStudentImportTests PRIVATE Qt6::Core Qt6::Sql ZLIB::ZLIB)
    add_test(NAME BadgeStudentImportTests COMMAND BadgeStudentImportTests)
    add_executable(BadgeStudentTableTests
        tests/student_table_utils_test.cpp
        src/ui/widgets/studenttableutils.h
        src/ui/widgets/studenttableutils.cpp
    )
    target_include_directories(BadgeStudentTableTests PRIVATE ${BADGE_INCLUDE_DIRS})
    target_link_libraries(BadgeStudentTableTests PRIVATE Qt6::Widgets)
    add_test(NAME BadgeStudentTableTests COMMAND BadgeStudentTableTests)
    set_tests_properties(BadgeStudentTableTests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=windows")
    add_executable(BadgeStudentDialogTests
        tests/student_dialog_test.cpp
        src/ui/dialogs/studentdialog.h
        src/ui/dialogs/studentdialog.cpp
        src/ui/widgets/combofilter.h
        src/ui/widgets/combofilter.cpp
        src/ui/widgets/badgetaglineedit.h
        src/ui/widgets/badgetaglineedit.cpp
        src/core/dbmanager.h
        src/core/dbmanager.cpp
        src/network/taskproto.h
        src/network/taskproto.cpp
        src/ui/widgets/uikit.h
        src/ui/widgets/uikit.cpp
        src/ui/widgets/tableheaderbehavior.h
        src/ui/widgets/tableheaderbehavior.cpp
        src/ui/widgets/tablestatusdelegate.h
        src/ui/widgets/tablestatusdelegate.cpp
        resources/ui_icons.qrc
    )
    target_include_directories(BadgeStudentDialogTests PRIVATE ${BADGE_INCLUDE_DIRS})
    target_link_libraries(BadgeStudentDialogTests PRIVATE Qt6::Widgets Qt6::Sql)
    if(WIN32)
        target_link_libraries(BadgeStudentDialogTests PRIVATE dwmapi)
    endif()
    add_test(NAME BadgeStudentDialogTests COMMAND BadgeStudentDialogTests)
    set_tests_properties(BadgeStudentDialogTests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=windows" TIMEOUT 15)
    add_executable(BadgeTaskTableTests
        tests/task_table_utils_test.cpp
        src/ui/widgets/tasktableutils.h
        src/ui/widgets/tasktableutils.cpp
    )
    target_include_directories(BadgeTaskTableTests PRIVATE ${BADGE_INCLUDE_DIRS})
    target_link_libraries(BadgeTaskTableTests PRIVATE Qt6::Widgets)
    add_test(NAME BadgeTaskTableTests COMMAND BadgeTaskTableTests)
    set_tests_properties(BadgeTaskTableTests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=windows")
    add_executable(BadgeStudentFilterTests
        tests/student_filter_test.cpp
        src/core/studentfilter.h
        src/core/studentfilter.cpp
    )
    target_include_directories(BadgeStudentFilterTests PRIVATE ${BADGE_INCLUDE_DIRS})
    target_link_libraries(BadgeStudentFilterTests PRIVATE Qt6::Core)
    add_test(NAME BadgeStudentFilterTests COMMAND BadgeStudentFilterTests)
    add_executable(BadgeNetworkDiscoveryConfirmTests
        tests/network_discovery_confirm_test.cpp
        src/network/netserver.h
        src/network/netserver.cpp
        src/network/netclient.h
        src/network/netclient.cpp
        src/network/taskproto.h
        src/network/taskproto.cpp
        src/network/networkaddresses.h
        src/network/networkaddresses.cpp
    )
    target_include_directories(BadgeNetworkDiscoveryConfirmTests PRIVATE ${BADGE_INCLUDE_DIRS})
    target_link_libraries(BadgeNetworkDiscoveryConfirmTests PRIVATE Qt6::Core Qt6::Network)
    add_test(NAME BadgeNetworkDiscoveryConfirmTests COMMAND BadgeNetworkDiscoveryConfirmTests)
    set_tests_properties(BadgeNetworkDiscoveryConfirmTests PROPERTIES TIMEOUT 20)
    add_test(NAME BadgeSystemRoleStartupManagement COMMAND BadgeSystem)
    set_tests_properties(BadgeSystemRoleStartupManagement PROPERTIES
        ENVIRONMENT "BADGE_UI_PREVIEW_PATH=${CMAKE_BINARY_DIR}/ui-tests/role-management.png;BADGE_UI_PREVIEW_ROLE=management;BADGE_UI_PREVIEW_THEME=dark;BADGE_UI_ROLE_TEST=1")
    add_test(NAME BadgeSystemRoleStartupRegistration COMMAND BadgeSystem)
    set_tests_properties(BadgeSystemRoleStartupRegistration PROPERTIES
        ENVIRONMENT "BADGE_UI_PREVIEW_PATH=${CMAKE_BINARY_DIR}/ui-tests/role-registration.png;BADGE_UI_PREVIEW_ROLE=registration;BADGE_UI_PREVIEW_THEME=dark;BADGE_UI_ROLE_TEST=1")
endif()

# ===== Windows 部署: 构建后自动把运行库放到 exe 旁, 保证双击即可运行 =====
if(WIN32)
    # Qt6_DIR = <prefix>/lib/cmake/Qt6  →  <prefix>/bin
    get_filename_component(QT_BIN_DIR "${Qt6_DIR}/../../../bin" ABSOLUTE)
    get_filename_component(MINGW_BIN_DIR "${CMAKE_CXX_COMPILER}" DIRECTORY)

    add_custom_command(TARGET BadgeSystem POST_BUILD
        # 1) Qt 运行库 + 插件 + 平台插件
        COMMAND "${QT_BIN_DIR}/windeployqt.exe" --no-translations --no-opengl-sw
            "$<TARGET_FILE:BadgeSystem>"
        # 2) 覆盖为与编译器匹配的 MinGW 运行库 (windeployqt 可能从 PATH 拷错版本)
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MINGW_BIN_DIR}/libgcc_s_seh-1.dll"
            "${MINGW_BIN_DIR}/libstdc++-6.dll"
            "${MINGW_BIN_DIR}/libwinpthread-1.dll"
            "$<TARGET_FILE_DIR:BadgeSystem>"
        # 3) 胸卡背景图 (走读.jpg / 住宿.jpg / 空白.png) 放到 exe 旁 resources/, 预览时加载
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_SOURCE_DIR}/resources"
            "$<TARGET_FILE_DIR:BadgeSystem>/resources"
        COMMENT "Deploying runtime DLLs + resources next to BadgeSystem.exe"
        VERBATIM)

    # MinGW 套件通常提供静态 libz.a，此时不需要 zlib DLL。
    # 只在 FindZLIB 实际找到动态库时部署，避免依赖未定义的 ZLIB_ROOT。
    get_target_property(ZLIB_IMPORTED_LOCATION ZLIB::ZLIB IMPORTED_LOCATION)
    if(ZLIB_IMPORTED_LOCATION AND ZLIB_IMPORTED_LOCATION MATCHES "\\.dll$")
        add_custom_command(TARGET BadgeSystem POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${ZLIB_IMPORTED_LOCATION}"
                "$<TARGET_FILE_DIR:BadgeSystem>"
            VERBATIM)
    endif()
endif()
