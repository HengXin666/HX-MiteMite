# Qt Test suite for mitemitecore; each tst_*.cpp is one executable and one ctest entry
set(MITEMITE_TESTS
    tst_naturalsort
    tst_dirmodel
    tst_classifier
    tst_progress
    tst_episodes
    tst_thumbnails
    tst_pipeline
    tst_mpv
    tst_videogeometry
    tst_enhance
    tst_enhanceguard
    tst_audiofx
    tst_legacydirs
    tst_effects
    tst_badges
    tst_history
    tst_visiblecrop
    tst_render
    tst_chapternav
    tst_skipsegments
    tst_playbackerror
    tst_speedhold
    tst_abloop
    tst_bookmarks
    tst_externaltracks
    tst_seriesmemory
    tst_offlinerefine
<<<<<<< HEAD
    tst_livesr
=======
    tst_superres
>>>>>>> 5232d68 (feat(enhance): 真人预设可用 NVIDIA RTX VSR 放大 (默认关), 不放大时走 1x 去模糊; 运行库 nvidia-vfx 0.2.1.0 首次使用下载并校验, 失败回 GLSL)
)
foreach(name IN LISTS MITEMITE_TESTS)
    add_executable(${name} ${name}.cpp testutil.h)
    target_link_libraries(${name} PRIVATE mitemitecore Qt6::Test PkgConfig::VIPS PkgConfig::MPV)
    set_target_properties(${name} PROPERTIES AUTOMOC ON)
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)
endforeach()
