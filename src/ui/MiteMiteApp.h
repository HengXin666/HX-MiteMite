// App-wide state for QML: what was opened, settings, trash with undo, clipboard, window geometry per screen
#pragma once

#include <QHash>
#include <QObject>
#include <QQmlEngine>
#include <QRect>
#include <QSettings>
#include <QVariantMap>
#include <QWindow>

namespace mitemite {

struct StartOptions
{
    QString path;           // file or directory from the command line, absolute; empty: none
    QString theme;          // dark | light; empty: the saved one
    bool shooting = false;  // --screenshot-all
    QString shotDataDir;    // fixtures for the shooter
};

class MiteMiteApp : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(App)
    QML_SINGLETON
    Q_PROPERTY(QString startPath READ startPath CONSTANT)
    Q_PROPERTY(QString startMode READ startMode CONSTANT)
    Q_PROPERTY(bool shooting READ shooting CONSTANT)
    Q_PROPERTY(QString shotDataDir READ shotDataDir CONSTANT)
    Q_PROPERTY(QString screenshotDir READ screenshotDir CONSTANT)
    Q_PROPERTY(QString theme READ theme WRITE setTheme NOTIFY settingsChanged)
    Q_PROPERTY(QString animeRoot READ animeRoot WRITE setAnimeRoot NOTIFY settingsChanged)
    Q_PROPERTY(bool wheelNavigates READ wheelNavigates WRITE setWheelNavigates NOTIFY settingsChanged)
    Q_PROPERTY(bool wrapAround READ wrapAround WRITE setWrapAround NOTIFY settingsChanged)
    Q_PROPERTY(bool fitWindowToVideo READ fitWindowToVideo WRITE setFitWindowToVideo NOTIFY settingsChanged)
    Q_PROPERTY(QString homePage READ homePage WRITE setHomePage NOTIFY settingsChanged)
    Q_PROPERTY(QString homeFolder READ homeFolder WRITE setHomeFolder NOTIFY settingsChanged)
    Q_PROPERTY(bool animeEnabled READ animeEnabled WRITE setAnimeEnabled NOTIFY settingsChanged)
    Q_PROPERTY(bool animeReady READ animeReady NOTIFY settingsChanged)
    // 硬解: "auto-safe" (自动) | "auto-copy-safe" (兼容) | "no" (软解), for every video
    Q_PROPERTY(QString hwdec READ hwdec WRITE setHwdec NOTIFY settingsChanged)
    // the build carries the RIFE filter (libmpv with VapourSynth and the bundled script)
    Q_PROPERTY(bool interpolationBuilt READ interpolationBuilt CONSTANT)
    // 画质横幅 (杜比视界 / HDR / 4K / 高帧率 ...) when a video opens
    Q_PROPERTY(bool qualityBanner READ qualityBanner WRITE setQualityBanner NOTIFY settingsChanged)
    // 记录播放历史: off keeps resume positions but adds nothing to 最近播放
    Q_PROPERTY(bool recordHistory READ recordHistory WRITE setRecordHistory NOTIFY settingsChanged)
    // 对比 (original vs enhanced at a draggable line) is on when the player opens
    Q_PROPERTY(bool compareDefault READ compareDefault WRITE setCompareDefault NOTIFY settingsChanged)
    // 真人预设放大用 NVIDIA RTX VSR (on by default; needs an NVIDIA GPU); rtxVsrStatus: downloading, checking, ready or why not
    Q_PROPERTY(bool rtxVsr READ rtxVsr WRITE setRtxVsr NOTIFY settingsChanged)
    Q_PROPERTY(QString rtxVsrStatus READ rtxVsrStatus NOTIFY rtxVsrStatusChanged)
    // 长按倍速: the speed a held → or long press starts at, one of SpeedHold::gears()
    Q_PROPERTY(double holdSpeed READ holdSpeed WRITE setHoldSpeed NOTIFY settingsChanged)
    // 倍速沿用到下一个文件: off (default) starts every file at 1x
    Q_PROPERTY(bool keepSpeed READ keepSpeed WRITE setKeepSpeed NOTIFY settingsChanged)
    // 字幕: size (mpv sub-scale, 0.5 to 3) and how far up they sit (percent of the video height, -10 to 50) for every
    // video, and 按番剧记住 (audio, subtitles, delay, volume, speed per folder, see SeriesMemory)
    Q_PROPERTY(double subtitleScale READ subtitleScale WRITE setSubtitleScale NOTIFY settingsChanged)
    Q_PROPERTY(int subtitleOffset READ subtitleOffset WRITE setSubtitleOffset NOTIFY settingsChanged)
    Q_PROPERTY(bool rememberSeries READ rememberSeries WRITE setRememberSeries NOTIFY settingsChanged)
    // 播放完毕: play on to the next episode (true) or stop at the end, as last picked in the player
    Q_PROPERTY(bool autoNext READ autoNext WRITE setAutoNext NOTIFY settingsChanged)
    // the file already playing opened again (file manager, command line): from the start instead of where it is
    Q_PROPERTY(bool reopenFromStart READ reopenFromStart WRITE setReopenFromStart NOTIFY settingsChanged)
    // nothing was ever opened: a bare launch shows the welcome page instead of a folder
    Q_PROPERTY(bool firstRun READ firstRun NOTIFY settingsChanged)

public:
    explicit MiteMiteApp(const StartOptions &options, QObject *parent = nullptr);

    // The instance main() made; QML gets it through create()
    static void setInstance(MiteMiteApp *app);
    static MiteMiteApp *create(QQmlEngine *, QJSEngine *);

    QString startPath() const { return m_start.path; }
    // viewer (an image) | player (a video) | grid (a directory) | homeView() (nothing given)
    QString startMode() const;
    bool shooting() const { return m_start.shooting; }
    QString shotDataDir() const { return m_start.shotDataDir; }
    QString screenshotDir() const;
    QString theme() const;
    void setTheme(const QString &theme);
    // Saved root, else ~/Videos/Anime when it exists, else empty
    QString animeRoot() const;
    void setAnimeRoot(const QString &dir);
    bool wheelNavigates() const;
    void setWheelNavigates(bool on);
    bool wrapAround() const;
    void setWrapAround(bool on);
    // resize the window to each video as it opens, as mpv and IINA do
    bool fitWindowToVideo() const;
    void setFitWindowToVideo(bool on);
    // 主页: folder (default) | recent | anime; where a bare launch and the home button go
    QString homePage() const;
    void setHomePage(const QString &page);
    // The folder 文件夹浏览 opens; empty: the last folder shown
    QString homeFolder() const;
    void setHomeFolder(const QString &dir);
    // 番剧 can be hidden; animeReady: shown and its root is set (saved or ~/Videos/Anime)
    bool animeEnabled() const;
    void setAnimeEnabled(bool on);
    bool animeReady() const;
    bool recordHistory() const;
    void setRecordHistory(bool on);
    // 清空播放历史, optionally with the resume positions (progress.json) and the videos' thumbnails.
    // Returns {history, resume, thumbnails} counts and marks ([{path, watched}] for RecentShelf.restore)
    Q_INVOKABLE QVariantMap clearWatchData(bool resume, bool thumbnails);
    // The pane home opens: grid | recent | anime. 番剧 picked but hidden or without a root falls back to grid
    Q_INVOKABLE QString homeView() const;
    // The folder home opens: homeFolder, else the last folder, else Pictures, else $HOME; always an existing dir
    Q_INVOKABLE QString homeDir() const;
    // Remembered for homeDir(); the window calls it on every folder it shows
    Q_INVOKABLE void rememberFolder(const QString &dir);
    // The settings page's groups: every SettingsGroup*.qml of this QML module, as qrc URLs, sorted by name.
    // Adding a group is adding such a file; it carries its own title, icon and order (see SettingsSection.qml)
    Q_INVOKABLE QStringList settingsGroupFiles() const;
    bool qualityBanner() const;
    void setQualityBanner(bool on);
    bool compareDefault() const;
    void setCompareDefault(bool on);
    bool rtxVsr() const;
    void setRtxVsr(bool on);
    QString rtxVsrStatus() const;
    double holdSpeed() const;
    void setHoldSpeed(double speed);
    bool keepSpeed() const;
    void setKeepSpeed(bool on);
    double subtitleScale() const;
    void setSubtitleScale(double scale);
    int subtitleOffset() const;
    void setSubtitleOffset(int percent);
    bool rememberSeries() const;
    void setRememberSeries(bool on);
    bool autoNext() const;
    void setAutoNext(bool on);
    bool reopenFromStart() const;
    void setReopenFromStart(bool on);
    bool firstRun() const;

    // {name, dir, size, sizeText, modified, exists, isDir, isVideo, isImage}
    Q_INVOKABLE QVariantMap fileInfo(const QString &path) const;
    Q_INVOKABLE QString dirOf(const QString &path) const;
    // The folder above dir; empty at the root
    Q_INVOKABLE QString parentDir(const QString &dir) const;
    // Window geometry for a video of display size `video`: content fit to 90% of the window's screen (see
    // video::fitWindow) plus frameMargin on each side, centred in the screen's available area
    Q_INVOKABLE QRect videoWindowRect(QSize video, QWindow *window, int frameMargin) const;
    // video::zoomAt / panBy over {zoom, panX, panY} maps, for the player's Ctrl+wheel and drag
    Q_INVOKABLE QVariantMap videoZoomAt(const QVariantMap &state, double deltaZoom, QPointF cursor, QSizeF video,
                                        QSizeF view) const;
    Q_INVOKABLE QVariantMap videoPanBy(const QVariantMap &state, QPointF delta, QSizeF video, QSizeF view) const;
    Q_INVOKABLE QString toLocalPath(const QUrl &url) const;
    Q_INVOKABLE QUrl toUrl(const QString &path) const;
    // Moves path to the trash; {ok, token, error}; restore(token) puts it back
    Q_INVOKABLE QVariantMap trash(const QString &path);
    Q_INVOKABLE bool restore(int token);
    // Full image plus its file URL on the clipboard
    Q_INVOKABLE bool copyImage(const QString &path);
    // screenshotDir()/<base>-<time>.png, creating the directory
    Q_INVOKABLE QString newScreenshotPath(const QString &baseName) const;
    Q_INVOKABLE void saveWindowGeometry(const QString &screenKey, const QRect &rect, bool maximized);
    // {x, y, width, height, maximized} or empty
    Q_INVOKABLE QVariantMap windowGeometry(const QString &screenKey) const;
    Q_INVOKABLE QString formatSize(qint64 bytes) const;
    // "anime" under the anime root or a folder named like one (番剧, 001-番, アニメ, anime ...), else "video"
    Q_INVOKABLE QString videoKind(const QString &path) const;
    // 画质与音效 per kind of video ("anime" | "video"), the one place the player and the settings read and write:
    //   enhance (off | anime | live), level (standard | high), interpolation (off | x2 | display),
    //   audioFx (off | anime | live | surround). Anime starts on anime enhance, other videos on live; the rest off
    Q_INVOKABLE QString effectFor(const QString &kind, const QString &setting) const;
    // An unknown setting or value is ignored; setting the same value again still signals (补帧 retries on it)
    Q_INVOKABLE void setEffectFor(const QString &kind, const QString &setting, const QString &value);
    // What a switch turns the setting back on to: the last value other than off, else the kind's usual one
    Q_INVOKABLE QString effectLastOn(const QString &kind, const QString &setting) const;
    QString hwdec() const;
    void setHwdec(const QString &mode);
    bool interpolationBuilt() const;

    // Another launch handed this one a file (single instance); token: its XDG activation token, if any
    void handOff(const QString &path, const QString &activationToken);

signals:
    void settingsChanged();
    void rtxVsrStatusChanged();
    void effectChanged(const QString &kind, const QString &setting);
    // path: what to open, empty to only raise the window
    void openRequested(const QString &path);

private:
    struct Trashed
    {
        QString original;
        QString inTrash;
    };

    StartOptions m_start;
    mutable QSettings m_settings;
    QHash<int, Trashed> m_trashed;
    int m_nextToken = 1;
};

} // namespace mitemite
