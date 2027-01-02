#include "MpvCore.h"

#include "ExternalTracks.h"
#include "MpvNode.h"
#include "OpenTrace.h"

#include <QFile>
#include <QFileInfo>
#include <QVariantMap>

#include <mpv/client.h>

#include <algorithm>
#include <iterator>
#include <clocale>
#include <cmath>
#include <vector>

namespace mitemite {
namespace {

enum Prop : quint64 {
    PPath = 1,
    PPause,
    PTimePos,
    PDuration,
    PVolume,
    PMute,
    PSpeed,
    PHwdec,
    PHwdecCurrent,
    PMediaTitle,
    PEof,
    PTrackList,
    PChapterList,
    PCacheState,
    PVideoOutParams,
    PAudioChannels,
    PContainerFps,
    PVf,
    PAf,
    PGlslShaders,
    PVideoParams,
    PTargetParams,
    PSubDelay
};

struct Observed
{
    Prop id;
    const char *name;
    mpv_format format;
};

constexpr Observed kObserved[] = {
    {PPath, "path", MPV_FORMAT_STRING},
    {PPause, "pause", MPV_FORMAT_FLAG},
    {PTimePos, "time-pos", MPV_FORMAT_DOUBLE},
    {PDuration, "duration", MPV_FORMAT_DOUBLE},
    {PVolume, "volume", MPV_FORMAT_DOUBLE},
    {PMute, "mute", MPV_FORMAT_FLAG},
    {PSpeed, "speed", MPV_FORMAT_DOUBLE},
    {PHwdec, "hwdec", MPV_FORMAT_STRING},
    {PHwdecCurrent, "hwdec-current", MPV_FORMAT_STRING},
    {PMediaTitle, "media-title", MPV_FORMAT_STRING},
    {PEof, "eof-reached", MPV_FORMAT_FLAG},
    {PTrackList, "track-list", MPV_FORMAT_NODE},
    {PChapterList, "chapter-list", MPV_FORMAT_NODE},
    {PCacheState, "demuxer-cache-state", MPV_FORMAT_NODE},
    // dwidth and dheight in one node: the two came as separate changes, so a size between files was half old
    {PVideoOutParams, "video-out-params", MPV_FORMAT_NODE},
    {PAudioChannels, "audio-params/channel-count", MPV_FORMAT_INT64},
    {PContainerFps, "container-fps", MPV_FORMAT_DOUBLE},
    // read back for the effect status: what mpv really runs, not what was last asked for
    {PVf, "vf", MPV_FORMAT_STRING},
    {PAf, "af", MPV_FORMAT_STRING},
    {PGlslShaders, "glsl-shaders", MPV_FORMAT_STRING},
    {PVideoParams, "video-params", MPV_FORMAT_NODE},
    {PTargetParams, "video-target-params", MPV_FORMAT_NODE},
    {PSubDelay, "sub-delay", MPV_FORMAT_DOUBLE},
};

void setOpt(mpv_handle *h, const char *name, const QString &value)
{
    if (mpv_set_option_string(h, name, value.toUtf8().constData()) < 0)
        qWarning("mpv: cannot set %s=%s", name, qPrintable(value));
}

QVariantMap trackEntry(const QVariantMap &t)
{
    const bool isExternal = t.value(QStringLiteral("external")).toBool();
    const QString tag = t.value(QStringLiteral("lang")).toString();
    QString title = t.value(QStringLiteral("title")).toString();
    QString code = external::trackLang(tag, title);
    // an external file shows by its file name (mpv may give it none, or only its format), its language tag in front
    if (isExternal) {
        const QString file = QFileInfo(t.value(QStringLiteral("external-filename")).toString()).fileName();
        const external::Lang guessed = external::guessLang(file);
        if (!guessed.code.isEmpty())
            code = guessed.code;
        if (!file.isEmpty())
            title = guessed.label.isEmpty() ? file : u'[' + guessed.label + QStringLiteral("] ") + file;
    }
    // eng / chi / jpn as 英语 / 中文 / 日语; an untitled track is named by its language
    QString lang = isExternal ? QString() : external::langName(code);
    if (title.contains(lang))
        lang.clear(); // 日语 [日语]
    if (title.isEmpty()) {
        title = lang;
        lang.clear();
    }
    QString label = title.isEmpty() ? QStringLiteral("#") + t.value(QStringLiteral("id")).toString() : title;
    if (!lang.isEmpty() && label != lang)
        label += QStringLiteral(" [") + lang + u']';
    return {{QStringLiteral("id"), t.value(QStringLiteral("id"))},
            {QStringLiteral("label"), label},
            {QStringLiteral("title"), title},
            {QStringLiteral("lang"), lang},
            {QStringLiteral("langCode"), code},
            {QStringLiteral("codec"), t.value(QStringLiteral("codec"))},
            {QStringLiteral("selected"), t.value(QStringLiteral("selected")).toBool()},
            {QStringLiteral("external"), isExternal},
            {QStringLiteral("default"), t.value(QStringLiteral("default")).toBool()},
            {QStringLiteral("forced"), t.value(QStringLiteral("forced")).toBool()},
            {QStringLiteral("dolbyVisionProfile"), t.value(QStringLiteral("dolby-vision-profile"), -1)}};
}

QString endReason(int reason)
{
    switch (reason) {
    case MPV_END_FILE_REASON_EOF: return QStringLiteral("eof");
    case MPV_END_FILE_REASON_STOP: return QStringLiteral("stop");
    case MPV_END_FILE_REASON_QUIT: return QStringLiteral("quit");
    case MPV_END_FILE_REASON_ERROR: return QStringLiteral("error");
    default: return QStringLiteral("redirect");
    }
}

} // namespace

MpvCore::MpvCore(const MpvOptions &options, QObject *parent) : QObject(parent)
{
    // libmpv refuses to start under a locale whose decimal point is not '.'
    std::setlocale(LC_NUMERIC, "C");
    initHandle(options);
    if (!m_headless && m_handle) {
        m_guard = std::make_unique<enhance::CrashGuard>();
        m_guardSettle.setSingleShot(true);
        m_guardSettle.setInterval(4000);
        connect(&m_guardSettle, &QTimer::timeout, this, [this] { m_guard->disarm(); });
    }
    connect(&m_interpTimer, &QTimer::timeout, this, &MpvCore::sampleInterpolation);
    connect(&m_liveSr, &livesr::Tier::changed, this, [this] {
        if (applyEnhance())
            emit enhanceChanged();
    });
    connect(&vsr::Runtime::instance(), &vsr::Runtime::changed, this, [this] {
        if (m_superRes && applyEnhance())
            emit enhanceChanged();
    });
    for (auto signal : {&MpvCore::pathChanged, &MpvCore::videoSizeChanged, &MpvCore::tracksChanged,
                        &MpvCore::hwdecChanged, &MpvCore::hwdecCurrentChanged, &MpvCore::enhanceChanged,
                        &MpvCore::audioFxChanged})
        connect(this, signal, this, &MpvCore::updateEffects);
    updateEffects();
    // what the player adds (补帧 rung, shaders, 音效) changes through these
    connect(this, &MpvCore::enhanceChanged, this, &MpvCore::updateBanner);
    connect(this, &MpvCore::audioFxChanged, this, &MpvCore::updateBanner);
    connect(this, &MpvCore::tracksChanged, this, &MpvCore::updateBanner);
    // the size and the split line move with the pointer; a new split rebuilds mpv's hook chain, so at most every 60 ms
    m_viewThrottle.setSingleShot(true);
    m_viewThrottle.setInterval(60);
    connect(&m_viewThrottle, &QTimer::timeout, this, [this] {
        if (!m_viewPending)
            return;
        m_viewPending = false;
        if (applyEnhance())
            emit enhanceChanged();
        m_viewThrottle.start();
    });
}

MpvCore::~MpvCore()
{
    if (m_guard)
        m_guard->disarm();
    if (m_handle)
        mpv_set_wakeup_callback(m_handle.get(), nullptr, nullptr);
}

void MpvCore::initHandle(const MpvOptions &o)
{
    mpv_handle *raw = mpv_create();
    if (!raw) {
        qWarning("mpv: mpv_create failed");
        return;
    }
    std::shared_ptr<mpv_handle> h(raw, [](mpv_handle *p) { mpv_terminate_destroy(p); });
    m_headless = o.headless;
    // Defaults before init, so the user's mpv.conf can override them
    setOpt(raw, "config", o.loadUserConfig && !o.headless ? QStringLiteral("yes") : QStringLiteral("no"));
    if (!o.configDir.isEmpty())
        setOpt(raw, "config-dir", o.configDir);
    setOpt(raw, "hwdec", o.hwdec);
    setOpt(raw, "sub-auto", QStringLiteral("fuzzy"));
    // without a default-flagged track or an slang match mpv would leave the only subtitle track off
    setOpt(raw, "subs-fallback", QStringLiteral("yes"));
    setOpt(raw, "keep-open", QStringLiteral("yes"));
    setOpt(raw, "idle", QStringLiteral("yes"));
    if (o.headless)
        setOpt(raw, "ao", QStringLiteral("null"));
    if (mpv_initialize(raw) < 0) {
        qWarning("mpv: mpv_initialize failed");
        return;
    }
    if (!o.headless) {
        QFile extra(o.extraConfig.isEmpty() ? mitemiteConfigDir() + QStringLiteral("/mpv.conf") : o.extraConfig);
        if (extra.open(QIODevice::ReadOnly | QIODevice::Text)) {
            for (const auto &[name, value] : parseMpvConf(QString::fromUtf8(extra.readAll())))
                if (mpv_set_property_string(raw, name.constData(), value.constData()) < 0)
                    qWarning("mpv: %s: cannot set %s=%s", qPrintable(extra.fileName()), name.constData(), value.constData());
        }
    }
    // Enforced after the config files: rendering goes through us, the picture keeps its aspect (letterboxed in
    // any window shape), ASS keeps its own styling, no mpv UI or keys. No watch_later: it resumed a watched file at
    // its end (keep-open) and carried speed and tracks past 不记录历史; the player resumes from ProgressStore
    for (const auto &[name, value] :
         {std::pair{"vo", o.headless ? "null" : "libmpv"}, std::pair{"keepaspect", "yes"}, std::pair{"sub-ass-override", "no"},
          std::pair{"input-default-bindings", "no"}, std::pair{"input-vo-keyboard", "no"}, std::pair{"osc", "no"},
          std::pair{"save-position-on-quit", "no"}, std::pair{"resume-playback", "no"}})
        mpv_set_property_string(raw, name, value);
    // Lifting subtitles above the player bar: sub-ass-override=scale lets libass take sub-pos (its line position,
    // which only moves bottom-aligned events up; signs, \pos and styling stay as authored) and sub-scale, so it
    // is used only while sub-scale is 1. At sub-pos=100 it renders the same pixels as "no".
    double subScale = 1.0;
    mpv_get_property(raw, "sub-scale", MPV_FORMAT_DOUBLE, &subScale);
    if (!o.headless && std::abs(subScale - 1.0) < 1e-6) {
        mpv_set_property_string(raw, "sub-ass-override", "scale");
        mpv_set_property_string(raw, "sub-pos", "100");
        m_subLift = true;
    }
    mpv_get_property(raw, "sub-delay", MPV_FORMAT_DOUBLE, &m_subDelayBase);
    m_subDelay = m_subDelayBase;
    m_externalTracks = o.externalTracks;
    mpv_request_log_messages(raw, "warn");
    m_handle = std::move(h);
    observeAll();
    mpv_set_wakeup_callback(raw, &MpvCore::onWakeup, this);
}

void MpvCore::observeAll()
{
    for (const Observed &o : kObserved)
        mpv_observe_property(m_handle.get(), o.id, o.name, o.format);
}

void MpvCore::onWakeup(void *ctx)
{
    // From an mpv thread: queue one drain at a time on the GUI thread
    auto *self = static_cast<MpvCore *>(ctx);
    if (!self->m_wakeupQueued.exchange(true))
        QMetaObject::invokeMethod(self, &MpvCore::drainEvents, Qt::QueuedConnection);
}

void MpvCore::drainEvents()
{
    m_wakeupQueued = false;
    if (!m_handle)
        return;
    while (true) {
        const mpv_event *ev = mpv_wait_event(m_handle.get(), 0);
        if (!ev || ev->event_id == MPV_EVENT_NONE)
            break;
        handleEvent(ev);
    }
}

void MpvCore::handleEvent(const mpv_event *ev)
{
    switch (ev->event_id) {
    case MPV_EVENT_PROPERTY_CHANGE: {
        const auto *p = static_cast<const mpv_event_property *>(ev->data);
        handleProperty(ev->reply_userdata, p->format == MPV_FORMAT_NONE ? nullptr : p->data);
        break;
    }
    case MPV_EVENT_SET_PROPERTY_REPLY: {
        const quint64 index = ev->reply_userdata - kEnhanceReply;
        if (ev->error < 0 && ev->reply_userdata >= kEnhanceReply && index < std::size(enhance::kManaged))
            qWarning("mpv: cannot set %s: %s", enhance::kManaged[index], mpv_error_string(ev->error));
        break;
    }
    case MPV_EVENT_GET_PROPERTY_REPLY: {
        const auto *p = static_cast<const mpv_event_property *>(ev->data);
        const quint64 field = ev->reply_userdata - kInterpReply;
        if (ev->reply_userdata < kInterpReply || field >= interp::Poll::kFields)
            break;
        std::optional<double> value;
        if (ev->error >= 0 && p->format == MPV_FORMAT_INT64)
            value = double(*static_cast<const int64_t *>(p->data));
        else if (ev->error >= 0 && p->format == MPV_FORMAT_FLAG)
            value = *static_cast<const int *>(p->data);
        else if (ev->error >= 0 && p->format == MPV_FORMAT_DOUBLE)
            value = *static_cast<const double *>(p->data);
        if (m_interpPoll.reply(int(field), value))
            finishInterpolationSample();
        break;
    }
    case MPV_EVENT_START_FILE:
        m_lastErrorLog.clear();
        if (!m_error.isEmpty()) {
            m_error = {};
            emit playbackErrorChanged();
        }
        break;
    case MPV_EVENT_FILE_LOADED: {
        trace::mark("file loaded");
        // the tracks as they are now, so fileLoaded handlers pick among this file's tracks, not the last one's
        NodeGuard tracks;
        if (mpv_get_property(m_handle.get(), "track-list", MPV_FORMAT_NODE, &tracks.node) >= 0)
            setTracks(nodeToVariant(&tracks.node).toList());
        emit fileLoaded();
        break;
    }
    case MPV_EVENT_END_FILE: {
        const auto *e = static_cast<const mpv_event_end_file *>(ev->data);
        if (e->reason == MPV_END_FILE_REASON_ERROR) {
            m_error = describePlaybackError(e->error, m_lastErrorLog);
            emit playbackErrorChanged();
            emit errorOccurred(m_error.detail);
        }
        emit endFile(endReason(e->reason));
        break;
    }
    case MPV_EVENT_LOG_MESSAGE: {
        const auto *m = static_cast<const mpv_event_log_message *>(ev->data);
        qWarning("mpv[%s] %s", m->prefix, QByteArray(m->text).trimmed().constData());
        if (m->log_level <= MPV_LOG_LEVEL_ERROR)
            m_lastErrorLog = QString::fromUtf8(QByteArray(m->text).trimmed());
        const QByteArray text(m->text);
        // RTX VSR failed (no memory, the runtime broke): mpv plays on without it, the GLSL chain takes over
        if (text.contains("Disabling filter ") && text.contains(QByteArray(vsr::kLabel).mid(1)) && !m_vsrFailed) {
            m_vsrFailed = true;
            applyEnhance();
            emit enhanceChanged();
            break;
        }
        const bool vsrText = text.contains("nvvsr") || text.contains("superres.vpy");
        // a vapoursynth filter could not start: SPAN, the newer one, goes first and the standard chain takes over
        if (m->log_level <= MPV_LOG_LEVEL_ERROR && qstrcmp(m->prefix, "vapoursynth") == 0 && m_spanOn &&
            !vsrText) {
            m_liveSr.failed(m_enhanceTarget.source);
            if (applyEnhance())
                emit enhanceChanged();
            break;
        }
        // the filter could not start (no Vulkan device, the script failed): no point retrying lower rungs
        if (m->log_level <= MPV_LOG_LEVEL_ERROR && qstrcmp(m->prefix, "vapoursynth") == 0 && !vsrText &&
            interpolationMultiplier() > 0) {
            m_interpRung = int(m_interpLadder.size());
            m_interpNote = QStringLiteral("补帧启动失败");
            applyEnhance();
            emit enhanceChanged();
            emit interpolationFellBack(QStringLiteral("补帧启动失败, 已关闭"));
        }
        break;
    }
    default: break;
    }
}

void MpvCore::handleProperty(quint64 id, const void *data)
{
    const auto str = [data] { return data ? QString::fromUtf8(*static_cast<char *const *>(data)) : QString(); };
    const auto flag = [data] { return data && *static_cast<const int *>(data) != 0; };
    const auto dbl = [data] { return data ? *static_cast<const double *>(data) : 0.0; };
    const auto node = [data] { return nodeToVariant(static_cast<const mpv_node *>(data)); };
    switch (Prop(id)) {
    case PPath:
        m_path = str();
        emit pathChanged();
        break;
    case PPause:
        m_paused = flag();
        emit pausedChanged();
        break;
    case PTimePos:
        m_position = dbl();
        emit positionChanged();
        break;
    case PDuration:
        m_duration = dbl();
        emit durationChanged();
        break;
    case PVolume:
        m_volume = dbl();
        emit volumeChanged();
        break;
    case PMute:
        m_muted = flag();
        emit mutedChanged();
        break;
    case PSpeed:
        m_speed = data ? dbl() : 1.0;
        emit speedChanged();
        break;
    case PHwdec:
        m_hwdec = str();
        emit hwdecChanged();
        break;
    case PHwdecCurrent:
        m_hwdecCurrent = str();
        emit hwdecCurrentChanged();
        break;
    case PMediaTitle:
        m_mediaTitle = str();
        emit mediaTitleChanged();
        break;
    case PEof:
        m_eof = flag();
        emit eofReachedChanged();
        break;
    case PTrackList: setTracks(node().toList()); break;
    case PSubDelay:
        m_subDelay = std::round(dbl() * 1000.0) / 1000.0; // mpv keeps it as a float: -0.3 reads -0.30000001
        emit subtitleDelayChanged();
        break;
    case PChapterList:
        m_chapters = node().toList();
        emit chaptersChanged();
        break;
    case PAudioChannels: {
        const int n = data ? int(*static_cast<const qint64 *>(data)) : 0;
        if (n > 0 && n != m_audioChannels) { // between files it goes to 0: keep the last count, no flicker
            m_audioChannels = n;
            updateBanner();
            if (updateAudioFxInfo())
                emit audioFxChanged();
        }
        break;
    }
    case PVideoOutParams: {
        const QVariantMap m = node().toMap();
        const QSize s(m.value(QStringLiteral("dw")).toInt(), m.value(QStringLiteral("dh")).toInt());
        if (s != m_videoSize) {
            if (!s.isEmpty())
                trace::mark("video size");
            m_videoSize = s;
            emit videoSizeChanged();
            if (!s.isEmpty() && s != m_enhanceTarget.source) {
                // between files the shaders stay, no recompile for a same-size next file; a new size gets 补帧's
                // full ladder again
                m_enhanceTarget.source = s;
                resetInterpolation();
            }
            if (!s.isEmpty() && applyEnhance())
                emit enhanceChanged();
        }
        break;
    }
    case PContainerFps:
        m_signal.fps = data ? dbl() : 0.0;
        updateBanner();
        if (data && dbl() > 0 && std::abs(dbl() - m_enhanceTarget.sourceFps) > 0.01) {
            m_enhanceTarget.sourceFps = dbl();
            // the ladder depends on the frame rate: Display's top rung, and what the GPU keeps up with
            if (m_interp != interp::Mode::Off && applyEnhance())
                emit enhanceChanged();
        }
        break;
    case PVf:
        m_readback.vf = str().toUtf8();
        updateEffects();
        break;
    case PAf:
        m_readback.af = str().toUtf8();
        updateEffects();
        break;
    case PGlslShaders:
        m_readback.glslShaders = str().toUtf8();
        updateEffects();
        break;
    case PVideoParams: {
        const QVariantMap m = node().toMap();
        m_signal.size = QSize(m.value(QStringLiteral("w")).toInt(), m.value(QStringLiteral("h")).toInt());
        m_signal.gamma = m.value(QStringLiteral("gamma")).toString();
        m_signal.primaries = m.value(QStringLiteral("primaries")).toString();
        m_rotate = m.value(QStringLiteral("rotate")).toInt();
        updateBanner();
        viewMoved();
        break;
    }
    case PTargetParams:
        m_signal.targetGamma = node().toMap().value(QStringLiteral("gamma")).toString();
        updateBanner();
        break;
    case PCacheState:
        m_buffered = node().toMap().value(QStringLiteral("seekable-ranges")).toList();
        emit bufferedRangesChanged();
        break;
    }
}

void MpvCore::setTracks(const QVariantList &list)
{
    m_audioTracks.clear();
    m_subtitleTracks.clear();
    m_videoTracks.clear();
    for (const QVariant &v : list) {
        const QVariantMap t = v.toMap();
        const QString type = t.value(QStringLiteral("type")).toString();
        QVariantList *target = type == u"audio"   ? &m_audioTracks
                               : type == u"sub"   ? &m_subtitleTracks
                               : type == u"video" ? &m_videoTracks
                                                  : nullptr;
        if (target)
            target->append(trackEntry(t));
    }
    emit tracksChanged();
}

void MpvCore::command(const QStringList &args)
{
    if (!m_handle || args.isEmpty())
        return;
    QList<QByteArray> utf8;
    utf8.reserve(args.size());
    std::vector<const char *> argv;
    for (const QString &a : args)
        argv.push_back(utf8.emplace_back(a.toUtf8()).constData());
    argv.push_back(nullptr);
    mpv_command_async(m_handle.get(), 0, argv.data());
}

void MpvCore::setPropertyString(const QString &name, const QString &value)
{
    if (!m_handle)
        return;
    const QByteArray v = value.toUtf8();
    const char *s = v.constData();
    mpv_set_property_async(m_handle.get(), 0, name.toUtf8().constData(), MPV_FORMAT_STRING, &s);
}

void MpvCore::load(const QString &path)
{
    // a delay tuned for the last file is not this one's; 按番剧记住 puts the series' back once it loads
    if (m_handle)
        mpv_set_property(m_handle.get(), "sub-delay", MPV_FORMAT_DOUBLE, &m_subDelayBase);
    if (m_externalTracks)
        setExternalFiles(path);
    trace::mark("loadfile");
    command({QStringLiteral("loadfile"), path, QStringLiteral("replace")});
}

void MpvCore::setExternalFiles(const QString &path)
{
    if (!m_handle)
        return;
    QList<QByteArray> subs;
    QList<QByteArray> audio;
    if (QFileInfo(path).isFile())
        for (const external::Track &t : external::scan(path))
            (t.kind == external::Kind::Subtitle ? subs : audio).append(t.path.toUtf8());
    // sub-files / audio-files are read by the next loadfile; set every time so the last file's do not carry over
    for (const auto &[name, files] : {std::pair{"sub-files", &subs}, std::pair{"audio-files", &audio}}) {
        std::vector<mpv_node> items(files->size());
        for (qsizetype i = 0; i < files->size(); ++i) {
            items[i].format = MPV_FORMAT_STRING;
            items[i].u.string = const_cast<char *>((*files)[i].constData());
        }
        mpv_node_list list{int(items.size()), items.data(), nullptr};
        mpv_node node;
        node.format = MPV_FORMAT_NODE_ARRAY;
        node.u.list = &list;
        if (mpv_set_property(m_handle.get(), name, MPV_FORMAT_NODE, &node) < 0)
            qWarning("mpv: cannot set %s", name);
    }
}

void MpvCore::stop()
{
    command({QStringLiteral("stop")});
}

void MpvCore::setSubtitleLift(double fraction)
{
    if (!m_subLift)
        return;
    m_liftFraction = std::clamp(fraction, 0.0, 0.5);
    writeSubtitlePos();
}

void MpvCore::setSubtitleOffset(double percent)
{
    m_subOffset = percent;
    writeSubtitlePos();
}

void MpvCore::writeSubtitlePos()
{
    // libass line position in percent of the video height, 100 = as authored, up to 150 below
    const int pos = int(std::lround(std::clamp(100.0 - m_subOffset - m_liftFraction * 100.0, 0.0, 150.0)));
    if (pos == m_subPos)
        return;
    m_subPos = pos;
    setPropertyString(QStringLiteral("sub-pos"), QString::number(pos));
}

void MpvCore::setSubtitleDelay(double seconds)
{
    setPropertyString(QStringLiteral("sub-delay"), QString::number(seconds, 'f', 3));
}

void MpvCore::setSubtitleScale(double scale)
{
    setPropertyString(QStringLiteral("sub-scale"), QString::number(std::clamp(scale, 0.1, 10.0), 'f', 3));
}

void MpvCore::setPaused(bool on)
{
    setPropertyString(QStringLiteral("pause"), on ? QStringLiteral("yes") : QStringLiteral("no"));
}

void MpvCore::seek(double seconds, bool relative, bool exact)
{
    const QString mode = QString(relative ? QStringLiteral("relative") : QStringLiteral("absolute")) +
                         (exact ? QStringLiteral("+exact") : QStringLiteral("+keyframes"));
    command({QStringLiteral("seek"), QString::number(seconds, 'f', 3), mode});
}

void MpvCore::setVolume(double v)
{
    setPropertyString(QStringLiteral("volume"), QString::number(std::clamp(v, 0.0, 150.0), 'f', 1));
}

void MpvCore::setMuted(bool on)
{
    setPropertyString(QStringLiteral("mute"), on ? QStringLiteral("yes") : QStringLiteral("no"));
}

void MpvCore::setSpeed(double s)
{
    setPropertyString(QStringLiteral("speed"), QString::number(std::clamp(s, 0.01, 100.0), 'f', 3));
}

void MpvCore::setHwdec(const QString &mode)
{
    setPropertyString(QStringLiteral("hwdec"), mode);
}

void MpvCore::stepFrame(bool backwards)
{
    command({backwards ? QStringLiteral("frame-back-step") : QStringLiteral("frame-step")});
}

void MpvCore::selectTrack(const QString &type, int id)
{
    const QString prop = type == u"audio"   ? QStringLiteral("aid")
                         : type == u"video" ? QStringLiteral("vid")
                                            : QStringLiteral("sid");
    setPropertyString(prop, id < 0 ? QStringLiteral("no") : QString::number(id));
}

void MpvCore::addSubtitle(const QString &file, bool select)
{
    command({QStringLiteral("sub-add"), file, select ? QStringLiteral("select") : QStringLiteral("auto")});
}

void MpvCore::addAudio(const QString &file, bool select)
{
    command({QStringLiteral("audio-add"), file, select ? QStringLiteral("select") : QStringLiteral("auto")});
}

QImage MpvCore::screenshot(bool withSubtitles)
{
    if (!m_handle)
        return {};
    const char *args[] = {"screenshot-raw", withSubtitles ? "subtitles" : "video", nullptr};
    NodeGuard result;
    if (mpv_command_ret(m_handle.get(), args, &result.node) < 0)
        return {};
    return screenshotNodeToImage(&result.node);
}

} // namespace mitemite
