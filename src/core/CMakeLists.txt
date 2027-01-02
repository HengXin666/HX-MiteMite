# mitemitecore: models, image pipeline, thumbnails, libmpv item, classifier and anime progress
add_library(mitemitecore STATIC
    AbLoop.cpp AbLoop.h
    AudioEffect.cpp AudioEffect.h
    AnimeLibrary.cpp AnimeLibrary.h
    ChapterNav.cpp ChapterNav.h
    BookmarkStore.cpp BookmarkStore.h
    ByteLruCache.h
    Classifier.cpp Classifier.h
    DirModel.cpp DirModel.h
    DirScan.cpp DirScan.h
    EffectStatus.cpp EffectStatus.h
    EnhanceGuard.cpp EnhanceGuard.h
    EpisodeParser.cpp EpisodeParser.h
    ExternalTracks.cpp ExternalTracks.h
    ImageDecoder.cpp ImageDecoder.h
    ImageMeta.cpp ImageMeta.h
    ImagePipeline.cpp ImagePipeline.h
    Interpolation.cpp Interpolation.h
    LiveSr.cpp LiveSr.h
    LegacyDirs.cpp LegacyDirs.h
    MediaSniff.cpp MediaSniff.h
    MediaTypes.cpp MediaTypes.h
    MiteMiteImageProvider.cpp MiteMiteImageProvider.h
    MiteMiteTypes.cpp MiteMiteTypes.h
    MpvConfig.cpp MpvConfig.h
    MpvCore.cpp MpvCore.h MpvCoreFilters.cpp
    MpvFrameGrab.cpp MpvFrameGrab.h
    MpvItem.cpp MpvItem.h
    MpvNode.cpp MpvNode.h
    NaturalSort.cpp NaturalSort.h
    OfflineRefine.cpp OfflineRefine.h
    OpenTrace.cpp OpenTrace.h
    PlaybackBadges.cpp PlaybackBadges.h
    PlaybackError.cpp PlaybackError.h
    ProgressStore.cpp ProgressStore.h
    SeekPreview.cpp SeekPreview.h
    SkipSegments.cpp SkipSegments.h
    SpeedHold.cpp SpeedHold.h
    SuperRes.cpp SuperRes.h
    SeriesMemory.cpp SeriesMemory.h
    Thumbnailer.cpp Thumbnailer.h
    ThumbnailPaths.cpp ThumbnailPaths.h
    VideoEnhance.cpp VideoEnhance.h
    VideoGeometry.cpp VideoGeometry.h
    VisibleCrop.cpp VisibleCrop.h
    VipsInclude.h
    WatchHistory.cpp WatchHistory.h
)
add_library(MiteMite::Core ALIAS mitemitecore)

target_include_directories(mitemitecore PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(mitemitecore PRIVATE MITEMITE_SOURCE_SHADER_DIR="${PROJECT_SOURCE_DIR}/third_party/shaders"
    MITEMITE_SOURCE_SOFA_DIR="${PROJECT_SOURCE_DIR}/third_party/sofa")
target_link_libraries(mitemitecore
    PUBLIC Qt6::Core Qt6::Gui Qt6::Concurrent Qt6::Network Qt6::Qml Qt6::Quick Qt6::OpenGL HxUi::UpdateCore
    PRIVATE PkgConfig::MPV PkgConfig::VIPS ${CMAKE_DL_LIBS})
set_target_properties(mitemitecore PROPERTIES AUTOMOC ON POSITION_INDEPENDENT_CODE ON)
target_compile_options(mitemitecore PRIVATE
    $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra -Wpedantic>)
