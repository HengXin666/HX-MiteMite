# hx-mitemite: the app. QML module HxMiteMite.App (qml/), C++ glue in src/ui, core types from mitemitecore (HxMiteMite.Core)
qt_add_executable(hx-mitemite
    ${PROJECT_SOURCE_DIR}/src/main.cpp
    SelfTest.cpp SelfTest.h
    Shooter.cpp Shooter.h
    SwitchBench.cpp SwitchBench.h
    LoadBench.cpp LoadBench.h
    PageBench.cpp PageBench.h
    Pages.h
    SingleInstance.cpp SingleInstance.h
)

file(GLOB MITEMITE_QML CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/qml/*.qml ${PROJECT_SOURCE_DIR}/qml/*.js)
list(SORT MITEMITE_QML)
foreach(f ${MITEMITE_QML})
    get_filename_component(n ${f} NAME)
    set_source_files_properties(${f} PROPERTIES QT_RESOURCE_ALIAS ${n})
endforeach()

qt_add_qml_module(hx-mitemite
    URI HxMiteMite.App
    VERSION 1.0
    QML_FILES ${MITEMITE_QML}
    SOURCES
        MiteMiteApp.cpp MiteMiteApp.h
        MediaListModel.cpp MediaListModel.h
        AnimeShelf.cpp AnimeShelf.h
        RecentShelf.cpp RecentShelf.h
        ActionRegistry.cpp ActionRegistry.h
)

target_include_directories(hx-mitemite PRIVATE ${PROJECT_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(hx-mitemite PRIVATE MITEMITE_VERSION="${MITEMITE_BUILD_RELEASE}"
    MITEMITE_COMMIT="${MITEMITE_BUILD_COMMIT}" MITEMITE_BUILD_DATE="${MITEMITE_BUILD_DAY}"
    MITEMITE_REPO="${MITEMITE_BUILD_REPO}")
target_compile_options(hx-mitemite PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
target_link_libraries(hx-mitemite PRIVATE MiteMite::Core MiteMite::Desktop PkgConfig::MPV Qt6::Network Qt6::Quick Qt6::QuickControls2)
hxui_link(hx-mitemite)

include(GNUInstallDirs)
install(TARGETS hx-mitemite RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
# the shared AppImage installer of the pinned HX-UI-Qt; build-appimage.sh puts it beside the AppImage for the Release
install(PROGRAMS ${HXUI_APPIMAGE_INSTALL_SCRIPT} DESTINATION ${CMAKE_INSTALL_DATADIR}/hx)
install(DIRECTORY ${PROJECT_SOURCE_DIR}/third_party/shaders/ DESTINATION ${CMAKE_INSTALL_DATADIR}/hx-mitemite/shaders)
install(DIRECTORY ${PROJECT_SOURCE_DIR}/third_party/sofa/ DESTINATION ${CMAKE_INSTALL_DATADIR}/hx-mitemite/sofa)
install(FILES ${PROJECT_SOURCE_DIR}/vs/interpolate.vpy ${PROJECT_SOURCE_DIR}/vs/span.vpy ${PROJECT_SOURCE_DIR}/vs/superres.vpy DESTINATION ${CMAKE_INSTALL_DATADIR}/hx-mitemite/vs)
install(FILES ${PROJECT_SOURCE_DIR}/packaging/hx-mitemite.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES ${PROJECT_SOURCE_DIR}/packaging/hx-mitemite.svg
        DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)

if(MITEMITE_BUILD_TESTS)
    # the app glue without its QML: sources compiled straight into the test
    add_executable(tst_ui tests/tst_ui.cpp MiteMiteApp.cpp MiteMiteApp.h MediaListModel.cpp MediaListModel.h
        AnimeShelf.cpp AnimeShelf.h RecentShelf.cpp RecentShelf.h SingleInstance.cpp SingleInstance.h)
    target_include_directories(tst_ui PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(tst_ui PRIVATE MiteMite::Core Qt6::Network Qt6::Quick Qt6::Test)
    set_target_properties(tst_ui PROPERTIES AUTOMOC ON)
    add_test(NAME tst_ui COMMAND tst_ui)
    set_tests_properties(tst_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)

    # the app's QML files from the source tree over a real App: 效果弹窗 and 出错面板. Its own output directory, so the
    # app module's qmldir beside hx-mitemite does not shadow the App registered in the test
    qt_add_executable(tst_qml tests/tst_qml.cpp MiteMiteApp.cpp MiteMiteApp.h MediaListModel.cpp MediaListModel.h
        AnimeShelf.cpp AnimeShelf.h RecentShelf.cpp RecentShelf.h SingleInstance.cpp SingleInstance.h)
    target_include_directories(tst_qml PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_definitions(tst_qml PRIVATE MITEMITE_QML_DIR="${PROJECT_SOURCE_DIR}/qml")
    target_link_libraries(tst_qml PRIVATE MiteMite::Core Qt6::Network Qt6::Quick Qt6::QuickControls2 Qt6::Test)
    hxui_link(tst_qml)
    set_target_properties(tst_qml PROPERTIES AUTOMOC ON RUNTIME_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/qmltest)
    add_test(NAME tst_qml COMMAND tst_qml)
    set_tests_properties(tst_qml PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;HXUI_REDUCED_MOTION=1" TIMEOUT 120)
endif()

if(MITEMITE_BUILD_TESTS)
    add_executable(tst_actions tests/tst_actions.cpp ActionRegistry.cpp ActionRegistry.h)
    target_include_directories(tst_actions PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(tst_actions PRIVATE Qt6::Gui Qt6::Qml Qt6::Test)
    set_target_properties(tst_actions PROPERTIES AUTOMOC ON)
    add_test(NAME tst_actions COMMAND tst_actions)
    set_tests_properties(tst_actions PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)
    # the app's own QML as qmlcachegen compiled it: Main loads, every AppAction is bound to its keys and follows a
    # rebinding, 设置 → 快捷键 lists the actions (tst_actions alone cannot see what the AOT compiler did to a binding)
    add_test(NAME app_self_test COMMAND hx-mitemite --self-test)
    set_tests_properties(app_self_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)
endif()
