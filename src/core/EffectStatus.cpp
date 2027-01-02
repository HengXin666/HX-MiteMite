#include "EffectStatus.h"

#include "AudioEffect.h"
#include "Interpolation.h"
#include "SuperRes.h"

#include <cmath>

namespace mitemite::effects {
namespace {

Status off(Effect e) { return {e, State::Off, {}}; }
Status on(Effect e, const QString &text) { return {e, State::On, text}; }
Status blocked(Effect e, const QString &why) { return {e, State::Blocked, why}; }

Status interpolation(const Wanted &w, const Readback &mpv)
{
    const Effect e = Effect::Interpolation;
    if (!w.interpolation)
        return off(e);
    if (!w.interpolationBuilt)
        return blocked(e, QStringLiteral("此版本不含补帧"));
    if (w.multiplier == 0)
        return blocked(e, w.interpolationNote.isEmpty() ? QStringLiteral("此片源不补帧") : w.interpolationNote);
    if (!mpv.loaded)
        return blocked(e, QStringLiteral("等待视频"));
    if (!mpv.vf.contains(interp::kLabel))
        return blocked(e, QStringLiteral("滤镜未加载"));
    QString text = QStringLiteral("×%1").arg(w.multiplier);
    if (!w.interpolationModel.isEmpty())
        text += u' ' + w.interpolationModel;
    if (mpv.vfFps > 0)
        text += QStringLiteral(" · %1 fps").arg(std::lround(mpv.vfFps));
    return on(e, text);
}

Status enhance(const Wanted &w, const Readback &mpv)
{
    const Effect e = Effect::Enhance;
    if (!w.enhance)
        return off(e);
    if (!mpv.loaded)
        return blocked(e, QStringLiteral("等待视频"));
    if (w.enhanceVsr)
        return mpv.vf.contains(vsr::kLabel) ? on(e, w.enhanceInfo) : blocked(e, QStringLiteral("RTX VSR 滤镜未加载"));
    if (w.shaderDir.isEmpty() || !mpv.glslShaders.contains(w.shaderDir.toUtf8()))
        return blocked(e, w.enhanceInfo.isEmpty() ? QStringLiteral("着色器未加载") : w.enhanceInfo);
    return on(e, w.enhanceInfo);
}

Status hwdec(const Wanted &w, const Readback &mpv)
{
    const Effect e = Effect::Hwdec;
    if (w.hwdec.isEmpty() || w.hwdec == u"no")
        return off(e);
    if (!mpv.loaded)
        return blocked(e, QStringLiteral("等待视频"));
    if (mpv.hwdecCurrent.isEmpty() || mpv.hwdecCurrent == u"no")
        return blocked(e, QStringLiteral("不支持此编码, 已软解"));
    return on(e, mpv.hwdecCurrent);
}

Status audioFx(const Wanted &w, const Readback &mpv)
{
    const Effect e = Effect::AudioFx;
    if (!w.audioFx)
        return off(e);
    if (!mpv.loaded)
        return blocked(e, QStringLiteral("等待视频"));
    if (mpv.audioTracks == 0)
        return blocked(e, QStringLiteral("没有音轨"));
    if (!mpv.audioPlaying)
        return blocked(e, QStringLiteral("音轨关闭或没有音频设备"));
    if (!mpv.af.contains(audiofx::kLabel))
        return blocked(e, QStringLiteral("音频滤镜未加载"));
    return on(e, w.audioFxInfo);
}

} // namespace

QList<Status> evaluate(const Wanted &wanted, const Readback &mpv)
{
    return {interpolation(wanted, mpv), enhance(wanted, mpv), hwdec(wanted, mpv), audioFx(wanted, mpv)};
}

QString key(Effect effect)
{
    switch (effect) {
    case Effect::Interpolation: return QStringLiteral("interpolation");
    case Effect::Enhance: return QStringLiteral("enhance");
    case Effect::Hwdec: return QStringLiteral("hwdec");
    case Effect::AudioFx: return QStringLiteral("audioFx");
    }
    return {};
}

QString name(State state)
{
    switch (state) {
    case State::Off: return QStringLiteral("off");
    case State::On: return QStringLiteral("on");
    case State::Blocked: return QStringLiteral("blocked");
    }
    return {};
}

} // namespace mitemite::effects
