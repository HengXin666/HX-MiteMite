// libmpv handle with the player's defaults, observed properties as Qt signals; GUI thread only
#pragma once

#include "AudioEffect.h"
#include "EffectStatus.h"
#include "EnhanceGuard.h"
#include "Interpolation.h"
#include "LiveSr.h"
#include "MpvConfig.h"
#include "PlaybackBadges.h"
#include "PlaybackError.h"
#include "SuperRes.h"
#include "VideoEnhance.h"
#include "VisibleCrop.h"

#include <QHash>
#include <QImage>
#include <QObject>
#include <QSize>
#include <QElapsedTimer>
#include <QTemporaryDir>
#include <QTimer>
#include <QList>
#include <QVariantList>

#include <atomic>
#include <memory>
#include <optional>

struct mpv_handle;
struct mpv_event;

namespace mitemite {

struct MpvOptions
{
    bool headless = false;      // vo=null, ao=null, no user config: tests and frame grabs
    bool loadUserConfig = true; // config=yes, so ~/.config/mpv/mpv.conf applies
    QString configDir;          // empty keeps mpv's default
    QString hwdec = QStringLiteral("auto-safe");
    // key=value file applied after mpv.conf and before the enforced options: the place for extra filters and
    // shaders (vf, glsl-shaders, scale, ...). Empty: mitemiteConfigDir()/mpv.conf; headless players skip it
    QString extraConfig;
    // each load also opens the subtitle and audio files that belong to it (external::scan); the player's item sets it
    bool externalTracks = false;
};

class MpvCore : public QObject
{
    Q_OBJECT

public:
    explicit MpvCore(const MpvOptions &options = {}, QObject *parent = nullptr);
    ~MpvCore() override;

    bool isValid() const { return bool(m_handle); }
    // Shared so the render context can outlive this object until the render thread frees it
    std::shared_ptr<mpv_handle> handle() const { return m_handle; }

    QString path() const { return m_path; }
    bool paused() const { return m_paused; }
    double position() const { return m_position; }
    double duration() const { return m_duration; }
    double volume() const { return m_volume; }
    bool muted() const { return m_muted; }
    double speed() const { return m_speed; }
    QString hwdec() const { return m_hwdec; }
    QString hwdecCurrent() const { return m_hwdecCurrent; }
    QString mediaTitle() const { return m_mediaTitle; }
    bool eofReached() const { return m_eof; }
    QVariantList audioTracks() const { return m_audioTracks; }
    QVariantList subtitleTracks() const { return m_subtitleTracks; }
    QVariantList videoTracks() const { return m_videoTracks; }
    QVariantList chapters() const { return m_chapters; }
    QVariantList bufferedRanges() const { return m_buffered; }
    // Display size of the video (video-out-params dw x dh: scaled, rotated), empty between files
    QSize videoSize() const { return m_videoSize; }
    // Subtitles can be raised without restyling ASS (see initHandle); false when the user set sub-scale
    bool subtitleLiftSupported() const { return m_subLift; }
    // sub-delay in seconds, positive shows subtitles later
    double subtitleDelay() const { return m_subDelay; }

    // Resume positions are the app's (ProgressStore); mpv's watch_later is never written or read
    void load(const QString &path);
    void stop();
    void setPaused(bool on);
    void seek(double seconds, bool relative = false, bool exact = true);
    void setVolume(double v);
    void setMuted(bool on);
    void setSpeed(double s);
    void setHwdec(const QString &mode);
    void stepFrame(bool backwards = false);
    // type is "audio", "sub" or "video"; id < 0 turns the track off
    void selectTrack(const QString &type, int id);
    void addSubtitle(const QString &file, bool select = true);
    void addAudio(const QString &file, bool select = true);
    void setSubtitleDelay(double seconds);
    // sub-scale (1 = as authored; with the lift on it scales ASS too); the user's mpv.conf value stays until this is called
    void setSubtitleScale(double scale);
    // Moves subtitles up by percent of the video height (negative: down), on top of the lift above the bar
    void setSubtitleOffset(double percent);
    void setPropertyString(const QString &name, const QString &value);
    void command(const QStringList &args);
    // Raise bottom-aligned subtitles by fraction of the video height (0 = as authored), e.g. above a player bar
    void setSubtitleLift(double fraction);
    // Current frame, synchronously; subtitles burnt in when asked
    QImage screenshot(bool withSubtitles = false);

    // Picture enhancement: the preset is re-applied when the video size or the screen changes
    enhance::Preset enhance() const { return m_enhance; }
    void setEnhance(enhance::Preset preset);
    enhance::Level enhanceLevel() const { return m_level; }
    void setEnhanceLevel(enhance::Level level);
    // screen in device pixels, refreshRate in Hz (0 when unknown)
    void setEnhanceScreen(QSize screen, double refreshRate = 0);
    QString enhanceInfo() const { return m_enhanceInfo; }
    // The player's zoom and pan (video::ZoomPan, applied at once) and its size in device pixels. The zoom counts as
    // scaling up; zoomed in, the anime preset runs on the visible part of the frame only (mpv then gets a zoom and
    // pan compensated for the crop)
    void setView(video::ZoomPan view);
    void setViewSize(QSizeF devicePixels);
    // 对比: the original left of the split line at view x (device pixels) and the enhanced picture right of it, or
    // swapped; holdOriginal shows the original everywhere. Off when the preset sets no shaders for this view
    struct Compare
    {
        bool on = false;
        double viewX = 0;
        bool originalLeft = true;
        bool holdOriginal = false;
        bool operator==(const Compare &) const = default;
    };
    void setCompare(const Compare &compare);
    Compare compare() const { return m_compare; }
    // The decoded frame's rectangle the shaders get now, empty for the whole frame
    QRect enhanceCrop() const { return m_crop; }

    // RTX VSR: with the live preset, when the runtime is ready and the picture is scaled up, NVIDIA's VSR runs as a
    // vapoursynth filter instead of the GLSL chain; if mpv disables that filter the GLSL chain takes over for this player
    bool superRes() const { return m_superRes; }
    void setSuperRes(bool on);

    // Audio preset (音效): an `af` chain after the user's own, applied live
    audiofx::Preset audioFx() const { return m_audioFx; }
    void setAudioFx(audiofx::Preset preset);
    QString audioFxInfo() const { return m_audioFxInfo; }
    // 补帧: the requested mode; while it runs, dropped frames step it down a rung at a time, then off, until the
    // mode is picked again or the video size changes
    interp::Mode interpolation() const { return m_interp; }
    void setInterpolation(interp::Mode mode);
    bool interpolationAvailable() const { return m_interpBundle.has_value(); }
    int interpolationMultiplier() const; // what runs now, 0 when off
    QString interpolationInfo() const { return m_interpInfo; } // what runs, or why it does not
    // 补帧, 画质增强, 硬解, 音效 as mpv runs them now (vf, glsl-shaders, hwdec-current, af read back)
    QList<effects::Status> effects() const { return m_effects; }
    // 画质横幅: what this file brings (杜比视界, HDR, 4K, high frame rate) and what the player adds right now
    badges::Signal playbackSignal() const { return m_effective; }
    QVariantMap qualityBanner() const { return m_banner; }
    // Why the current file did not play; empty while it plays and from the next file on
    PlaybackError playbackError() const { return m_error; }

signals:
    void pathChanged();
    void pausedChanged();
    void positionChanged();
    void durationChanged();
    void volumeChanged();
    void mutedChanged();
    void speedChanged();
    void hwdecChanged();
    void hwdecCurrentChanged();
    void mediaTitleChanged();
    void eofReachedChanged();
    void subtitleDelayChanged();
    void tracksChanged();
    void chaptersChanged();
    void bufferedRangesChanged();
    void videoSizeChanged();
    void enhanceChanged();
    void audioFxChanged();
    void effectsChanged();
    // the governor stepped 补帧 down (or turned it off) by itself; message is for the OSD
    void interpolationFellBack(const QString &message);
    void qualityBannerChanged();
    void fileLoaded();
    void endFile(const QString &reason);
    void errorOccurred(const QString &message); // mpv's own text (PlaybackError::detail)
    void playbackErrorChanged();

private:
    void initHandle(const MpvOptions &options);
    void observeAll();
    void drainEvents();
    void handleEvent(const mpv_event *event);
    void handleProperty(quint64 id, const void *data);
    void setTracks(const QVariantList &list);
    static void onWakeup(void *ctx);
    bool applyEnhance(); // true when enhanceInfo changed
    // reply_userdata of applyEnhance's sets: this plus the option's index in enhance::kManaged
    static constexpr quint64 kEnhanceReply = 1000;
    // reply_userdata of sampleInterpolation's async gets: this plus the interp::Poll field
    static constexpr quint64 kInterpReply = 2000;
    void viewMoved();    // applies a size or split change at most once per 60 ms
    // the chain as it runs: each shader rewritten to follow the view, with the crop and comparison shaders around it
    QByteArray localShaders(const QByteArray &chain);
    QString shaderFile(const enhance::Shader &shader);
    QString followingCopy(const QString &bundled);
    QString shaderProblem(const QString &bundled); // enhance::planeOverflow of a bundled shader, cached
    void writeView(); // video-zoom / video-pan for m_view, compensated for the crop
    void applyAudioFx();
    bool updateAudioFxInfo(); // true when audioFxInfo changed
    void resetInterpolation();
    void sampleInterpolation();
    void finishInterpolationSample();
    void stepDownInterpolation(const QString &reason);
    std::optional<QSize> superResOutput() const; // the size VSR outputs now, none when the GLSL chain runs instead
    void updateEffects();
    void updateBanner();
    void writeSubtitlePos();
    void setExternalFiles(const QString &path);

    std::shared_ptr<mpv_handle> m_handle;
    std::atomic_bool m_wakeupQueued{false};
    QString m_path;
    bool m_paused = false;
    double m_position = 0;
    double m_duration = 0;
    double m_volume = 100;
    bool m_muted = false;
    double m_speed = 1;
    QString m_hwdec;
    QString m_hwdecCurrent;
    QString m_mediaTitle;
    bool m_eof = false;
    QVariantList m_audioTracks;
    QVariantList m_subtitleTracks;
    QVariantList m_videoTracks;
    QVariantList m_chapters;
    QVariantList m_buffered;
    QSize m_videoSize;
    bool m_subLift = false;
    int m_subPos = 100;
    double m_liftFraction = 0;
    double m_subOffset = 0;
    double m_subDelay = 0;
    double m_subDelayBase = 0; // sub-delay from mpv.conf, where each new file starts
    bool m_externalTracks = false;
    enhance::Preset m_enhance = enhance::Preset::Off;
    enhance::Target m_enhanceTarget{{}, {}, enhance::bundledShaderDir()};
    QHash<QByteArray, QByteArray> m_enhanceBase;    // managed options as they were before the first preset
    QHash<QByteArray, QByteArray> m_enhanceApplied; // what was last set, so a resize does not recompile shaders
    QString m_enhanceInfo = QStringLiteral("原画");
    audiofx::Preset m_audioFx = audiofx::Preset::Off;
    QString m_sofa = audiofx::bundledSofa();
    std::optional<QByteArray> m_afBase; // `af` as it was before the first preset (mpv.conf included)
    QByteArray m_afApplied;
    int m_audioChannels = 0;
    QString m_audioFxInfo = QStringLiteral("原声");
    enhance::Level m_level = enhance::Level::Standard;
    interp::Mode m_interp = interp::Mode::Off;
    std::optional<interp::Bundle> m_interpBundle = interp::bundled();
    QList<int> m_interpLadder;
    int m_interpRung = 0; // index into m_interpLadder; past its end the governor (or a failure) turned it off
    QString m_interpNote; // why it is off or lower than asked
    QString m_interpInfo;
    interp::Governor m_governor;
    interp::Poll m_interpPoll;
    QTimer m_interpTimer;
    QElapsedTimer m_clock;
    QString m_interpModel; // label of the model the running rung uses
    livesr::Tier m_liveSr; // 真人 + 高: SPAN on TensorRT
    bool m_spanOn = false;  // its entry is in the vf set last
    bool m_superRes = false;
    bool m_vsrFailed = false; // mpv disabled the VSR filter: the GLSL chain from now on
    std::optional<vsr::Bundle> m_vsrBundle = vsr::bundled();
    QString m_vsrInfo; // what VSR does now, empty when it does not run
    effects::Readback m_readback;
    QList<effects::Status> m_effects;
    bool m_headless = false;
    badges::Signal m_signal;    // as mpv reported it
    badges::Signal m_effective; // with what the player adds and what the screen gets
    QVariantMap m_banner;
    PlaybackError m_error;
    QString m_lastErrorLog; // the last error-level log line since the current file started
    video::ZoomPan m_view;
    QSizeF m_viewPx;
    int m_rotate = 0;
    QRect m_crop;           // what the crop shader keeps, empty for none
    QByteArray m_chainPasses; // the chain localShaders made, without the crop and split passes
    QByteArray m_armedPasses; // the passes the crash guard was last armed for; empty while the stock chain runs
    video::ZoomPan m_mpvView; // what mpv was last given
    Compare m_compare;
    QTimer m_viewThrottle;  // single shot; a change while it runs waits for it
    bool m_viewPending = false;
    std::unique_ptr<QTemporaryDir> m_generated; // the generated and rewritten shaders, removed with the player
    QHash<QString, QString> m_following;        // bundled shader -> its view-following copy
    QHash<QString, QString> m_shaderProblems;   // bundled shader -> why it must not run, empty when it may
    QString m_enhanceProblem;                   // why the chain was left out this time, empty when it runs
    std::unique_ptr<enhance::CrashGuard> m_guard; // windowed players only
    QTimer m_guardSettle;                       // a set chain that drew this long disarms the guard
    QString m_chainDir;                         // where the running chain's shaders are
};

} // namespace mitemite
