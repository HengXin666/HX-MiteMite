#include "MiteMiteApp.h"

#include "Interpolation.h"
#include "MediaTypes.h"
#include "OpenTrace.h"
#include "SpeedHold.h"
#include "SuperRes.h"
#include "VideoGeometry.h"
#include "WatchHistory.h"

#include <QClipboard>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImageReader>
#include <QLocale>
#include <QMimeData>
#include <QRegularExpression>
#include <QScreen>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <cmath>

namespace mitemite {
namespace {

MiteMiteApp *g_instance = nullptr;

// One row per 画质 / 音效 setting: the values it takes, what each kind starts on, and what a switch turns it on to
struct EffectSetting
{
    QString name;
    QStringList values;
    QString anime, video;     // initial value per kind
    QString animeOn, videoOn; // usual "on" value per kind
    QString initial(const QString &kind) const { return kind == u"anime" ? anime : video; }
    QString usualOn(const QString &kind) const { return kind == u"anime" ? animeOn : videoOn; }
};

const EffectSetting *effectSetting(const QString &name)
{
    static const QList<EffectSetting> table{
        {QStringLiteral("enhance"), {QStringLiteral("off"), QStringLiteral("anime"), QStringLiteral("live")},
         QStringLiteral("anime"), QStringLiteral("live"), QStringLiteral("anime"), QStringLiteral("live")},
        {QStringLiteral("level"), {QStringLiteral("standard"), QStringLiteral("high")},
         QStringLiteral("standard"), QStringLiteral("standard"), QStringLiteral("standard"), QStringLiteral("standard")},
        {QStringLiteral("interpolation"), {QStringLiteral("off"), QStringLiteral("x2"), QStringLiteral("display")},
         QStringLiteral("off"), QStringLiteral("off"), QStringLiteral("x2"), QStringLiteral("x2")},
        {QStringLiteral("audioFx"),
         {QStringLiteral("off"), QStringLiteral("anime"), QStringLiteral("live"), QStringLiteral("surround")},
         QStringLiteral("off"), QStringLiteral("off"), QStringLiteral("anime"), QStringLiteral("live")},
    };
    for (const EffectSetting &s : table)
        if (s.name == name)
            return &s;
    return nullptr;
}

QString settingsKey(const QString &screenKey)
{
    QString k = screenKey;
    k.replace(u'/', u'_').replace(u'\\', u'_');
    return QStringLiteral("window/") + k;
}

} // namespace

MiteMiteApp::MiteMiteApp(const StartOptions &options, QObject *parent)
    : QObject(parent), m_start(options),
      // the shooter must not read or write the user's settings
      m_settings(options.shooting ? QDir::temp().filePath(QStringLiteral("hx-mitemite-shooter.ini"))
                                  : QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation) +
                                        QStringLiteral("/hx-mitemite.ini"),
                 QSettings::IniFormat)
{
    if (options.shooting)
        m_settings.clear();
    if (!options.theme.isEmpty())
        m_settings.setValue(QStringLiteral("theme"), options.theme);
    connect(&vsr::Runtime::instance(), &vsr::Runtime::changed, this, &MiteMiteApp::rtxVsrStatusChanged);
    // the download or check starts after the first window is up
    if (rtxVsr())
        QTimer::singleShot(3000, this, [] { vsr::Runtime::instance().setWanted(true); });
}

void MiteMiteApp::setInstance(MiteMiteApp *app)
{
    g_instance = app;
}

MiteMiteApp *MiteMiteApp::create(QQmlEngine *, QJSEngine *)
{
    QQmlEngine::setObjectOwnership(g_instance, QQmlEngine::CppOwnership);
    return g_instance;
}

QString MiteMiteApp::startMode() const
{
    if (m_start.path.isEmpty())
        return homeView();
    const QFileInfo fi(m_start.path);
    if (fi.isDir())
        return QStringLiteral("grid");
    return kindOf(m_start.path) == MediaKind::Video ? QStringLiteral("player") : QStringLiteral("viewer");
}

QString MiteMiteApp::screenshotDir() const
{
    const QString pics = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    return QDir(pics.isEmpty() ? QDir::homePath() : pics).filePath(QStringLiteral("HX-MiteMite"));
}

QString MiteMiteApp::theme() const
{
    return m_settings.value(QStringLiteral("theme"), QStringLiteral("dark")).toString();
}

void MiteMiteApp::setTheme(const QString &theme)
{
    if (theme == this->theme())
        return;
    m_settings.setValue(QStringLiteral("theme"), theme);
    emit settingsChanged();
}

QString MiteMiteApp::animeRoot() const
{
    const QString saved = m_settings.value(QStringLiteral("animeRoot")).toString();
    if (!saved.isEmpty())
        return saved;
    const QString videos = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
    const QString def = QDir(videos.isEmpty() ? QDir::home().filePath(QStringLiteral("Videos")) : videos)
                            .filePath(QStringLiteral("Anime"));
    return QFileInfo(def).isDir() ? def : QString();
}

void MiteMiteApp::setAnimeRoot(const QString &dir)
{
    m_settings.setValue(QStringLiteral("animeRoot"), dir);
    emit settingsChanged();
}

bool MiteMiteApp::wheelNavigates() const
{
    return m_settings.value(QStringLiteral("wheelNavigates"), false).toBool();
}

void MiteMiteApp::setWheelNavigates(bool on)
{
    m_settings.setValue(QStringLiteral("wheelNavigates"), on);
    emit settingsChanged();
}

bool MiteMiteApp::wrapAround() const
{
    return m_settings.value(QStringLiteral("wrapAround"), false).toBool();
}

void MiteMiteApp::setWrapAround(bool on)
{
    m_settings.setValue(QStringLiteral("wrapAround"), on);
    emit settingsChanged();
}

QString MiteMiteApp::videoKind(const QString &path) const
{
    const QString root = animeRoot();
    if (!root.isEmpty() && path.startsWith(QDir(root).absolutePath() + u'/'))
        return QStringLiteral("anime");
    static const QRegularExpression marker(
        QStringLiteral("番剧|番劇|新番|旧番|动画|動畫|動画|アニメ|\\banime\\b|(^|[-_ .])番($|[-_ .])"),
        QRegularExpression::CaseInsensitiveOption);
    const QStringList dirs = QFileInfo(path).absolutePath().split(u'/', Qt::SkipEmptyParts);
    for (const QString &d : dirs)
        if (marker.match(d).hasMatch())
            return QStringLiteral("anime");
    return QStringLiteral("video");
}

QString MiteMiteApp::effectFor(const QString &kind, const QString &setting) const
{
    const EffectSetting *s = effectSetting(setting);
    if (!s)
        return {};
    return m_settings.value(setting + u'/' + kind, s->initial(kind)).toString();
}

void MiteMiteApp::setEffectFor(const QString &kind, const QString &setting, const QString &value)
{
    const EffectSetting *s = effectSetting(setting);
    if (!s || !s->values.contains(value) || (kind != u"anime" && kind != u"video"))
        return;
    m_settings.setValue(setting + u'/' + kind, value);
    if (value != u"off")
        m_settings.setValue(setting + QStringLiteral("On/") + kind, value);
    emit effectChanged(kind, setting);
}

QString MiteMiteApp::effectLastOn(const QString &kind, const QString &setting) const
{
    const EffectSetting *s = effectSetting(setting);
    if (!s)
        return {};
    return m_settings.value(setting + QStringLiteral("On/") + kind, s->usualOn(kind)).toString();
}

QString MiteMiteApp::hwdec() const
{
    return m_settings.value(QStringLiteral("hwdec"), QStringLiteral("auto-safe")).toString();
}

void MiteMiteApp::setHwdec(const QString &mode)
{
    static const QStringList modes{QStringLiteral("auto-safe"), QStringLiteral("auto-copy-safe"), QStringLiteral("no")};
    if (!modes.contains(mode) || mode == hwdec())
        return;
    m_settings.setValue(QStringLiteral("hwdec"), mode);
    emit settingsChanged();
}

bool MiteMiteApp::interpolationBuilt() const
{
    static const bool built = interp::bundled().has_value();
    return built;
}

bool MiteMiteApp::fitWindowToVideo() const
{
    return m_settings.value(QStringLiteral("fitWindowToVideo"), true).toBool();
}

void MiteMiteApp::setFitWindowToVideo(bool on)
{
    m_settings.setValue(QStringLiteral("fitWindowToVideo"), on);
    emit settingsChanged();
}

QString MiteMiteApp::homePage() const
{
    const QString page = m_settings.value(QStringLiteral("home/page")).toString();
    return page == u"recent" || page == u"anime" ? page : QStringLiteral("folder");
}

void MiteMiteApp::setHomePage(const QString &page)
{
    if (page == homePage())
        return;
    m_settings.setValue(QStringLiteral("home/page"), page);
    emit settingsChanged();
}

QString MiteMiteApp::homeFolder() const
{
    return m_settings.value(QStringLiteral("home/folder")).toString();
}

void MiteMiteApp::setHomeFolder(const QString &dir)
{
    m_settings.setValue(QStringLiteral("home/folder"), dir);
    emit settingsChanged();
}

bool MiteMiteApp::animeEnabled() const
{
    return m_settings.value(QStringLiteral("anime/enabled"), true).toBool();
}

void MiteMiteApp::setAnimeEnabled(bool on)
{
    m_settings.setValue(QStringLiteral("anime/enabled"), on);
    emit settingsChanged();
}

bool MiteMiteApp::animeReady() const
{
    return animeEnabled() && !animeRoot().isEmpty();
}

bool MiteMiteApp::recordHistory() const
{
    return m_settings.value(QStringLiteral("privacy/recordHistory"), true).toBool();
}

void MiteMiteApp::setRecordHistory(bool on)
{
    if (on == recordHistory())
        return;
    m_settings.setValue(QStringLiteral("privacy/recordHistory"), on);
    emit settingsChanged();
}

QVariantMap MiteMiteApp::clearWatchData(bool resume, bool thumbnails)
{
    const ClearResult r = mitemite::clearWatchData({resume, thumbnails});
    QVariantList marks;
    for (const HistoryMark &m : r.history)
        marks.append(QVariantMap{{QStringLiteral("path"), m.path},
                                 {QStringLiteral("watched"), m.watched.toString(Qt::ISODateWithMs)}});
    return {{QStringLiteral("history"), int(r.history.size())},
            {QStringLiteral("resume"), r.resume},
            {QStringLiteral("thumbnails"), r.thumbnails},
            {QStringLiteral("marks"), marks}};
}

QString MiteMiteApp::homeView() const
{
    const QString page = homePage();
    if (page == u"anime" && animeReady())
        return page;
    return page == u"recent" ? page : QStringLiteral("grid");
}

QString MiteMiteApp::homeDir() const
{
    const QString pics = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    for (const QString &d : {homeFolder(), m_settings.value(QStringLiteral("home/lastFolder")).toString(), pics})
        if (!d.isEmpty() && QFileInfo(d).isDir())
            return QDir(d).absolutePath();
    return QDir::homePath();
}

void MiteMiteApp::rememberFolder(const QString &dir)
{
    if (!dir.isEmpty())
        m_settings.setValue(QStringLiteral("home/lastFolder"), dir);
}

QStringList MiteMiteApp::settingsGroupFiles() const
{
    const QDir module(QStringLiteral(":/qt/qml/HxMiteMite/App"));
    QStringList urls;
    const QStringList names =
        module.entryList({QStringLiteral("SettingsGroup*.qml")}, QDir::Files, QDir::Name);
    for (const QString &name : names)
        urls.append(QStringLiteral("qrc:/qt/qml/HxMiteMite/App/") + name);
    return urls;
}

bool MiteMiteApp::qualityBanner() const
{
    return m_settings.value(QStringLiteral("player/qualityBanner"), true).toBool();
}

void MiteMiteApp::setQualityBanner(bool on)
{
    m_settings.setValue(QStringLiteral("player/qualityBanner"), on);
    emit settingsChanged();
}

bool MiteMiteApp::compareDefault() const
{
    return m_settings.value(QStringLiteral("player/compareDefault"), false).toBool();
}

void MiteMiteApp::setCompareDefault(bool on)
{
    m_settings.setValue(QStringLiteral("player/compareDefault"), on);
    emit settingsChanged();
}

bool MiteMiteApp::rtxVsr() const
{
    return m_settings.value(QStringLiteral("player/rtxVsr"), true).toBool();
}

void MiteMiteApp::setRtxVsr(bool on)
{
    if (on == rtxVsr())
        return;
    m_settings.setValue(QStringLiteral("player/rtxVsr"), on);
    vsr::Runtime::instance().setWanted(on);
    emit settingsChanged();
}

QString MiteMiteApp::rtxVsrStatus() const
{
    return vsr::Runtime::instance().status();
}

double MiteMiteApp::holdSpeed() const
{
    return SpeedHold::snap(m_settings.value(QStringLiteral("player/holdSpeed"), 2.0).toDouble());
}

void MiteMiteApp::setHoldSpeed(double speed)
{
    m_settings.setValue(QStringLiteral("player/holdSpeed"), SpeedHold::snap(speed));
    emit settingsChanged();
}

bool MiteMiteApp::keepSpeed() const
{
    return m_settings.value(QStringLiteral("player/keepSpeed"), false).toBool();
}

void MiteMiteApp::setKeepSpeed(bool on)
{
    m_settings.setValue(QStringLiteral("player/keepSpeed"), on);
    emit settingsChanged();
}

double MiteMiteApp::subtitleScale() const
{
    return std::clamp(m_settings.value(QStringLiteral("subtitles/scale"), 1.0).toDouble(), 0.5, 3.0);
}

void MiteMiteApp::setSubtitleScale(double scale)
{
    const double v = std::round(std::clamp(scale, 0.5, 3.0) * 100) / 100;
    if (std::abs(v - subtitleScale()) < 1e-9)
        return;
    m_settings.setValue(QStringLiteral("subtitles/scale"), v);
    emit settingsChanged();
}

int MiteMiteApp::subtitleOffset() const
{
    return std::clamp(m_settings.value(QStringLiteral("subtitles/offset"), 0).toInt(), -10, 50);
}

void MiteMiteApp::setSubtitleOffset(int percent)
{
    const int v = std::clamp(percent, -10, 50);
    if (v == subtitleOffset())
        return;
    m_settings.setValue(QStringLiteral("subtitles/offset"), v);
    emit settingsChanged();
}

bool MiteMiteApp::rememberSeries() const
{
    return m_settings.value(QStringLiteral("subtitles/rememberSeries"), true).toBool();
}

void MiteMiteApp::setRememberSeries(bool on)
{
    if (on == rememberSeries())
        return;
    m_settings.setValue(QStringLiteral("subtitles/rememberSeries"), on);
    emit settingsChanged();
}

bool MiteMiteApp::autoNext() const
{
    return m_settings.value(QStringLiteral("player/autoNext"), true).toBool();
}

void MiteMiteApp::setAutoNext(bool on)
{
    if (on == autoNext())
        return;
    m_settings.setValue(QStringLiteral("player/autoNext"), on);
    emit settingsChanged();
}

bool MiteMiteApp::reopenFromStart() const
{
    return m_settings.value(QStringLiteral("player/reopenFromStart"), false).toBool();
}

void MiteMiteApp::setReopenFromStart(bool on)
{
    if (on == reopenFromStart())
        return;
    m_settings.setValue(QStringLiteral("player/reopenFromStart"), on);
    emit settingsChanged();
}

bool MiteMiteApp::firstRun() const
{
    return homeFolder().isEmpty() && !m_settings.contains(QStringLiteral("home/lastFolder"));
}

QVariantMap MiteMiteApp::fileInfo(const QString &path) const
{
    const QFileInfo fi(path);
    const MediaKind kind = fi.isFile() ? kindBySuffix(fi.fileName()) : MediaKind::Other;
    return {{QStringLiteral("name"), fi.fileName()},
            {QStringLiteral("dir"), fi.absolutePath()},
            {QStringLiteral("size"), fi.size()},
            {QStringLiteral("sizeText"), formatSize(fi.size())},
            {QStringLiteral("modified"), QLocale().toString(fi.lastModified(), QStringLiteral("yyyy-MM-dd HH:mm"))},
            {QStringLiteral("exists"), fi.exists()},
            {QStringLiteral("isDir"), fi.isDir()},
            {QStringLiteral("isVideo"), kind == MediaKind::Video},
            {QStringLiteral("isImage"), kind == MediaKind::Image}};
}

QString MiteMiteApp::dirOf(const QString &path) const
{
    const QFileInfo fi(path);
    return fi.isDir() ? fi.absoluteFilePath() : fi.absolutePath();
}

QString MiteMiteApp::parentDir(const QString &dir) const
{
    QDir d(dir);
    if (dir.isEmpty() || d.isRoot() || !d.cdUp())
        return {};
    return d.absolutePath();
}

QRect MiteMiteApp::videoWindowRect(QSize video, QWindow *window, int frameMargin) const
{
    QScreen *screen = window ? window->screen() : QGuiApplication::primaryScreen();
    if (!screen)
        return {};
    const QRect avail = screen->availableGeometry();
    const QSize content = video::fitWindow(video, avail.size() - QSize(2 * frameMargin, 2 * frameMargin));
    if (!content.isValid())
        return {};
    const QSize size = content + QSize(2 * frameMargin, 2 * frameMargin);
    return QRect(avail.x() + (avail.width() - size.width()) / 2, avail.y() + (avail.height() - size.height()) / 2,
                 size.width(), size.height());
}

namespace {

video::ZoomPan toZoomPan(const QVariantMap &m)
{
    return {m.value(QStringLiteral("zoom")).toDouble(), m.value(QStringLiteral("panX")).toDouble(),
            m.value(QStringLiteral("panY")).toDouble()};
}

QVariantMap fromZoomPan(const video::ZoomPan &z)
{
    return {{QStringLiteral("zoom"), z.zoom}, {QStringLiteral("panX"), z.panX}, {QStringLiteral("panY"), z.panY}};
}

} // namespace

QVariantMap MiteMiteApp::videoZoomAt(const QVariantMap &state, double deltaZoom, QPointF cursor, QSizeF video,
                                 QSizeF view) const
{
    return fromZoomPan(video::zoomAt(toZoomPan(state), deltaZoom, cursor, video, view));
}

QVariantMap MiteMiteApp::videoPanBy(const QVariantMap &state, QPointF delta, QSizeF video, QSizeF view) const
{
    return fromZoomPan(video::panBy(toZoomPan(state), delta, video, view));
}

void MiteMiteApp::handOff(const QString &path, const QString &activationToken)
{
    if (!path.isEmpty()) // a file opened in this window: its trace starts here
        trace::restart("handoff received");
    // Qt's Wayland window hands this token to the compositor on requestActivate, so the raise is allowed
    if (!activationToken.isEmpty())
        qputenv("XDG_ACTIVATION_TOKEN", activationToken.toUtf8());
    emit openRequested(path);
}

QString MiteMiteApp::toLocalPath(const QUrl &url) const
{
    return url.isLocalFile() ? url.toLocalFile() : url.toString();
}

QUrl MiteMiteApp::toUrl(const QString &path) const
{
    return QUrl::fromLocalFile(path);
}

QVariantMap MiteMiteApp::trash(const QString &path)
{
    QFile f(path);
    if (!f.moveToTrash())
        return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), f.errorString()}};
    const int token = m_nextToken++;
    m_trashed.insert(token, {QFileInfo(path).absoluteFilePath(), f.fileName()});
    return {{QStringLiteral("ok"), true}, {QStringLiteral("token"), token}};
}

bool MiteMiteApp::restore(int token)
{
    const auto it = m_trashed.constFind(token);
    if (it == m_trashed.constEnd() || QFileInfo::exists(it->original))
        return false;
    if (!QFile::rename(it->inTrash, it->original))
        return false;
    // freedesktop trash: files/<name> has info/<name>.trashinfo beside it
    const QFileInfo inTrash(it->inTrash);
    QFile::remove(inTrash.dir().absoluteFilePath(QStringLiteral("../info/") + inTrash.fileName() +
                                                 QStringLiteral(".trashinfo")));
    m_trashed.erase(it);
    return true;
}

bool MiteMiteApp::copyImage(const QString &path)
{
    QImageReader reader(path);
    reader.setAutoTransform(true);
    const QImage img = reader.read();
    auto *mime = new QMimeData;
    if (!img.isNull())
        mime->setImageData(img);
    mime->setUrls({QUrl::fromLocalFile(path)});
    QGuiApplication::clipboard()->setMimeData(mime);
    return !img.isNull();
}

QString MiteMiteApp::newScreenshotPath(const QString &baseName) const
{
    const QDir dir(screenshotDir());
    dir.mkpath(QStringLiteral("."));
    const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss-zzz"));
    QString base = QFileInfo(baseName).completeBaseName();
    if (base.isEmpty())
        base = QStringLiteral("shot");
    return dir.filePath(base + u'-' + stamp + QStringLiteral(".png"));
}

void MiteMiteApp::saveWindowGeometry(const QString &screenKey, const QRect &rect, bool maximized)
{
    m_settings.setValue(settingsKey(screenKey) + QStringLiteral("/rect"), rect);
    m_settings.setValue(settingsKey(screenKey) + QStringLiteral("/maximized"), maximized);
}

QVariantMap MiteMiteApp::windowGeometry(const QString &screenKey) const
{
    const QRect r = m_settings.value(settingsKey(screenKey) + QStringLiteral("/rect")).toRect();
    if (!r.isValid())
        return {};
    return {{QStringLiteral("x"), r.x()},
            {QStringLiteral("y"), r.y()},
            {QStringLiteral("width"), r.width()},
            {QStringLiteral("height"), r.height()},
            {QStringLiteral("maximized"), m_settings.value(settingsKey(screenKey) + QStringLiteral("/maximized"))}};
}

QString MiteMiteApp::formatSize(qint64 bytes) const
{
    return QLocale::c().formattedDataSize(bytes, 1, QLocale::DataSizeTraditionalFormat);
}

} // namespace mitemite
