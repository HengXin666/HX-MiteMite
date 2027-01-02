#include "SelfTest.h"

#include "ActionRegistry.h"
#include "ImageDecoder.h"
#include "Interpolation.h"
#include "LiveSr.h"
#include "MediaTypes.h"
#include "MiteMiteApp.h"
#include "MpvCore.h"
#include "SuperRes.h"

#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QKeySequence>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QTimer>
#include <QUrl>

#include <mpv/client.h>
#include <update/release_feed.h>
#include <update/updater.h>

#include <cmath>
#include <memory>
#include <cstdio>

namespace mitemite {
namespace {

struct Check
{
    QString name;
    bool ok = false;
    QString detail;
};

Check checkQml()
{
    QQmlEngine engine;
    QQmlComponent main(&engine);
    main.loadFromModule("HxMiteMite.App", "Main", QQmlComponent::PreferSynchronous);
    if (main.isReady())
        return {QStringLiteral("qml"), true, QStringLiteral("HxMiteMite.App/Main compiled")};
    return {QStringLiteral("qml"), false, main.errorString().trimmed()};
}

// The keys and 设置 → 快捷键 as the compiled QML sees them: qmlcachegen's AOT once dropped the dependency of
// AppAction.sequences on the registry, which left every shortcut unbound and the settings page empty
Check checkActions()
{
    const QString name = QStringLiteral("actions");
    QQmlEngine engine;
    auto seqs = [](QObject *o) {
        QStringList out;
        for (const QVariant &v : o->property("sequences").toList())
            out << v.value<QKeySequence>().toString(QKeySequence::PortableText);
        return out;
    };
    auto load = [&engine](const char *type, QString &error) -> std::unique_ptr<QObject> {
        QQmlComponent c(&engine);
        c.loadFromModule("HxMiteMite.App", type, QQmlComponent::PreferSynchronous);
        std::unique_ptr<QObject> o(c.create());
        if (!o)
            error = QString::fromLatin1(type) + QStringLiteral(": ") + c.errorString().trimmed();
        return o;
    };

    // in the app's order: the settings page and the Shortcuts exist before the actions register, and the QML
    // reaches the singleton first, so only bindings that really follow Actions end up filled
    QString error;
    const std::unique_ptr<QObject> page = load("SettingsGroupKeys", error);
    const std::unique_ptr<QObject> actions = page ? load("PlayerActions", error) : nullptr;
    if (!actions)
        return {name, false, error};
    auto *reg = engine.singletonInstance<ActionRegistry *>("HxMiteMite.App", "Actions");
    QObject *play = reg ? reg->action(QStringLiteral("player.playPause")) : nullptr;
    if (!play)
        return {name, false, QStringLiteral("player.playPause not registered")};
    if (seqs(play) != QStringList{QStringLiteral("Space")})
        return {name, false, QStringLiteral("player.playPause is bound to [%1], not Space").arg(seqs(play).join(u','))};
    reg->setKeys(QStringLiteral("player.playPause"), {QStringLiteral("Ctrl+Alt+F12")}); // this run persists nothing
    const QStringList rebound = seqs(play);
    reg->reset(QStringLiteral("player.playPause"));
    if (rebound != QStringList{QStringLiteral("Ctrl+Alt+F12")})
        return {name, false, QStringLiteral("a rebound key did not reach the Shortcut: [%1]").arg(rebound.join(u','))};
    const int rows = page->property("rows").toList().size();
    if (rows != reg->list().size())
        return {name, false, QStringLiteral("设置 → 快捷键 lists %1 of %2 actions").arg(rows).arg(reg->list().size())};
    return {name, true, QStringLiteral("%1 actions, keys follow rebinding, 设置 → 快捷键 lists them all").arg(rows)};
}

// The effect bindings as the compiled QML runs them: EffectsPopup.value() and 设置 → 画质与补帧's value() read a
// revision counter only to depend on it, and AOT once dropped a bare `popup.rev;` read, so ticks and rows stopped
// following saved changes. A bump of rev must re-run a binding that calls value(); nothing is written to App's
// settings (value() only reads them; the App here exists only for this check, the self-test has none otherwise)
Check checkEffects()
{
    const QString name = QStringLiteral("effects");
    MiteMiteApp state{StartOptions{}};
    MiteMiteApp::setInstance(&state);
    struct Unset { ~Unset() { MiteMiteApp::setInstance(nullptr); } } unset;
    QQmlEngine engine;
    QQmlComponent c(&engine);
    c.setData(R"(import QtQuick
import HxMiteMite.App
Item {
    Item { id: anchor; property bool hovered: false }
    EffectsPopup {
        id: popup
        trigger: anchor
        kind: "anime"
        mpv: QtObject { property var effects: [] }
        osd: QtObject { function show(text, icon) {} }
    }
    SettingsGroupPicture { id: picture }
    property QtObject popupObject: popup
    property QtObject pictureObject: picture
    // Math.random(): the value changes on every run of the binding, so a re-run shows as a new number
    property real popupRuns: popup.value("level").length * 0 + Math.random()
    property real pictureRuns: picture.value("level").length * 0 + Math.random()
}
)",
              QUrl(QStringLiteral("file:///self-test/Effects.qml")));
    std::unique_ptr<QObject> root(c.create());
    if (!root)
        return {name, false, c.errorString().trimmed()};
    for (const char *which : {"popup", "picture"}) {
        const QByteArray object = QByteArray(which) + "Object", runs = QByteArray(which) + "Runs";
        auto *target = root->property(object.constData()).value<QObject *>();
        if (!target)
            return {name, false, QString::fromLatin1(which) + QStringLiteral(": not created")};
        const double before = root->property(runs.constData()).toDouble();
        target->setProperty("rev", target->property("rev").toInt() + 1);
        if (root->property(runs.constData()).toDouble() == before)
            return {name, false, QString::fromLatin1(which) + QStringLiteral(".value() does not follow rev: a saved change would not show")};
    }
    return {name, true, QStringLiteral("EffectsPopup and 设置 → 画质与补帧 follow saved changes")};
}

// 设置 builds its groups when first shown (#83): as Main hosts it, a page of an HxUi PageHost reached through the
// Pages registry: nothing made before it is asked for, all of its groups the moment it shows, so a caller that opens
// it and looks a group up at once (Main.showReleaseNotes, through pages.withPage) finds it
Check checkSettings()
{
    const QString name = QStringLiteral("settings");
    MiteMiteApp state{StartOptions{}};
    MiteMiteApp::setInstance(&state);
    struct Unset { ~Unset() { MiteMiteApp::setInstance(nullptr); } } unset;
    hxui::HxUpdater updater; // 设置 → 更新 reads them as main.cpp sets them; nothing is checked or fetched here
    hxui::HxReleaseNotes notes;
    QQmlEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("Updater"), &updater);
    engine.rootContext()->setContextProperty(QStringLiteral("ReleaseNotes"), &notes);
    engine.rootContext()->setContextProperty(QStringLiteral("MiteMiteBuild"), QVariantMap{});
    QQmlComponent c(&engine);
    c.setData(R"(import QtQuick
import HxUi
import HxMiteMite.App
Item {
    width: 900; height: 640
    Pages { id: pages }
    PageHost {
        id: host
        anchors.fill: parent
        asynchronous: false // as in shots: made in the call that switches
        pages: ({ settings: settingsPage })
    }
    Component {
        id: settingsPage
        SettingsPane { id: made; Component.onCompleted: pages.register("settings", made) }
    }
    function open(title) {
        pages.withPage("settings", p => p.show(title));
        host.current = "settings";
        const pane = pages.settings;
        const g = pane ? pane.groups.find(x => x.title === title) : null;
        return g && pane.shown === g ? pane.groups.length : -1;
    }
    property int hiddenGroups: pages.settings ? pages.settings.groups.length : 0
}
)",
              QUrl(QStringLiteral("file:///self-test/Settings.qml")));
    std::unique_ptr<QObject> root(c.create());
    if (!root)
        return {name, false, c.errorString().trimmed()};
    if (const int hidden = root->property("hiddenGroups").toInt(); hidden != 0)
        return {name, false, QStringLiteral("%1 groups built before the page is shown").arg(hidden)};
    QVariant shown;
    QMetaObject::invokeMethod(root.get(), "open", Q_RETURN_ARG(QVariant, shown), Q_ARG(QVariant, QStringLiteral("快捷键")));
    const int files = int(state.settingsGroupFiles().size());
    if (shown.toInt() <= 0 || shown.toInt() > files)
        return {name, false, QStringLiteral("opening 设置 on 快捷键 showed %1 of %2 groups").arg(shown.toInt()).arg(files)};
    return {name, true, QStringLiteral("设置 builds its %1 groups when shown").arg(shown.toInt())};
}

Check checkImage(const QString &path)
{
    const DecodeResult r = decoder::decodeFit(path, QSize(256, 256));
    const QString name = QStringLiteral("image ") + QFileInfo(path).fileName();
    if (r.image.isNull())
        return {name, false, r.error};
    const QString detail = QStringLiteral("%1x%2 from %3x%4 via %5")
                               .arg(r.image.width())
                               .arg(r.image.height())
                               .arg(r.sourceSize.width())
                               .arg(r.sourceSize.height())
                               .arg(r.viaVips ? QStringLiteral("libvips") : QStringLiteral("QImageReader"));
    return {name, r.viaVips, detail};
}

// Waits for the duration, which mpv reports once the demuxer and decoders opened the file
Check checkVideo(const QString &path)
{
    const QString name = QStringLiteral("video ") + QFileInfo(path).fileName();
    MpvOptions options;
    options.headless = true;
    MpvCore core(options);
    if (!core.isValid())
        return {name, false, QStringLiteral("mpv_create failed")};

    QEventLoop loop;
    QString failure;
    QObject::connect(&core, &MpvCore::durationChanged, &loop, [&] {
        if (core.duration() > 0)
            loop.quit();
    });
    QObject::connect(&core, &MpvCore::endFile, &loop, [&](const QString &reason) {
        failure = QStringLiteral("end-file: ") + reason;
        loop.quit();
    });
    QObject::connect(&core, &MpvCore::errorOccurred, &loop, [&](const QString &message) {
        failure = message;
        loop.quit();
    });
    QTimer::singleShot(15000, &loop, [&] {
        failure = QStringLiteral("no duration after 15 s");
        loop.quit();
    });
    core.load(path);
    if (core.duration() <= 0 && failure.isEmpty())
        loop.exec();
    if (core.duration() <= 0)
        return {name, false, failure};
    return {name, true,
            QStringLiteral("%1 s, %2 video / %3 audio tracks")
                .arg(core.duration(), 0, 'f', 1)
                .arg(core.videoTracks().size())
                .arg(core.audioTracks().size())};
}

// 补帧 end to end on one video: the bundled Python, VapourSynth, the RIFE plugin and its model through mpv's
// vapoursynth filter, passed when the filter's output runs at twice the source frame rate. The governor is not
// involved (tst_enhance covers it): CI renders RIFE on a CPU Vulkan driver, far below real time
Check checkInterpolation(const QString &path)
{
    const QString name = QStringLiteral("interpolation ") + QFileInfo(path).fileName();
    const auto bundle = interp::bundled();
    if (!bundle)
        return {name, true, QStringLiteral("skipped: this libmpv has no VapourSynth or RIFE is not bundled")};
    if (!interp::prepareRuntime())
        return {name, false, QStringLiteral("the bundled Python did not start")};
    MpvOptions options;
    options.headless = true;
    MpvCore core(options);
    mpv_handle *h = core.handle().get();
    const QByteArray vf = interp::filter(*bundle, interp::Model::Anime, 2, {});
    if (mpv_set_property_string(h, "vf", vf.constData()) < 0)
        return {name, false, QStringLiteral("mpv rejected vf=") + QString::fromUtf8(vf)};
    QEventLoop loop;
    QString failure;
    double source = 0, output = 0;
    QTimer poll;
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
        mpv_get_property(h, "container-fps", MPV_FORMAT_DOUBLE, &source);
        mpv_get_property(h, "estimated-vf-fps", MPV_FORMAT_DOUBLE, &output);
        if (source > 0 && output > 0 && std::abs(output / source - 2.0) < 0.1)
            loop.quit();
    });
    QObject::connect(&core, &MpvCore::endFile, &loop, [&](const QString &reason) {
        failure = QStringLiteral("end-file (%1) before the filter ran at 2x").arg(reason);
        loop.quit();
    });
    QTimer::singleShot(120000, &loop, [&] {
        failure = QStringLiteral("no 2x output after 120 s");
        loop.quit();
    });
    poll.start(200);
    core.load(path);
    loop.exec();
    char *active = mpv_get_property_string(h, "vf");
    const bool kept = active && QByteArray(active).contains("vapoursynth");
    mpv_free(active);
    if (!failure.isEmpty() || !kept)
        return {name, false, failure.isEmpty() ? QStringLiteral("mpv dropped the vapoursynth filter") : failure};
    return {name, true, QStringLiteral("%1 fps in, %2 fps out (RIFE 4.6)").arg(source, 0, 'f', 2).arg(output, 0, 'f', 2)};
}

// 真人高档 end to end on one video when its runtime is installed: the engine for the video's size (built now when
// missing), TensorRT loaded into this process, and mpv's vapoursynth filter turning out frames twice the size. The
// real-time gate is left out (tst_livesr covers it). Skipped without the runtime or an NVIDIA driver, as in CI
Check checkLiveSr(const QString &path)
{
    const QString name = QStringLiteral("live high ") + QFileInfo(path).fileName();
    const livesr::Paths paths = livesr::defaultPaths();
    if (!livesr::vapoursynthLinked() || !livesr::installed(paths.dataDir) || livesr::gpuName(paths.gpuInfo).isEmpty())
        return {name, true, QStringLiteral("skipped: no TensorRT runtime in ") + paths.dataDir + QStringLiteral(" or no NVIDIA driver")};
    if (!interp::prepareRuntime())
        return {name, false, QStringLiteral("the bundled Python did not start")};
    MpvOptions options;
    options.headless = true;
    MpvCore core(options);
    mpv_handle *h = core.handle().get();
    livesr::Tier tier(paths);
    QEventLoop loop;
    QString failure, note;
    QSize source;
    bool set = false;
    int64_t outW = 0;
    const auto tryPick = [&] {
        if (set || source.isEmpty())
            return;
        const livesr::Pick p = tier.pick(source, 1);
        note = p.note;
        if (p.vf.isEmpty()) {
            // the notes a later pick would not change
            for (const char *end : {"TensorRT 引擎构建失败", "TensorRT 加载失败", "高档启动失败"})
                if (note == QString::fromUtf8(end)) {
                    failure = note;
                    loop.quit();
                }
            return;
        }
        set = true;
        if (mpv_set_property_string(h, "vf", p.vf.constData()) < 0) {
            failure = QStringLiteral("mpv rejected vf=") + QString::fromUtf8(p.vf);
            loop.quit();
        }
    };
    QObject::connect(&tier, &livesr::Tier::changed, &loop, tryPick);
    QTimer poll;
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
        if (source.isEmpty()) {
            int64_t w = 0, hh = 0;
            mpv_get_property(h, "video-params/w", MPV_FORMAT_INT64, &w);
            mpv_get_property(h, "video-params/h", MPV_FORMAT_INT64, &hh);
            source = QSize(int(w), int(hh));
            tryPick();
        }
        if (!set)
            return;
        mpv_get_property(h, "video-out-params/w", MPV_FORMAT_INT64, &outW);
        if (outW == 2 * source.width())
            loop.quit();
        char *active = mpv_get_property_string(h, "vf");
        if (!active || !QByteArray(active).contains(livesr::kLabel)) {
            failure = QStringLiteral("mpv dropped the SPAN filter");
            loop.quit();
        }
        mpv_free(active);
    });
    QObject::connect(&core, &MpvCore::endFile, &loop, [&](const QString &reason) {
        failure = QStringLiteral("end-file (%1) before SPAN ran").arg(reason);
        loop.quit();
    });
    QTimer::singleShot(240000, &loop, [&] {
        failure = QStringLiteral("no 2x output after 240 s (%1)").arg(note);
        loop.quit();
    });
    poll.start(200);
    mpv_set_property_string(h, "loop-file", "inf");
    core.load(path);
    loop.exec();
    if (!failure.isEmpty())
        return {name, false, failure};
    if (!set || outW != 2 * source.width())
        return {name, false, note.isEmpty() ? QStringLiteral("no SPAN output") : note};
    return {name, true, QStringLiteral("%1x%2 to %3 wide through 2xLiveActionV1_SPAN").arg(source.width()).arg(source.height()).arg(outW)};
}

// RTX VSR end to end, when NVIDIA's runtime is in the cache (the player downloaded it): the video played untimed through
// the bundled filter to twice its size (MITEMITE_VSR_SIZE=WxH, MITEMITE_VSR_QUALITY for others), reported as wall-clock ms per frame of the
// whole chain (decode, the .vpy, VSR, back to mpv). Skipped where the runtime is not there, as on CI
Check checkSuperRes(const QString &path)
{
    const QString name = QStringLiteral("superres ") + QFileInfo(path).fileName();
    const auto bundle = vsr::bundled();
    const QString dir = vsr::cacheDir();
    if (!bundle)
        return {name, true, QStringLiteral("skipped: RTX VSR is not bundled")};
    if (!vsr::installed(dir))
        return {name, true, QStringLiteral("skipped: NVIDIA's runtime is not in ") + dir};
    if (!interp::prepareRuntime())
        return {name, false, QStringLiteral("the bundled Python did not start")};
    qputenv("NVVSR_LIBDIR", vsr::libDir(dir).toLocal8Bit());
    MpvOptions options;
    options.headless = true;
    MpvCore core(options);
    mpv_handle *h = core.handle().get();
    mpv_set_property_string(h, "untimed", "yes");
    mpv_set_property_string(h, "aid", "no");
    QEventLoop loop;
    QString failure;
    QSize out;
    QString quality;
    QObject::connect(&core, &MpvCore::fileLoaded, &loop, [&] {
        int64_t w = 0, hgt = 0;
        mpv_get_property(h, "width", MPV_FORMAT_INT64, &w);
        mpv_get_property(h, "height", MPV_FORMAT_INT64, &hgt);
        const QStringList wanted = qEnvironmentVariable("MITEMITE_VSR_SIZE").split(u'x');
        out = wanted.size() == 2 ? QSize(wanted[0].toInt(), wanted[1].toInt()) : QSize(int(w) * 2, int(hgt) * 2);
        quality = qEnvironmentVariable("MITEMITE_VSR_QUALITY", vsr::quality(QSize(int(w), int(hgt)), out, 24));
        const QByteArray vf = vsr::filter(*bundle, out, quality);
        if (mpv_set_property_string(h, "vf", vf.constData()) < 0) {
            failure = QStringLiteral("mpv rejected vf=") + QString::fromUtf8(vf);
            loop.quit();
        }
    });
    // frames and time from the tenth frame on, so the model load is not counted
    QElapsedTimer clock;
    qint64 first = -1, last = 0, firstMs = 0, lastMs = 0, outW = 0;
    QTimer poll;
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
        int64_t n = 0;
        if (mpv_get_property(h, "estimated-frame-number", MPV_FORMAT_INT64, &n) < 0 || n < 10)
            return;
        mpv_get_property(h, "video-out-params/w", MPV_FORMAT_INT64, &outW);
        if (first < 0) {
            first = n;
            firstMs = clock.elapsed();
        }
        last = n;
        lastMs = clock.elapsed();
    });
    QObject::connect(&core, &MpvCore::endFile, &loop, [&](const QString &) { loop.quit(); });
    QTimer::singleShot(300000, &loop, [&] {
        failure = QStringLiteral("not done after 300 s");
        loop.quit();
    });
    clock.start();
    poll.start(20);
    core.load(path);
    loop.exec();
    if (!failure.isEmpty())
        return {name, false, failure};
    if (outW != out.width() || last - first < 10)
        return {name, false, QStringLiteral("the VSR filter did not run (output width %1, want %2)").arg(outW).arg(out.width())};
    return {name, true,
            QStringLiteral("%1x%2 %3: %4 ms a frame over %5 frames, untimed")
                .arg(out.width())
                .arg(out.height())
                .arg(quality)
                .arg(double(lastMs - firstMs) / double(last - first), 0, 'f', 2)
                .arg(last - first)};
}

} // namespace

int runSelfTest(const QStringList &files)
{
    QList<Check> checks{{QStringLiteral("libvips"), true, decoder::backendInfo()}, checkQml(), checkActions(), checkEffects(),
                        checkSettings()};
    for (const QString &f : files) {
        const QString path = QFileInfo(f).absoluteFilePath();
        switch (kindOf(path)) {
        case MediaKind::Image:
            checks.append(checkImage(path));
            break;
        case MediaKind::Video:
            checks.append(checkVideo(path));
            checks.append(checkInterpolation(path));
            checks.append(checkLiveSr(path));
            checks.append(checkSuperRes(path));
            break;
        case MediaKind::Other:
            checks.append({QFileInfo(path).fileName(), false, QStringLiteral("neither image nor video")});
            break;
        }
    }
    int failed = 0;
    for (const Check &c : checks) {
        failed += c.ok ? 0 : 1;
        std::printf("[self-test] %s %s: %s\n", c.ok ? "ok  " : "FAIL", qPrintable(c.name), qPrintable(c.detail));
    }
    std::printf("[self-test] %s\n", failed ? "failed" : "passed");
    std::fflush(stdout);
    return failed ? 1 : 0;
}

} // namespace mitemite
