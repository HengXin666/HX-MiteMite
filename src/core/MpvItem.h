// Qt Quick item that plays video through libmpv's OpenGL render API; needs the OpenGL scene graph
#pragma once

#include "MpvCore.h"

#include <QQuickFramebufferObject>

namespace mitemite {

class MpvItem : public QQuickFramebufferObject
{
    Q_OBJECT
    Q_PROPERTY(QString path READ path WRITE setPath NOTIFY pathChanged)
    Q_PROPERTY(bool paused READ paused WRITE setPaused NOTIFY pausedChanged)
    Q_PROPERTY(double position READ position WRITE setPosition NOTIFY positionChanged)
    Q_PROPERTY(double duration READ duration NOTIFY durationChanged)
    Q_PROPERTY(double volume READ volume WRITE setVolume NOTIFY volumeChanged)
    Q_PROPERTY(bool muted READ muted WRITE setMuted NOTIFY mutedChanged)
    Q_PROPERTY(double speed READ speed WRITE setSpeed NOTIFY speedChanged)
    Q_PROPERTY(QString hwdec READ hwdec WRITE setHwdec NOTIFY hwdecChanged)
    Q_PROPERTY(QString hwdecCurrent READ hwdecCurrent NOTIFY hwdecCurrentChanged)
    Q_PROPERTY(QString mediaTitle READ mediaTitle NOTIFY mediaTitleChanged)
    Q_PROPERTY(bool eofReached READ eofReached NOTIFY eofReachedChanged)
    Q_PROPERTY(QVariantList audioTracks READ audioTracks NOTIFY tracksChanged)
    Q_PROPERTY(QVariantList subtitleTracks READ subtitleTracks NOTIFY tracksChanged)
    Q_PROPERTY(QVariantList videoTracks READ videoTracks NOTIFY tracksChanged)
    Q_PROPERTY(QVariantList chapters READ chapters NOTIFY chaptersChanged)
    Q_PROPERTY(QVariantList bufferedRanges READ bufferedRanges NOTIFY bufferedRangesChanged)
    Q_PROPERTY(QSize videoSize READ videoSize NOTIFY videoSizeChanged)
    Q_PROPERTY(bool subtitleLiftSupported READ subtitleLiftSupported CONSTANT)
    // seconds, positive shows subtitles later
    Q_PROPERTY(double subtitleDelay READ subtitleDelay WRITE setSubtitleDelay NOTIFY subtitleDelayChanged)
    // 画质增强 preset: "off" | "anime" | "live"; enhanceInfo says what it does for this video on this screen
    Q_PROPERTY(QString enhance READ enhance WRITE setEnhance NOTIFY enhanceChanged)
    Q_PROPERTY(QString enhanceInfo READ enhanceInfo NOTIFY enhanceChanged)
    // 音效 preset: "off" | "anime" | "live" | "surround"; audioFxInfo says what it does to this track
    Q_PROPERTY(QString audioFx READ audioFx WRITE setAudioFx NOTIFY audioFxChanged)
    Q_PROPERTY(QString audioFxInfo READ audioFxInfo NOTIFY audioFxChanged)
    // "standard" | "high" (Anime4K VL; only the anime preset has a second level)
    Q_PROPERTY(QString enhanceLevel READ enhanceLevel WRITE setEnhanceLevel NOTIFY enhanceChanged)
    // the live preset upscales with NVIDIA RTX VSR when its runtime is ready (see MpvCore::setSuperRes)
    Q_PROPERTY(bool superRes READ superRes WRITE setSuperRes NOTIFY enhanceChanged)
    // 补帧: "off" | "x2" | "display"; false in builds whose libmpv has no VapourSynth
    Q_PROPERTY(QString interpolation READ interpolation WRITE setInterpolation NOTIFY enhanceChanged)
    Q_PROPERTY(bool interpolationAvailable READ interpolationAvailable CONSTANT)
    Q_PROPERTY(QString interpolationInfo READ interpolationInfo NOTIFY enhanceChanged)
    // [{key: "interpolation" | "enhance" | "hwdec" | "audioFx", state: "off" | "on" | "blocked", text}], what mpv
    // really runs (see effects::evaluate); text says what runs, or why an effect that is asked for does not
    Q_PROPERTY(QVariantList effects READ effects NOTIFY effectsChanged)
    // 对比: a split line at compareX (item coordinates) with the original on one side and the enhanced picture on the
    // other (original left unless compareSwap); showOriginal shows the original everywhere while it is held
    Q_PROPERTY(bool compare READ compare WRITE setCompare NOTIFY compareChanged)
    Q_PROPERTY(double compareX READ compareX WRITE setCompareX NOTIFY compareChanged)
    Q_PROPERTY(bool compareSwap READ compareSwap WRITE setCompareSwap NOTIFY compareChanged)
    Q_PROPERTY(bool showOriginal READ showOriginal WRITE setShowOriginal NOTIFY compareChanged)
    // 画质横幅: {tier, headline, tags, note} for what this file brings and the player adds; empty when nothing
    Q_PROPERTY(QVariantMap qualityBanner READ qualityBanner NOTIFY qualityBannerChanged)
    // {title, hint, detail} when the current file did not play (see PlaybackError), else empty
    Q_PROPERTY(QVariantMap playbackError READ playbackError NOTIFY playbackErrorChanged)

public:
    explicit MpvItem(QQuickItem *parent = nullptr);
    ~MpvItem() override;

    // Call before the first QQuickWindow exists: the item renders only on the OpenGL scene graph
    static void requireOpenGL();

    Renderer *createRenderer() const override;
    MpvCore *core() const { return m_core; }

    QString path() const { return m_path; }
    void setPath(const QString &path);
    bool paused() const { return m_core->paused(); }
    void setPaused(bool on) { m_core->setPaused(on); }
    double position() const { return m_core->position(); }
    void setPosition(double s) { m_core->seek(s, false, false); }
    double duration() const { return m_core->duration(); }
    double volume() const { return m_core->volume(); }
    void setVolume(double v) { m_core->setVolume(v); }
    bool muted() const { return m_core->muted(); }
    void setMuted(bool on) { m_core->setMuted(on); }
    double speed() const { return m_core->speed(); }
    void setSpeed(double s) { m_core->setSpeed(s); }
    QString hwdec() const { return m_core->hwdec(); }
    void setHwdec(const QString &mode) { m_core->setHwdec(mode); }
    QString hwdecCurrent() const { return m_core->hwdecCurrent(); }
    QString mediaTitle() const { return m_core->mediaTitle(); }
    bool eofReached() const { return m_core->eofReached(); }
    QVariantList audioTracks() const { return m_core->audioTracks(); }
    QVariantList subtitleTracks() const { return m_core->subtitleTracks(); }
    QVariantList videoTracks() const { return m_core->videoTracks(); }
    QVariantList chapters() const { return m_core->chapters(); }
    QVariantList bufferedRanges() const { return m_core->bufferedRanges(); }
    QSize videoSize() const { return m_core->videoSize(); }
    bool subtitleLiftSupported() const { return m_core->subtitleLiftSupported(); }
    double subtitleDelay() const { return m_core->subtitleDelay(); }
    void setSubtitleDelay(double s) { m_core->setSubtitleDelay(s); }
    QString enhance() const { return enhance::name(m_core->enhance()); }
    void setEnhance(const QString &preset);
    QString enhanceInfo() const { return m_core->enhanceInfo(); }
    QString audioFx() const { return audiofx::name(m_core->audioFx()); }
    void setAudioFx(const QString &preset);
    QString audioFxInfo() const { return m_core->audioFxInfo(); }
    QString enhanceLevel() const { return enhance::name(m_core->enhanceLevel()); }
    void setEnhanceLevel(const QString &level);
    bool superRes() const { return m_core->superRes(); }
    void setSuperRes(bool on) { m_core->setSuperRes(on); }
    QString interpolation() const { return interp::name(m_core->interpolation()); }
    void setInterpolation(const QString &mode);
    bool interpolationAvailable() const { return m_core->interpolationAvailable(); }
    QString interpolationInfo() const { return m_core->interpolationInfo(); }
    QVariantList effects() const;
    QVariantMap qualityBanner() const { return m_core->qualityBanner(); }
    QVariantMap playbackError() const { return m_core->playbackError().toMap(); }
    bool compare() const { return m_core->compare().on; }
    void setCompare(bool on);
    double compareX() const { return m_compareX; }
    void setCompareX(double x);
    bool compareSwap() const { return !m_core->compare().originalLeft; }
    void setCompareSwap(bool swap);
    bool showOriginal() const { return m_core->compare().holdOriginal; }
    void setShowOriginal(bool on);

    Q_INVOKABLE void play() { m_core->setPaused(false); }
    Q_INVOKABLE void pause() { m_core->setPaused(true); }
    Q_INVOKABLE void togglePause() { m_core->setPaused(!m_core->paused()); }
    Q_INVOKABLE void seek(double seconds, bool relative = false, bool exact = true);
    Q_INVOKABLE void stepFrame(bool backwards = false) { m_core->stepFrame(backwards); }
    Q_INVOKABLE void selectTrack(const QString &type, int id) { m_core->selectTrack(type, id); }
    Q_INVOKABLE void addSubtitle(const QString &file) { m_core->addSubtitle(file, true); }
    Q_INVOKABLE void addAudio(const QString &file) { m_core->addAudio(file, true); }
    // sub-scale and a move up (percent of the video height) on top of the lift; see MpvCore
    Q_INVOKABLE void setSubtitleScale(double scale) { m_core->setSubtitleScale(scale); }
    Q_INVOKABLE void setSubtitleOffset(double percent) { m_core->setSubtitleOffset(percent); }
    // video-zoom, video-pan-x, video-pan-y (see video::ZoomPan); the enhancement follows the visible part
    Q_INVOKABLE void setView(double zoom, double panX, double panY) { m_core->setView({zoom, panX, panY}); }
    Q_INVOKABLE void setOption(const QString &name, const QString &value) { m_core->setPropertyString(name, value); }
    Q_INVOKABLE void command(const QStringList &args) { m_core->command(args); }
    Q_INVOKABLE void stop();
    // Raise bottom-aligned subtitles by fraction of the video height; ASS styling and signs stay as authored
    Q_INVOKABLE void setSubtitleLift(double fraction) { m_core->setSubtitleLift(fraction); }
    // Current frame without subtitles
    Q_INVOKABLE QImage screenshot() { return m_core->screenshot(false); }

    // The render thread made its mpv render context; a path set before is loaded now
    void onRendererReady();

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
    void interpolationFellBack(const QString &message);
    void qualityBannerChanged();
    void compareChanged();
    void fileLoaded();
    void endFile(const QString &reason);
    void errorOccurred(const QString &message);
    void playbackErrorChanged();

protected:
    void itemChange(ItemChange change, const ItemChangeData &value) override;
    void geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) override;

private:
    void forwardSignals();
    void trackScreen();
    void updateCompare(MpvCore::Compare c);
    double devicePixelRatio() const;

    MpvCore *m_core;
    QString m_path;
    bool m_rendererReady = false;
    QMetaObject::Connection m_screenConnection;
    double m_compareX = 0;
};

} // namespace mitemite
