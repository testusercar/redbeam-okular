
include_directories(
  ${CMAKE_CURRENT_SOURCE_DIR}/..
  ${CMAKE_CURRENT_BINARY_DIR}/../
)

# okular

add_library(redbeamproject SHARED
   redbeamproject.cpp
   ../redbeam/redbeamprojectservice.cpp
   ../redbeam/redbeamprojectsession.cpp
   ../redbeam/redbeamprovider.cpp
   ../redbeam/redbeamsettingsservice.cpp
   ../redbeam/redbeamtakeoffinference.cpp
)
target_link_libraries(redbeamproject PUBLIC Qt6::Core Qt6::Gui Qt6::Network Qt6::Sql PRIVATE KF6::ConfigCore)
if (WIN32)
    target_link_libraries(redbeamproject PRIVATE Advapi32)
endif()
target_include_directories(redbeamproject PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/../redbeam)
set_target_properties(redbeamproject PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)

add_executable(redbeam-takeoff-worker ../redbeam/redbeamtakeoffworker.cpp)
target_link_libraries(redbeam-takeoff-worker PRIVATE Qt6::Core redbeamproject)
install(TARGETS redbeam-takeoff-worker ${KDE_INSTALL_TARGETS_DEFAULT_ARGS})
add_custom_command(TARGET redbeam-takeoff-worker POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/../redbeam/redbeamtakeoffonnxworker.py"
        "$<TARGET_FILE_DIR:redbeam-takeoff-worker>/redbeam-takeoff-onnx-worker.py")
install(PROGRAMS ../redbeam/redbeamtakeoffonnxworker.py
    DESTINATION ${KDE_INSTALL_BINDIR}
    RENAME redbeam-takeoff-onnx-worker.py)

add_executable(redbeam-takeoff-dataset-renderer ../redbeam/redbeamtakeoffdatasetrenderer.cpp)
target_link_libraries(redbeam-takeoff-dataset-renderer PRIVATE Qt6::Core Qt6::Gui Poppler::Qt6)
install(TARGETS redbeam-takeoff-dataset-renderer ${KDE_INSTALL_TARGETS_DEFAULT_ARGS})

set(okular_SRCS
   main.cpp
   okular_main.cpp
   redbeamdiagnostics.cpp
   redbeamdesignsystem.cpp
   redbeamprojectnavigation.cpp
   redbeamsettingspage.cpp
   redbeamworkspace.cpp
   ../redbeam/redbeamicons.cpp
   ../redbeam/redbeamicons.qrc
   shell.cpp
   shellutils.cpp
   welcomescreen.cpp

   ../gui/recentitemsmodel.cpp

   shell.qrc
   redbeamfonts.qrc
)

file(GLOB ICONS_SRCS "${CMAKE_CURRENT_SOURCE_DIR}/../icons/*-apps-okular.png")
ecm_add_app_icon(okular_SRCS ICONS ${ICONS_SRCS})

add_executable(okular ${okular_SRCS})

target_link_libraries(okular redbeamproject Qt6::Concurrent Qt6::Svg KF6::I18n KF6::Parts KF6::WindowSystem KF6::Crash KF6::IconThemes KF6::KIOGui)
if (TARGET Qt6::DBus)
    target_link_libraries(okular Qt6::DBus)
endif()
if (HAVE_X11)
    target_link_libraries(okular Qt6::GuiPrivate)
endif()

install(TARGETS okular ${KDE_INSTALL_TARGETS_DEFAULT_ARGS})

if(APPLE)
    set_target_properties(okular PROPERTIES
        MACOSX_BUNDLE_DISPLAY_NAME "Okular"
        MACOSX_BUNDLE_BUNDLE_NAME "Okular"
        MACOSX_BUNDLE_ICON_FILE "okular_SRCS"
        MACOSX_BUNDLE_LONG_VERSION_STRING "Okular ${RELEASE_SERVICE_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${RELEASE_SERVICE_VERSION_MAJOR}.${RELEASE_SERVICE_VERSION_MINOR}"
        MACOSX_BUNDLE_BUNDLE_VERSION "${RELEASE_SERVICE_VERSION}"
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/MacOSXBundleInfo.plist.in"
        MACOSX_BUNDLE_GUI_IDENTIFIER "org.kde.okular"
        MACOSX_BUNDLE_COPYRIGHT "2002-2026 The Okular Developers")
endif()

# okular shell data files

install( PROGRAMS org.kde.okular.desktop  DESTINATION  ${KDE_INSTALL_APPDIR} )
install( FILES org.kde.okular.appdata.xml DESTINATION  ${KDE_INSTALL_METAINFODIR} )
