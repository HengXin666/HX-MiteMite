#include "MiteMiteTypes.h"

#include "AbLoop.h"
#include "AnimeLibrary.h"
#include "ChapterNav.h"
#include "BookmarkStore.h"
#include "Classifier.h"
#include "DirModel.h"
#include "ImagePipeline.h"
#include "MiteMiteImageProvider.h"
#include "MpvItem.h"
#include "OfflineRefine.h"
#include "RefineBoard.h"
#include "SeekPreview.h"
#include "SkipSegments.h"
#include "SpeedHold.h"
#include "SeriesMemory.h"
#include "Thumbnailer.h"

#include <QCoreApplication>
#include <QQmlEngine>

namespace mitemite {

ImagePipeline *sharedPipeline()
{
    static ImagePipeline *p = new ImagePipeline(QCoreApplication::instance());
    return p;
}

Thumbnailer *sharedThumbnailer()
{
    static Thumbnailer *t = new Thumbnailer(QCoreApplication::instance());
    return t;
}

SeekPreview *sharedSeekPreview()
{
    // joined at exit; the worker only sleeps on a condition while unused
    static SeekPreview preview;
    return &preview;
}

void registerQmlTypes()
{
    constexpr const char *uri = "HxMiteMite.Core";
    qmlRegisterType<DirModel>(uri, 1, 0, "DirModel");
    qmlRegisterType<MpvItem>(uri, 1, 0, "MpvItem");
    qmlRegisterType<Classifier>(uri, 1, 0, "Classifier");
    qmlRegisterType<AnimeLibrary>(uri, 1, 0, "AnimeLibrary");
    qmlRegisterType<SkipPlanner>(uri, 1, 0, "SkipPlanner");
    qmlRegisterType<SpeedHold>(uri, 1, 0, "SpeedHold");
    qmlRegisterType<AbLoop>(uri, 1, 0, "AbLoop");
    qmlRegisterType<Bookmarks>(uri, 1, 0, "Bookmarks");
    qmlRegisterType<SeriesMemory>(uri, 1, 0, "SeriesMemory");
    qmlRegisterType<OfflineRefine>(uri, 1, 0, "OfflineRefine");
    qmlRegisterType<RefineBoard>(uri, 1, 0, "RefineBoard");
    qmlRegisterSingletonInstance(uri, 1, 0, "MiteMiteImages", sharedPipeline());
    qmlRegisterSingletonInstance(uri, 1, 0, "MiteMiteThumbnails", sharedThumbnailer());
    qmlRegisterSingletonInstance(uri, 1, 0, "SkipStore", sharedSkipStore());
    qmlRegisterSingletonInstance(uri, 1, 0, "ChapterNav", new ChapterNav(QCoreApplication::instance()));
}

void installImageProvider(QQmlEngine *engine)
{
    engine->addImageProvider(QStringLiteral("mitemite"), new MiteMiteImageProvider(sharedPipeline(), sharedThumbnailer(), sharedSeekPreview()));
}

} // namespace mitemite
