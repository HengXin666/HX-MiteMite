// Shot script for --screenshot-all: which view each shot shows, over the fixtures in App.shotDataDir. Pages through
// win.pages (Pages.qml); the PageHost makes them at once while shooting (asynchronous: false, no motion)
import QtQuick
import HxUi
import HxMiteMite.App

QtObject {
    id: shots
    required property var win
    readonly property string data: App.shotDataDir
    property Timer later: Timer { property var job; onTriggered: job() }
    // the banner's states without a real AppImage and network
    property QtObject fakeUpdate: QtObject {
        property string state: "available"
        property string latest: "0.1.0-r21"
        property string currentVersion: "0.1.0-r18"
        property string message: ""
        property real progress: 0.46
        function install() {}
        function restart() {}
    }

    function list() {
        const views = [
            { name: "viewer", wait: 1600 },
            { name: "viewer-info", wait: 1200 },
            { name: "grid", wait: 1800 },
            { name: "classify", wait: 1200 },
            { name: "player", wait: 7000 },
            { name: "player-clean", wait: 8000 },
            { name: "player-seek", wait: 8000, hoverAt: 5000 },
            { name: "player-osd", wait: 7000 },
            { name: "player-chapter", wait: 7000 },
            { name: "player-skip", wait: 7000 },
            { name: "player-skip-marks", wait: 7000 },
            { name: "player-episodes", wait: 7000 },
            { name: "player-speed", wait: 7000 },
            { name: "player-effects", wait: 9000 },
            { name: "settings-picture", wait: 1500 },
            { name: "settings-audio", wait: 1500 },
            { name: "player-upnext", wait: 8000 },
            { name: "recent", wait: 2200 },
            { name: "recent-hover", wait: 2400, hoverAt: 1600 },
            { name: "recent-select", wait: 2200 },
            { name: "recent-menu", wait: 2200 },
            { name: "recent-clear", wait: 1600 },
            { name: "recent-undo", wait: 2000 },
            { name: "anime", wait: 2200 },
            { name: "settings", wait: 1200 },
            { name: "settings-anime", wait: 1200 },
            { name: "update-banner", wait: 1600 },
            { name: "update-ready", wait: 1600 },
            { name: "settings-update", wait: 1500 },
            { name: "settings-update-compare", wait: 1500 },
            { name: "settings-privacy", wait: 1200 },
            { name: "settings-skip", wait: 1200 },
            { name: "player-compare", wait: 9000 },
            { name: "player-zoom-compare", wait: 14000 },
            { name: "player-subtitles", wait: 8000 },
            { name: "settings-subtitles", wait: 1200 },
            { name: "player-menu", wait: 7000 },
            { name: "player-palette", wait: 7000 },
            { name: "palette", wait: 1600 },
            { name: "settings-keys", wait: 1600 },
            { name: "refine", wait: 1800 },
            { name: "refine-missing", wait: 1200 }
        ];
        const out = [];
        ["dark", "light"].forEach((theme, t) => views.forEach((v, i) => {
            const o = { file: theme + "-" + String(t * views.length + i + 1).padStart(2, "0") + "-" + v.name, theme: theme,
                        view: v.name, wait: v.wait };
            if (v.hoverAt !== undefined)
                o.hoverAt = v.hoverAt;
            out.push(o);
        }));
        return out;
    }
    function after(ms, job) {
        later.stop();
        later.interval = ms;
        later.job = job;
        later.start();
    }
    function prepare(s) {
        Theme.mode = s.theme;
        win.clearToasts();
        if (win.pages.viewer)
            win.pages.viewer.infoShown = false;
        switch (s.view) {
        case "viewer":
        case "viewer-info":
            win.showImage(data + "/photos/03-晚霞.jpg");
            win.pages.withPage("viewer", v => v.infoShown = s.view === "viewer-info");
            break;
        case "grid":
            win.openFolder(data + "/photos");
            after(600, () => { const g = win.pages.grid.grid; g.select(1, 0); g.select(4, Qt.ControlModifier); g.select(6, Qt.ControlModifier); });
            break;
        case "classify":
            win.openFolder(data + "/mixed");
            after(400, () => win.classify.show(data + "/mixed"));
            break;
        case "player":
        case "player-clean":
        case "player-seek":
        case "player-osd":
        case "player-chapter":
        case "player-skip":
        case "player-skip-marks":
        case "player-episodes":
        case "player-speed":
        case "player-effects":
        case "player-upnext":
        case "player-compare":
        case "player-zoom-compare":
        case "player-subtitles":
        case "player-menu":
        case "player-palette":
            preparePlayer(s.view);
            break;
        case "recent":
        case "recent-hover":
        case "recent-select":
        case "recent-menu":
        case "recent-clear":
        case "recent-undo":
            seedRecent();
            win.shotHover = Qt.point(-1, -1);
            win.showRecent();
            after(900, () => actRecent(s.view));
            break;
        case "refine":
        case "refine-missing":
            win.showRefine();
            win.pages.withPage("refine", r => seedRefine(r, s.view === "refine"));
            break;
        case "anime":
            App.animeRoot = data + "/anime";
            win.showAnime();
            break;
        case "settings":
            win.openSettings("通用");
            break;
        case "settings-anime":
            win.openSettings("番剧");
            break;
        case "update-banner":
        case "update-ready":
            fakeUpdate.state = s.view === "update-ready" ? "ready" : "available";
            win.shotUpdater = fakeUpdate;
            win.openFolder(data + "/photos");
            break;
        case "settings-update":
        case "settings-update-compare":
            // as if r18 were installed, over the Releases r15 to r21 of shot-data.sh
            ReleaseNotes.releaseUrl = App.toUrl(data + "/releases.json");
            ReleaseNotes.currentVersion = Updater.currentVersion = "0.1.0-r18";
            win.showReleaseNotes(s.view === "settings-update" ? 0 : 1);
            break;
        case "settings-subtitles":
            App.subtitleScale = 1.2;
            App.subtitleOffset = 5;
            win.openSettings("字幕与音轨");
            break;
        case "settings-privacy":
            seedRecent();
            win.openSettings("隐私");
            break;
        case "settings-skip":
            win.openSettings("片头片尾");
            break;
        case "palette":
            win.openFolder(data + "/photos");
            after(500, () => { win.actionPalette.show("全"); });
            break;
        case "settings-keys":
            win.openSettings("快捷键");
            // a rebound key and a conflict waiting for an answer, in the shooter's scratch keys.ini
            after(300, () => {
                Actions.setKeys("player.screenshot", ["S", "Ctrl+Shift+S"]);
                const g = win.pages.settings.groups.find(x => x.title === "快捷键");
                if (g)
                    g.record("player.info", "M");
            });
            break;
        case "settings-picture":
        case "settings-audio":
            win.openSettings(s.view === "settings-audio" ? "音效" : "画质与补帧");
            break;
        }
    }
    // a few more videos in 最近播放 (the player shots left one), each at its own place
    // the toolbox over fixed jobs and backends, as hx-refine status / backends --json answer (no process runs)
    function seedRefine(r, withJobs) {
        r.demo = withJobs;
        r.board.program = withJobs ? r.board.program : "";
        r.jobs.clear();
        if (!withJobs)
            return;
        r.backends = [
            { name: "nvidia-vsr", label: "RTX VSR", tier: "fast", priority: 90, ready: true, reason: null, supports: ["height", "fps"] },
            { name: "reference", label: "参考 (lanczos)", tier: "fast", priority: 0, ready: true, reason: null, supports: ["height"] },
            { name: "seedvr2", label: "SeedVR2-3B", tier: "quality", priority: 50, ready: false, reason: "model seedvr2-3b not installed", supports: ["height"] },
            { name: "id46", label: "ID4.6 Restore", tier: "still", priority: 50, ready: false, reason: "set comfyui", supports: ["height"] }
        ];
        const v = [data + "/anime/日常の記録/日常の記録 第3話.mp4", data + "/mixed/猫咪.mp4", data + "/photos/15-短片.mp4",
                   data + "/anime/日常の記録/日常の記録 第2話.mp4", "/home/hx/Videos/bilibili/【4K修复】某番 OP 720p.mp4"];
        const j = (id, src, backend, h, fps, state, done, total, extra) => Object.assign({
            id: id, source: src, backend: backend, params: fps ? { height: h, fps: fps } : { height: h }, state: state,
            held: false, progress: state === "done" ? 1 : total ? done / total : 0, segments_done: done,
            segments_total: total, eta_s: null, message: null, final_path: null }, extra || {});
        r.merge([
            j(5, v[4], "seedvr2", "1440", 0, "failed", 3, 40, { message: "seedvr2: model seedvr2-3b not installed; run hx-refine install seedvr2-3b" }),
            j(4, v[3], "reference", "1080", 0, "queued", 0, 0, { held: true }),
            j(3, v[2], "nvidia-vsr", "1440", 60, "paused", 7, 18, { message: "player-playing" }),
            j(2, v[0], "nvidia-vsr", "1440", 60, "running", 23, 48, { eta_s: 372 }),
            j(1, v[1], "nvidia-vsr", "1080", 0, "done", 12, 12, { final_path: v[1] })
        ].reverse());
    }
    function seedRecent() {
        if (!win.player)
            return;
        const lib = win.player.library;
        const shows = [[data + "/anime/日常の記録/日常の記録 第3話.mp4", 0.4], [data + "/mixed/猫咪.mp4", 0.95],
                       [data + "/photos/15-短片.mp4", 0.2], [data + "/anime/日常の記録/日常の記録 第2話.mp4", 0.7]];
        shows.forEach(v => { if (App.fileInfo(v[0]).exists) lib.saveProgress(v[0], v[1] * 3, 3); });
    }
    function actRecent(view) {
        const r = win.pages.recent;
        const g = r.grid;
        if (view === "recent-hover") {
            g.positionViewAtBeginning();
            win.shotHover = g.mapToItem(null, g.leftMargin + g.cellWidth * 1.5, g.topMargin + g.cellHeight * 0.4);
        } else if (view === "recent-select") {
            r.selecting = true;
            g.setSelection([0, 2]);
        } else if (view === "recent-menu") {
            g.select(1, 0);
            g.contextRequested(1, g.leftMargin + g.cellWidth * 1.5, g.topMargin + g.cellHeight * 0.5);
        } else if (view === "recent-clear") {
            r.confirmClear.open();
        } else if (view === "recent-undo") {
            g.clearSelection();
            r.removeRows([1]); // the toast with 撤销
        }
    }
    // the 30 s episode paused on a frame with all three ASS styles (6.2 s), or near its end for the up-next chip
    function preparePlayer(view) {
        const show = data + "/anime/魔法少女テスト/";
        win.shotHover = Qt.point(-1, -1);
        win.playVideo(show + "[MiteMite] 魔法少女テスト - 01 [1080p].mkv");
        const p = win.player;
        p.shotHold = true;
        p.holdWhilePaused = true;
        p.osd.timeout = 20000;
        p.library.markFinished(show + "[MiteMite] 魔法少女テスト - 02 [1080p].mkv", true);
        const target = view === "player-upnext" ? 26.5 : 6.2;
        // on mpv's state, not fixed delays: loaded (and its resume seek done), then paused on the target frame
        let tries = 0;
        const settle = () => {
            if (++tries < 40 && p.mpv.duration <= 0) { after(150, settle); return; }
            p.mpv.pause();
            p.mpv.seek(target, false, true);
            p.osd.hide();
            p.overlay.wake();
            const landed = () => {
                if (++tries < 60 && Math.abs(p.mpv.position - target) > 0.1) { after(150, landed); return; }
                after(400, () => act(view));
            };
            after(300, landed);
        };
        after(800, settle);
    }
    function act(view) {
        const p = win.player;
        if (view !== "player-skip")
            p.skipChip.dismissedStart = p.skipChip.segment.start ?? -1; // the chip only in its own shot (paused in OP)
        if (view === "player-clean") {
            p.shotHold = false;
            p.holdWhilePaused = false;
            p.overlay.hide();
        } else if (view === "player-seek") {
            const sb = p.bar.seekBar;
            win.shotHover = sb.mapToItem(null, sb.width * 0.42, sb.height / 2);
        } else if (view === "player-osd") {
            p.setVolume(60);
        } else if (view === "player-chapter") {
            p.jumpChapter(1); // PgDn inside OP: on to 本篇
        } else if (view === "player-skip-marks") {
            p.bar.openPopup("settings");
        } else if (view === "player-episodes") {
            p.episodePopup.open();
        } else if (view === "player-speed") {
            p.bar.openPopup("speed");
        } else if (view === "player-effects") {
            App.setEffectFor(p.videoKind, "audioFx", "anime"); // the shooter's own settings file
            p.effectsPopup.open();
        } else if (view === "player-menu") {
            p.showMenu(p.width * 0.42, p.height * 0.18);
        } else if (view === "player-palette") {
            win.actionPalette.show("章");
        } else if (view === "player-compare" || view === "player-zoom-compare") {
            // unzoomed, a 1080p film in this window is not scaled up: the line shows why nothing differs. Zoomed
            // 4x on the lower left, Anime4K runs on the visible part and the halves differ
            if (view === "player-zoom-compare")
                p.applyView(App.videoZoomAt(p.view, 2, Qt.point(p.width * 0.25, p.height * 0.75), p.mpv.videoSize,
                                            Qt.size(p.width, p.height)));
            p.mpv.compareX = p.width * 0.5;
            p.mpv.compare = true;
        } else if (view === "player-subtitles") {
            // 字幕 rows of the settings popup with a tuned delay, size and position; the OSD shows the last step
            p.bar.openPopup("settings");
            p.tracks.adjustOffset(8);
            p.tracks.adjustScale(0.2);
            p.tracks.adjustDelay(-0.35);
        }
    }
    function finish(s) {
        win.shotUpdater = null;
        win.actionPalette.close();
        if (s.view === "settings-keys")
            Actions.resetAll();
        if (s.view.startsWith("settings"))
            win.closeSettings();
        if (s.view.endsWith("subtitles")) {
            App.subtitleScale = 1;
            App.subtitleOffset = 0;
        }
        if (s.view.startsWith("recent")) {
            win.pages.recent.selecting = false;
            win.pages.recent.closePopups();
        }
        if (s.view === "classify")
            win.classify.close();
        if (s.view.startsWith("player")) {
            win.player.closePopups();
            win.player.skipChip.dismissedStart = -1;
            win.player.mpv.compare = false;
            win.player.resetView();
            win.player.osd.hide();
            win.player.saveProgress();
            win.back();
        }
    }
}
