add_definitions( -DKDESRCDIR="${CMAKE_CURRENT_SOURCE_DIR}/" )

include_directories(${CMAKE_CURRENT_BINARY_DIR}/..)

ecm_add_test(redbeamdocumentidentitytest.cpp ../part/redbeamdocumentidentity.cpp
    TEST_NAME "redbeamdocumentidentitytest"
    LINK_LIBRARIES Qt6::Test Qt6::Core
)

ecm_add_test(redbeamprojecttest.cpp
    TEST_NAME "redbeamprojecttest"
    LINK_LIBRARIES Qt6::Test Qt6::Core Qt6::Sql redbeamproject
)

ecm_add_test(redbeamprojectsessiontest.cpp
    TEST_NAME "redbeamprojectsessiontest"
    LINK_LIBRARIES Qt6::Test Qt6::Core Qt6::Sql redbeamproject
)

ecm_add_test(redbeamprojectscaletest.cpp
    TEST_NAME "redbeamprojectscaletest"
    LINK_LIBRARIES Qt6::Test Qt6::Core Qt6::Sql redbeamproject
)

ecm_add_test(redbeamsettingstest.cpp
    TEST_NAME "redbeamsettingstest"
    LINK_LIBRARIES Qt6::Test Qt6::Core redbeamproject
)

ecm_add_test(redbeamtakeoffinferencetest.cpp
    TEST_NAME "redbeamtakeoffinferencetest"
    LINK_LIBRARIES Qt6::Test Qt6::Core redbeamproject
)
add_dependencies(redbeamtakeoffinferencetest redbeam-takeoff-worker)

ecm_add_test(redbeamtakeoffrenderprofiletest.cpp
    TEST_NAME "redbeamtakeoffrenderprofiletest"
    LINK_LIBRARIES Qt6::Test Qt6::Core okularpart
)

# On Windows the test executables live in the build tree while Qt lives in the
# Craft runtime.  Teach CTest where that runtime is instead of relying on the
# terminal that happened to launch it; otherwise the Windows loader aborts with
# 0xc0000135 before QtTest can report a result.
function(redbeam_configure_windows_test_runtime)
    if(NOT WIN32)
        return()
    endif()

    set(_runtime_modifications
        "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
        "PATH=path_list_prepend:$<TARGET_FILE_DIR:redbeamproject>"
    )
    # QtNetwork loads OpenSSL, Brotli, zstd, and zlib from the assembled Craft
    # prefix.  They are transitive runtime dependencies and therefore do not
    # live beside the imported Qt target in its package image.
    foreach(_prefix IN LISTS CMAKE_PREFIX_PATH)
        if(EXISTS "${_prefix}/bin/libcrypto-3-x64.dll")
            list(APPEND _runtime_modifications
                "PATH=path_list_prepend:${_prefix}/bin"
            )
            file(GLOB _auxiliary_runtime_bins LIST_DIRECTORIES true
                "${_prefix}/build/libs/libbzip2/image-*/bin"
                "${_prefix}/build/libs/libb2/image-*/bin"
                "${_prefix}/build/libs/brotli/image-*/bin"
            )
            list(REMOVE_DUPLICATES _auxiliary_runtime_bins)
            foreach(_runtime_bin IN LISTS _auxiliary_runtime_bins)
                list(APPEND _runtime_modifications
                    "PATH=path_list_prepend:${_runtime_bin}"
                )
            endforeach()
        endif()
    endforeach()
    set_property(TEST ${ARGN}
        PROPERTY ENVIRONMENT_MODIFICATION ${_runtime_modifications}
    )
    set_property(TEST ${ARGN} APPEND
        PROPERTY ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    )
endfunction()

redbeam_configure_windows_test_runtime(
    redbeamprojecttest
    redbeamprojectsessiontest
    redbeamprojectscaletest
    redbeamsettingstest
    redbeamtakeoffinferencetest
    redbeamtakeoffrenderprofiletest
)

macro(add_conf_unittest _source)
  set(_test ${_source} ../part/editdrawingtooldialog.cpp)
  get_filename_component(_name ${_source} NAME_WE)
  add_executable( ${_name} ${_test} )
  add_test( NAME ${_name} COMMAND ${_name} )
  ecm_mark_as_test(${_name})
  target_link_libraries( ${_name}
    Qt6::Test
    Qt6::Widgets
    Qt6::Xml
    KF6::I18n
    KF6::Completion
    KF6::WidgetsAddons
  )
endmacro ()

add_conf_unittest(editdrawingtooldialogtest.cpp)

ecm_add_test(shelltest.cpp ../shell/shellutils.cpp
    TEST_NAME "shelltest"
    LINK_LIBRARIES Qt6::Test okularcore
)

if(Poppler_Qt6_FOUND)
    if (BUILD_DESKTOP)
        ecm_add_test(parttest.cpp closedialoghelper.cpp
            TEST_NAME "parttest"
            LINK_LIBRARIES Qt6::Widgets Qt6::Test Qt6::Xml okularcore okularpart
        )
    endif()

    ecm_add_test(visibilitytest.cpp
        TEST_NAME "visibilitytest"
        LINK_LIBRARIES Qt6::Widgets Qt6::Test okularcore
    )

    if(NOT REDBEAM_FOCUSED_BUILD)
        ecm_add_test(jsfunctionstest.cpp
            TEST_NAME "jsfunctionstest"
            LINK_LIBRARIES Qt6::Widgets Qt6::Test okularcore
        )

        ecm_add_test(formattest.cpp
            TEST_NAME "formattest"
            LINK_LIBRARIES Qt6::Widgets Qt6::Test okularcore
        )

        ecm_add_test(keystroketest.cpp
            TEST_NAME "keystroketest"
            LINK_LIBRARIES Qt6::Widgets Qt6::Test okularcore
        )

        ecm_add_test(signunsignedfieldtest.cpp
            TEST_NAME "signunsignedfieldtest"
            LINK_LIBRARIES Qt6::Widgets Qt6::Test okularcore
        )
    endif()
endif()

ecm_add_test(suggestedfilenametest.cpp
    TEST_NAME "suggestedfilenametest"
    LINK_LIBRARIES Qt6::Test okularcore KF6::I18n
)

ecm_add_test(documenttest.cpp
    TEST_NAME "documenttest"
    LINK_LIBRARIES Qt6::Widgets Qt6::Test Qt6::Xml okularcore KF6::ThreadWeaver
)

ecm_add_test(searchtest.cpp
    TEST_NAME "searchtest"
    LINK_LIBRARIES Qt6::Widgets Qt6::Test Qt6::Xml okularcore
)

ecm_add_test(annotationstest.cpp
    TEST_NAME "annotationstest"
    LINK_LIBRARIES Qt6::Widgets Qt6::Test Qt6::Xml okularcore
)

ecm_add_test(urldetecttest.cpp
    TEST_NAME "urldetecttest"
    LINK_LIBRARIES Qt6::Widgets Qt6::Test Qt6::Xml KF6::CoreAddons
)

ecm_add_test(editannotationcontentstest.cpp testingutils.cpp
    TEST_NAME "editannotationcontentstest"
    LINK_LIBRARIES Qt6::Widgets Qt6::Test Qt6::Xml okularcore
)

ecm_add_test(addremoveannotationtest.cpp testingutils.cpp
    TEST_NAME "addremoveannotationtest"
    LINK_LIBRARIES Qt6::Widgets Qt6::Test Qt6::Xml okularcore
)

ecm_add_test(translateannotationtest.cpp testingutils.cpp
    TEST_NAME "translateannotationtest"
    LINK_LIBRARIES Qt6::Widgets Qt6::Test Qt6::Xml okularcore
)

ecm_add_test(modifyannotationpropertiestest.cpp testingutils.cpp
    TEST_NAME "modifyannotationpropertiestest"
    LINK_LIBRARIES Qt6::Widgets Qt6::Test okularcore
)

ecm_add_test(editformstest.cpp
    TEST_NAME "editformstest"
    LINK_LIBRARIES Qt6::Widgets Qt6::Test okularcore
)

ecm_add_test(calculatetexttest.cpp
    TEST_NAME "calculatetexttest"
    LINK_LIBRARIES Qt6::Widgets Qt6::Test okularcore
)

ecm_add_test(check_distinguished_name_parser.cpp
    TEST_NAME "distinguishednameparser"
    LINK_LIBRARIES Qt6::Test)

if(BUILD_DESKTOP)
    ecm_add_test(redbeamiconstest.cpp ../redbeam/redbeamicons.cpp ../redbeam/redbeamicons.qrc
        TEST_NAME "redbeamiconstest"
        LINK_LIBRARIES Qt6::Test Qt6::Widgets Qt6::Svg
    )
    redbeam_configure_windows_test_runtime(redbeamiconstest)

    ecm_add_test(redbeamdesignsystemtest.cpp ../shell/redbeamdesignsystem.cpp ../redbeam/redbeamicons.cpp ../redbeam/redbeamicons.qrc
        TEST_NAME "redbeamdesignsystemtest"
        LINK_LIBRARIES Qt6::Test Qt6::Widgets Qt6::Svg KF6::I18n redbeamproject
    )
    redbeam_configure_windows_test_runtime(redbeamdesignsystemtest)

    ecm_add_test(redbeamsettingspagetest.cpp ../shell/redbeamsettingspage.cpp ../shell/redbeamdiagnostics.cpp ../shell/redbeamdesignsystem.cpp ../redbeam/redbeamicons.cpp ../redbeam/redbeamicons.qrc
        TEST_NAME "redbeamsettingspagetest"
        LINK_LIBRARIES Qt6::Test Qt6::Widgets Qt6::Svg KF6::I18n KF6::XmlGui redbeamproject
    )
    redbeam_configure_windows_test_runtime(redbeamsettingspagetest)

    ecm_add_test(mainshelltest.cpp ../shell/okular_main.cpp ../shell/shellutils.cpp ../shell/shell.cpp ../shell/redbeamdiagnostics.cpp ../shell/redbeamdesignsystem.cpp ../shell/redbeamprojectnavigation.cpp ../shell/redbeamsettingspage.cpp ../shell/redbeamworkspace.cpp ../shell/welcomescreen.cpp ../redbeam/redbeamicons.cpp ../redbeam/redbeamicons.qrc ../gui/recentitemsmodel.cpp ../shell/shell.qrc closedialoghelper.cpp
        TEST_NAME "mainshelltest"
        LINK_LIBRARIES Qt6::Test Qt6::Concurrent Qt6::Svg redbeamproject okularpart okularcore
    )
    target_compile_definitions(mainshelltest PRIVATE OKULAR_BINARY="$<TARGET_FILE:okular>")

    if (HAVE_X11)
        target_link_libraries(mainshelltest Qt6::GuiPrivate)
    endif()
endif()

if(BUILD_DESKTOP)
    ecm_add_test(annotationtoolbartest.cpp ../shell/okular_main.cpp ../shell/shellutils.cpp ../shell/shell.cpp ../shell/redbeamdiagnostics.cpp ../shell/redbeamdesignsystem.cpp ../shell/redbeamprojectnavigation.cpp ../shell/redbeamsettingspage.cpp ../shell/redbeamworkspace.cpp ../shell/welcomescreen.cpp ../redbeam/redbeamicons.cpp ../redbeam/redbeamicons.qrc ../gui/recentitemsmodel.cpp ../shell/shell.qrc closedialoghelper.cpp ../shell/welcomescreen.ui
        TEST_NAME "annotationtoolbartest"
        LINK_LIBRARIES Qt6::Test Qt6::Concurrent Qt6::Svg redbeamproject okularpart
    )

    if (HAVE_X11)
        target_link_libraries(annotationtoolbartest Qt6::GuiPrivate)
    endif()

    redbeam_configure_windows_test_runtime(mainshelltest annotationtoolbartest)
endif()

ecm_add_test(generatorstest.cpp
    TEST_NAME "generatorstest"
    LINK_LIBRARIES Qt6::Test KF6::CoreAddons okularcore
)
if(REDBEAM_FOCUSED_BUILD)
    target_compile_definitions(generatorstest PRIVATE GENERATORS_BUILD_DIR="$<TARGET_FILE_DIR:okularGenerator_poppler>")
else()
    target_compile_definitions(generatorstest PRIVATE GENERATORS_BUILD_DIR="${CMAKE_BINARY_DIR}/generators")
endif()
redbeam_configure_windows_test_runtime(generatorstest)

ecm_add_test(signatureformtest.cpp
    TEST_NAME "signatureformtest"
    LINK_LIBRARIES Qt6::Test okularcore
)

if(NOT REDBEAM_FOCUSED_BUILD)
    find_package(Discount)
endif()

if(Discount_FOUND AND NOT REDBEAM_FOCUSED_BUILD)
    ecm_add_test(markdowntest.cpp ../generators/markdown/converter.cpp
        TEST_NAME "markdowntest"
        LINK_LIBRARIES Qt6::Test okularcore KF6::I18n PkgConfig::Discount
    )
endif()

ecm_add_test(toggleactionmenutest.cpp ../part/toggleactionmenu.cpp
    TEST_NAME "toggleactionmenutest"
    LINK_LIBRARIES Qt6::Test KF6::WidgetsAddons
)
