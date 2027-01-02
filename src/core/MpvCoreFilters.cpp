// MpvCore's filters: picture enhancement (vf / shaders), 补帧 with its governor, and the audio preset (af)
#include "MpvCore.h"
#include "OpenTrace.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <mpv/client.h>

#include <algorithm>
#include <cmath>

namespace mitemite {

void MpvCore::setEnhance(enhance::Preset preset)
{
    if (preset == m_enhance)
        return;
    m_enhance = preset;
    if (preset == enhance::Preset::Off && m_guard)
        m_guard->reset();
    applyEnhance();
    emit enhanceChanged();
}

void MpvCore::setSuperRes(bool on)
{
    if (on == m_superRes)
        return;
    m_superRes = on;
    m_vsrFailed = false; // turning it on again is how the user asks for another try
    applyEnhance();
    emit enhanceChanged();
}

std::optional<QSize> MpvCore::superResOutput() const
{
    const QSize source = m_enhanceTarget.source;
    if (m_enhance != enhance::Preset::Live || !m_superRes || m_vsrFailed || !m_vsrBundle ||
        !vsr::Runtime::instance().ready() || source.isEmpty())
        return std::nullopt;
    // NVIDIA's VSR is an SDR model, and HDR goes through it as 8 bits: HDR keeps the GLSL chain
    if (m_signal.gamma == u"pq" || m_signal.gamma == u"hlg")
        return std::nullopt;
    const QSize out = vsr::outputSize(source, m_enhanceTarget.screen, m_enhanceTarget.quarterTurn);
    const bool restore = out == source && source.height() >= vsr::kRestoreMin && source.height() <= vsr::kRestoreMax;
    if ((out == source && !restore) || !interp::prepareRuntime()) // the .vpy runs on the same Python as RIFE's
        return std::nullopt;
    return out;
}

void MpvCore::setEnhanceLevel(enhance::Level level)
{
    if (level == m_level)
        return;
    m_level = level;
    applyEnhance();
    emit enhanceChanged();
}

void MpvCore::setEnhanceScreen(QSize screen, double refreshRate)
{
    if (screen == m_enhanceTarget.screen && std::abs(refreshRate - m_enhanceTarget.displayFps) < 0.01)
        return;
    m_enhanceTarget.screen = screen;
    m_enhanceTarget.displayFps = refreshRate;
    if (applyEnhance())
        emit enhanceChanged();
}

void MpvCore::setView(video::ZoomPan view)
{
    if (view == m_view)
        return;
    m_view = view;
    // at once: a crop that no longer holds the visible part would show its clamped edge
    if (applyEnhance())
        emit enhanceChanged();
}

void MpvCore::setViewSize(QSizeF devicePixels)
{
    if (devicePixels == m_viewPx)
        return;
    m_viewPx = devicePixels;
    viewMoved();
}

void MpvCore::setCompare(const Compare &compare)
{
    if (compare == m_compare)
        return;
    m_compare = compare;
    viewMoved();
}

void MpvCore::viewMoved()
{
    if (m_viewThrottle.isActive()) {
        m_viewPending = true;
        return;
    }
    if (applyEnhance())
        emit enhanceChanged();
    m_viewThrottle.start();
}

void MpvCore::writeView()
{
    const video::ZoomPan v = crop::compensate(m_view, m_crop, m_signal.size);
    if (!m_handle || v == m_mpvView)
        return;
    m_mpvView = v;
    // not waited for: this runs on every mouse move of a drag, and a waited set holds the UI thread until mpv's
    // playback loop is free, up to 30 ms on an idle player and the whole frame time of a busy video filter (tst_mpv
    // dragDoesNotWaitForPlayback). mpv runs a client's requests in order, after the shaders set just before
    mpv_handle *h = m_handle.get();
    mpv_set_property_async(h, 0, "video-zoom", MPV_FORMAT_DOUBLE, &m_mpvView.zoom);
    mpv_set_property_async(h, 0, "video-pan-x", MPV_FORMAT_DOUBLE, &m_mpvView.panX);
    mpv_set_property_async(h, 0, "video-pan-y", MPV_FORMAT_DOUBLE, &m_mpvView.panY);
}

QString MpvCore::shaderFile(const enhance::Shader &shader)
{
    if (!m_generated) {
        m_generated = std::make_unique<QTemporaryDir>(QDir::tempPath() + QStringLiteral("/hx-mitemite-shaders-XXXXXX"));
        if (!m_generated->isValid()) {
            m_generated.reset();
            return {};
        }
    }
    // mpv caches a shader by its path: the name carries the content, so a file is written once
    const QString path = m_generated->filePath(shader.fileName);
    if (!QFile::exists(path)) {
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly) || f.write(shader.text) != shader.text.size())
            return {};
    }
    return path;
}

QString MpvCore::followingCopy(const QString &bundled)
{
    // the pixel aspect goes into the rewritten WHEN lines (and so into the name): anamorphic video gets its own copy
    double aspect = 1;
    if (!m_signal.size.isEmpty() && !m_videoSize.isEmpty())
        aspect = (double(m_videoSize.width()) / m_videoSize.height()) /
                 (double(m_signal.size.width()) / m_signal.size.height());
    aspect = std::abs(aspect - 1) < 0.002 ? 1 : std::round(aspect * 10000) / 10000;
    const QString key = bundled + QLatin1Char('|') + QString::number(aspect);
    if (const auto it = m_following.constFind(key); it != m_following.cend())
        return *it;
    QFile in(bundled);
    if (!in.open(QIODevice::ReadOnly))
        return {};
    const QString prefix = aspect == 1 ? QStringLiteral("view-") : QStringLiteral("view-p%1-").arg(aspect);
    const QString copy = shaderFile({prefix + QFileInfo(bundled).fileName(), enhance::followView(in.readAll(), aspect)});
    if (!copy.isEmpty())
        m_following.insert(key, copy);
    return copy;
}

QString MpvCore::shaderProblem(const QString &bundled)
{
    if (const auto it = m_shaderProblems.constFind(bundled); it != m_shaderProblems.cend())
        return *it;
    QFile in(bundled);
    const QString bad = in.open(QIODevice::ReadOnly) ? enhance::planeOverflow(in.readAll()) : QString();
    m_shaderProblems.insert(bundled, bad);
    return bad;
}

QByteArray MpvCore::localShaders(const QByteArray &chain)
{
    // a pass vo_gpu would abort on leaves the whole chain out: the original plays
    for (const QString &s : QString::fromUtf8(chain).split(u':', Qt::SkipEmptyParts))
        if (const QString bad = shaderProblem(s); !bad.isEmpty()) {
            qWarning("enhance: %s left out: %s", qPrintable(QFileInfo(s).fileName()), qPrintable(bad));
            m_enhanceProblem = bad;
            m_crop = {};
            m_chainDir.clear();
            m_chainPasses.clear();
            return m_enhanceBase.value("glsl-shaders");
        }
    const QSize frame = m_signal.size;
    const video::ViewRects view = video::visibleRects(frame, QSizeF(m_videoSize), m_viewPx, m_view);
    // a crop only for Anime4K (the live chain works on the planes, before NATIVE), and for frames the geometry
    // describes; it is kept while it holds the visible part, so small pans move mpv's zoom alone
    QRect crop;
    if (m_enhance == enhance::Preset::Anime && !view.isEmpty() && m_rotate % 180 == 0)
        crop = crop::serves(m_crop, view.source, frame) ? m_crop
                                                         : crop::bake(view.source, frame, crop::kPanMargin, m_crop);
    QStringList all;
    if (!crop.isEmpty())
        all << shaderFile(enhance::cropShader(crop));
    const bool comparing = m_compare.on || m_compare.holdOriginal;
    if (comparing)
        all << shaderFile(enhance::saveOriginal(m_enhance));
    for (const QString &s : QString::fromUtf8(chain).split(u':', Qt::SkipEmptyParts))
        all << followingCopy(s);
    if (comparing) {
        const double split =
            m_compare.holdOriginal ? 1.0 : crop::splitInTexture(m_compare.viewX, view, crop, frame);
        all << shaderFile(enhance::mixShader(m_enhance, split, m_compare.holdOriginal || m_compare.originalLeft));
    }
    if (all.contains(QString())) { // no temporary directory: the stock chain on the whole frame
        m_crop = {};
        m_chainDir = m_enhanceTarget.shaderDir;
        m_chainPasses = chain;
        return chain;
    }
    // the passes without the crop and the split line, which move with the view
    QStringList passes = all;
    if (!crop.isEmpty())
        passes.removeFirst();
    if (comparing)
        passes.removeLast();
    m_chainPasses = passes.join(u':').toUtf8();
    m_crop = crop;
    m_chainDir = m_generated->path();
    return all.join(u':').toUtf8();
}

void MpvCore::setInterpolation(interp::Mode mode)
{
    // picking a mode again is how the user asks for another try after a fallback
    m_interp = mode;
    resetInterpolation();
    applyEnhance();
    emit enhanceChanged();
}

int MpvCore::interpolationMultiplier() const
{
    if (m_interp == interp::Mode::Off || !m_interpBundle || m_interpRung >= m_interpLadder.size())
        return 0;
    return m_interpLadder.at(m_interpRung);
}

void MpvCore::resetInterpolation()
{
    m_interpPoll.cancel();
    m_interpRung = 0;
    m_interpNote.clear();
    m_governor.restart();
}

// Once a second while 补帧 runs: two bad windows after the warm-up and it goes down a rung. The readings are async
// gets answered on the event path, so the GUI thread never waits on mpv's core
void MpvCore::sampleInterpolation()
{
    if (!m_handle || interpolationMultiplier() == 0 || m_interpPoll.busy())
        return;
    m_interpPoll.begin(m_clock.elapsed() / 1000.0);
    for (int f = 0; f < interp::Poll::kFields; ++f) {
        const auto field = interp::Poll::Field(f);
        const bool count = field == interp::Poll::Drops || field == interp::Poll::DecoderDrops;
        const bool flag = field == interp::Poll::Seeking || field == interp::Poll::PausedForCache;
        const mpv_format format = count ? MPV_FORMAT_INT64 : flag ? MPV_FORMAT_FLAG : MPV_FORMAT_DOUBLE;
        if (mpv_get_property_async(m_handle.get(), kInterpReply + f, interp::Poll::name(field), format) < 0 &&
            m_interpPoll.reply(f, std::nullopt))
            finishInterpolationSample();
    }
}

void MpvCore::finishInterpolationSample()
{
    const int multiplier = interpolationMultiplier();
    if (multiplier == 0)
        return;
    if (std::lround(m_interpPoll.vfFps()) != std::lround(m_readback.vfFps)) {
        m_readback.vfFps = m_interpPoll.vfFps();
        updateEffects();
    }
    const double fps = (m_enhanceTarget.sourceFps > 0 ? m_enhanceTarget.sourceFps : 24.0) * multiplier;
    if (m_governor.overloaded(m_interpPoll.sample(!m_path.isEmpty(), m_paused, m_eof), fps))
        stepDownInterpolation(QStringLiteral("显卡跟不上"));
}

void MpvCore::stepDownInterpolation(const QString &reason)
{
    m_interpPoll.cancel();
    ++m_interpRung;
    m_interpNote = reason;
    applyEnhance();
    emit enhanceChanged();
    const int next = interpolationMultiplier();
    emit interpolationFellBack(next ? reason + QStringLiteral(", 补帧降到 ×") + QString::number(next)
                                    : reason + QStringLiteral(", 已关闭补帧"));
}

bool MpvCore::applyEnhance()
{
    if (!m_handle)
        return false;
    mpv_handle *h = m_handle.get();
    if (m_enhanceBase.isEmpty()) {
        for (const char *key : enhance::kManaged) {
            char *v = mpv_get_property_string(h, key);
            m_enhanceBase.insert(key, v ? QByteArray(v) : QByteArray());
            mpv_free(v);
        }
        m_enhanceApplied = m_enhanceBase;
    }
    QHash<QByteArray, QByteArray> want = m_enhanceBase;
    m_enhanceTarget.viewScale =
        video::visibleRects(m_signal.size, QSizeF(m_videoSize), m_viewPx, m_view).scale;
    m_enhanceTarget.quarterTurn = m_rotate % 180 != 0;
    m_enhanceProblem.clear();
    // the last run died right after a chain was set: this version plays the original until 画质增强 is turned off
    // and on again
    const bool held = m_enhance != enhance::Preset::Off && m_guard && m_guard->tripped();
    bool chain = false;
    const std::optional<QSize> vsrOut = held ? std::nullopt : superResOutput();
    const enhance::Options set =
        held || vsrOut ? enhance::Options{} : enhance::options(m_enhance, m_level, m_enhanceTarget);
    for (const auto &[key, value] : set) {
        chain = chain || key == "glsl-shaders";
        want.insert(key, key == "glsl-shaders" ? localShaders(value) : value);
    }
    if (!chain || !m_enhanceProblem.isEmpty())
        m_crop = {};
    m_enhanceTarget.cropped = !m_crop.isEmpty();
    const interp::Model model = interp::pick(
        m_enhance == enhance::Preset::Anime ? interp::Model::Anime : interp::Model::General, m_enhanceTarget.source,
        m_enhanceTarget.sourceFps);
    m_interpLadder = interp::ladder(m_interp, m_enhanceTarget.sourceFps, m_enhanceTarget.displayFps,
                                    m_enhanceTarget.source, model);
    if (m_interp != interp::Mode::Off && m_interpLadder.isEmpty())
        m_interpNote = QStringLiteral("此分辨率显卡跟不上");
    const int multiplier = interpolationMultiplier();
    if (multiplier > 0 && !interp::prepareRuntime()) {
        m_interpRung = int(m_interpLadder.size());
        m_interpNote = QStringLiteral("补帧启动失败");
    } else if (multiplier > 0) {
        const QByteArray rife = interp::filter(*m_interpBundle, model, multiplier, m_enhanceTarget.source);
        const QByteArray base = m_enhanceBase.value("vf");
        want.insert("vf", base.isEmpty() ? rife : base + ',' + rife); // after the user's own filters
    }
    // 真人 + 高: SPAN for the GLSL chain when it is installed, built and keeps up; after RIFE (flow on small frames)
    m_spanOn = false;
    QString liveNote;
    if (m_enhance == enhance::Preset::Live && m_level == enhance::Level::High && !held &&
        enhance::upscale(m_enhanceTarget) > 1) {
        const double fps = (m_enhanceTarget.sourceFps > 0 ? m_enhanceTarget.sourceFps : 24.0) *
                           std::max(1, interpolationMultiplier());
        livesr::Pick pick = livesr::vapoursynthLinked() ? m_liveSr.pick(m_enhanceTarget.source, fps)
                                                         : livesr::Pick{{}, QStringLiteral("此版本不含 vapoursynth")};
        if (!pick.vf.isEmpty() && !interp::prepareRuntime())
            pick = {{}, QStringLiteral("vapoursynth 启动失败")};
        liveNote = pick.note;
        if (!pick.vf.isEmpty()) {
            m_spanOn = true;
            m_crop = {};
            want.insert("glsl-shaders", m_enhanceBase.value("glsl-shaders"));
            const QByteArray vf = want.value("vf");
            want.insert("vf", vf.isEmpty() ? pick.vf : vf + ',' + pick.vf);
        }
    }
    // after RIFE, so the in-between frames are made on the small picture; SPAN (高, when it qualifies) goes first
    m_vsrInfo.clear();
    if (vsrOut && !m_spanOn) {
        const QString vsrQuality = vsr::quality(m_enhanceTarget.source, *vsrOut, m_enhanceTarget.sourceFps);
        const QByteArray vf = want.value("vf");
        const QByteArray up = vsr::filter(*m_vsrBundle, *vsrOut, vsrQuality);
        want.insert("vf", vf.isEmpty() ? up : vf + ',' + up);
        m_vsrInfo = QStringLiteral("RTX VSR %1 · %2×%3 → %4×%5")
                        .arg(vsr::qualityLabel(vsrQuality))
                        .arg(m_enhanceTarget.source.width())
                        .arg(m_enhanceTarget.source.height())
                        .arg(vsrOut->width())
                        .arg(vsrOut->height());
    }
    if (interpolationMultiplier() > 0) {
        if (!m_interpTimer.isActive()) {
            m_governor.restart();
            m_clock.start();
            m_interpTimer.start(1000);
        }
    } else {
        m_interpTimer.stop();
        m_interpPoll.cancel();
        m_readback.vfFps = 0;
    }
    m_interpModel = interp::modelLabel(model);
    for (auto it = want.cbegin(); it != want.cend(); ++it) {
        if (m_enhanceApplied.value(it.key()) == it.value())
            continue;
        // not waited for: setting a new chain while a file plays blocked the caller 0.17-0.37 s before mpv drew
        // the next frame (bench/open_bench.py --apply late vs async, #81). mpv runs a client's requests in order,
        // so a later set or read sees this one; a refusal comes back in handleEvent
        const char *value = it.value().constData();
        const auto index = std::find(std::begin(enhance::kManaged), std::end(enhance::kManaged), it.key()) -
                           std::begin(enhance::kManaged);
        mpv_set_property_async(h, kEnhanceReply + quint64(index), it.key().constData(), MPV_FORMAT_STRING, &value);
        if (it.key() == "glsl-shaders" && !it.value().isEmpty())
            trace::mark("glsl-shaders set");
        // a new crop or split line reuses passes that drew: arming writes and syncs a file on this thread, which
        // during a drag is the only disk wait left
        if (it.key() == "glsl-shaders" && m_guard) {
            const bool stock = it.value() == m_enhanceBase.value("glsl-shaders");
            if (stock)
                m_armedPasses.clear();
            else if (m_chainPasses != m_armedPasses) {
                m_guard->arm();
                m_guardSettle.start();
                m_armedPasses = m_chainPasses;
            }
        }
        // TensorRT or NVIDIA's VFX runtime coming into the player's process: a crash right after holds the next
        // start on the original
        if (it.key() == "vf" && (it.value().contains(livesr::kLabel) || it.value().contains(vsr::kLabel)) && m_guard) {
            m_guard->arm();
            m_guardSettle.start();
        }
        m_enhanceApplied.insert(it.key(), it.value());
    }
    writeView(); // right after the shaders: a new crop moves mpv's zoom and pan with it
    QString motion;
    if (!m_interpBundle)
        motion = QStringLiteral("此版本不含补帧");
    else if (const int m = interpolationMultiplier())
        motion = QStringLiteral("×%1 %2").arg(m).arg(interp::modelLabel(model));
    else if (!m_interpNote.isEmpty())
        motion = m_interpNote + QStringLiteral(", 已关");
    QString info = m_vsrInfo.isEmpty() ? enhance::describe(m_enhance, m_level, m_enhanceTarget) : m_vsrInfo;
    if (m_spanOn)
        info = QStringLiteral("2xLiveActionV1_SPAN · TensorRT");
    else if (!liveNote.isEmpty() && !info.isEmpty())
        info += QStringLiteral(" · 高档: ") + liveNote;
    if (held)
        info = QStringLiteral("上次开启画质增强后播放器异常退出, 已改用原画; 关掉再打开画质增强可重试");
    else if (!m_enhanceProblem.isEmpty())
        info = QStringLiteral("画质增强与当前渲染不兼容 (%1), 已改用原画").arg(m_enhanceProblem);
    const bool changed = info != m_enhanceInfo || motion != m_interpInfo;
    m_enhanceInfo = info;
    m_interpInfo = motion;
    return changed;
}

void MpvCore::setAudioFx(audiofx::Preset preset)
{
    if (preset == m_audioFx)
        return;
    m_audioFx = preset;
    applyAudioFx();
    updateAudioFxInfo();
    emit audioFxChanged();
}

// Setting `af` while playing rebuilds only the audio filter chain: playback goes on with a gap of a few ms
void MpvCore::applyAudioFx()
{
    if (!m_handle)
        return;
    mpv_handle *h = m_handle.get();
    if (!m_afBase) {
        char *v = mpv_get_property_string(h, "af");
        m_afBase = v ? QByteArray(v) : QByteArray();
        mpv_free(v);
        m_afApplied = *m_afBase;
    }
    const QByteArray want = audiofx::afValue(*m_afBase, m_audioFx, m_sofa);
    if (want == m_afApplied)
        return;
    // mpv keeps the old chain when the new one does not build: then the next switch tries again
    if (mpv_set_property_string(h, "af", want.constData()) < 0) {
        qWarning("mpv: cannot set af=%s", want.constData());
        return;
    }
    m_afApplied = want;
}

void MpvCore::updateEffects()
{
    effects::Wanted w;
    w.interpolation = m_interp != interp::Mode::Off;
    w.interpolationBuilt = m_interpBundle.has_value();
    w.multiplier = interpolationMultiplier();
    w.interpolationNote = m_interpNote;
    w.interpolationModel = m_interpModel;
    w.enhance = m_enhance != enhance::Preset::Off;
    w.enhanceInfo = m_enhanceInfo;
    w.enhanceVsr = !m_vsrInfo.isEmpty();
    w.shaderDir = m_chainDir.isEmpty() ? m_enhanceTarget.shaderDir : m_chainDir;
    w.hwdec = m_hwdec;
    w.audioFx = m_audioFx != audiofx::Preset::Off;
    w.audioFxInfo = m_audioFxInfo;
    m_readback.loaded = !m_path.isEmpty() && !m_videoSize.isEmpty();
    m_readback.audioTracks = int(m_audioTracks.size());
    m_readback.audioPlaying = std::any_of(m_audioTracks.cbegin(), m_audioTracks.cend(), [](const QVariant &t) {
        return t.toMap().value(QStringLiteral("selected")).toBool();
    });
    m_readback.hwdecCurrent = m_hwdecCurrent;
    QList<effects::Status> now = effects::evaluate(w, m_readback);
    if (now == m_effects)
        return;
    m_effects = std::move(now);
    emit effectsChanged();
}

bool MpvCore::updateAudioFxInfo()
{
    const QString info = audiofx::describe(m_audioFx, m_audioChannels);
    if (info == m_audioFxInfo)
        return false;
    m_audioFxInfo = info;
    return true;
}

// 画质横幅 from the file's parameters and what actually runs: the 补帧 rung after any fallback, shaders that were
// set (a preset can apply nothing to a source that needs nothing), the surround chain mpv accepted
void MpvCore::updateBanner()
{
    badges::Signal s = m_signal;
    s.dolbyVisionProfile = -1;
    for (const QVariant &v : std::as_const(m_videoTracks)) {
        const QVariantMap t = v.toMap();
        if (t.value(QStringLiteral("selected")).toBool())
            s.dolbyVisionProfile = t.value(QStringLiteral("dolbyVisionProfile"), -1).toInt();
    }
    s.interpMultiplier = interpolationMultiplier();
    s.enhanceOn = m_enhanceApplied.value("glsl-shaders") != m_enhanceBase.value("glsl-shaders") ||
                  m_enhanceApplied.value("deband") != m_enhanceBase.value("deband") ||
                  m_enhanceApplied.value("vf").contains(vsr::kLabel);
    s.surroundOn = m_audioFx == audiofx::Preset::Surround && m_afBase && m_afApplied != *m_afBase;
    s.audioChannels = m_audioChannels;
    // vo=libmpv leaves video-target-params unset: it draws into Qt's 8-bit framebuffer with target-trc, which on
    // auto means SDR (BT.1886), so HDR is tone mapped. target-colorspace-hint needs vo=gpu-next and does nothing here
    if (s.targetGamma.isEmpty() && !m_headless && m_handle) {
        char *trc = mpv_get_property_string(m_handle.get(), "target-trc");
        const QString t = trc ? QString::fromUtf8(trc) : QString();
        mpv_free(trc);
        s.targetGamma = t.isEmpty() || t == u"auto" ? QStringLiteral("bt.1886") : t;
    }
    m_effective = s;
    const QVariantMap banner = badges::compute(s).toVariant();
    if (banner == m_banner)
        return;
    m_banner = banner;
    emit qualityBannerChanged();
}

} // namespace mitemite
