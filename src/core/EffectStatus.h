// What the player's four effects (补帧, 画质增强, 硬解, 音效) are actually doing: what was asked for checked against
// what mpv reports back, so the bar shows "running" only when the filter, shader or decoder is really in use
#pragma once

#include <QByteArray>
#include <QList>
#include <QString>

namespace mitemite::effects {

enum class Effect { Interpolation, Enhance, Hwdec, AudioFx };
// Off: the user turned it off. On: in use now. Blocked: asked for, not in use; the reason says why
enum class State { Off, On, Blocked };

struct Status
{
    Effect effect;
    State state;
    QString text; // on: what runs ("×2 · 48 fps"); blocked: why not; off: empty
    friend bool operator==(const Status &, const Status &) = default;
};

// What the user asked for, plus what the player decided from it
struct Wanted
{
    bool interpolation = false;   // a 补帧 mode other than off
    bool interpolationBuilt = true; // the build has the VapourSynth filter
    int multiplier = 0;           // the rung that runs now, 0 when none does
    QString interpolationNote;    // why it stepped down or stopped
    QString interpolationModel;   // RIFE model label of the running rung
    bool enhance = false;         // a preset other than 原画
    QString enhanceInfo;          // VideoEnhance::describe for this source and screen
    bool enhanceVsr = false;      // RTX VSR runs in `vf` instead of the shaders
    QString shaderDir;            // the bundled shaders: a glsl-shaders entry under it is ours
    QString hwdec;                // the hwdec option, "no" when off
    bool audioFx = false;         // a preset other than 原声
    QString audioFxInfo;
};

// mpv's own view, read back from its properties
struct Readback
{
    bool loaded = false;   // a file is open and its video decoded at least once
    int audioTracks = 0;     // audio tracks in the file
    bool audioPlaying = false; // one of them is selected (mpv drops it when no audio device opens)
    QByteArray vf;
    QByteArray glslShaders;
    QByteArray af;
    QString hwdecCurrent;  // empty or "no": software decoding
    double vfFps = 0;      // estimated-vf-fps: what the filter chain outputs
};

// The four, always in the order of Effect
QList<Status> evaluate(const Wanted &wanted, const Readback &mpv);

QString key(Effect effect);   // "interpolation" | "enhance" | "hwdec" | "audioFx"
QString name(State state);    // "off" | "on" | "blocked"

} // namespace mitemite::effects
