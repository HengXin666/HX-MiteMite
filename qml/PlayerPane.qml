// Video player, Bilibili-style: the picture fills the window edge to edge; a bottom PlayerBar and a small top
// title row fade in together over soft gradients on mouse move or a key, and out after 2 s idle with the cursor.
// While they show, bottom subtitles are lifted above the bar (libass line position, ASS styling untouched).
// Ctrl+wheel zooms the picture at the cursor (mpv video-zoom / video-pan), a drag pans it while zoomed, and a
// double click or Ctrl+0 puts it back, as in PotPlayer and mpv.net; zoomed in, the anime enhancement runs on the
// visible part only. 对比 (C) splits the picture into original and enhanced at a line the user drags; X held
// shows the original. The bar's effect status shows whether 补帧,
// 画质增强, 硬解 and 音效 really run (mpv read back) and opens their quick switches; the choices are the settings
// page's, remembered per kind of video (anime folders vs everything else), and follow it live. Right click opens
// PlayerMenu; the keys are registered actions (PlayerActions.qml in Main, docs/actions.md).
// Chapters cut the seek bar into segments (HX-UI-Qt SeekBar, title on hover); PgUp / PgDn, a middle click and
// Shift+middle click jump to the previous / next chapter. In an intro or outro (OP / ED chapters, or the show's
// marks from the settings popup) SkipSegmentChip offers 跳过片头 / 跳过片尾, or skips by itself (设置 → 片头片尾).
// 长按倍速: holding → or a long press on the picture plays at the settings' hold speed, ↑↓ change gear meanwhile, and
// letting go restores the speed; a short → still seeks 5 s (on release).
// A-B 循环: L sets A, then B (mpv ab-loop-a/b), then clears; Shift+L clears. The span shows on the seek bar.
// 书签: B adds one at the current position, Ctrl+B adds one and opens its note, Shift+B or 书签 in the bar lists them
// (kept per file in bookmarks.json); each shows as a dot on the seek bar.
// Subtitle tuning, external subtitle / audio files and 按番剧记住 live in PlayerTracks.
import QtQuick
import QtQuick.Dialogs
import QtQuick.Window
import QtCore
import HxUi
import HxMiteMite.Core
import HxMiteMite.App

FocusScope {
    id: pane
    required property var host
    property string path
    property bool active: visible
    property alias mpv: mpv
    property alias overlay: overlay
    property alias bar: bar
    property alias osd: osd
    property alias upNext: upNext
    property alias skipChip: skipChip
    property alias episodePopup: episodePopup
    property alias effectsPopup: effectsPopup
    property alias library: library
    property alias speedHold: speedHold
    property alias abLoop: abLoop
    property alias bookmarks: bookmarks
    property alias bookmarkPopup: bookmarkPopup
    property alias tracks: playerTracks
    property bool holdWhilePaused: true // controls stay while paused; the clean-picture shot turns it off
    property bool shotHold: App.shooting
    readonly property bool autoNext: App.autoNext // 播放完毕, remembered
    property bool upNextDismissed: false
    // until the file is in: what the user asked for meanwhile (Space while loading), applied once it loads
    property bool loading: false
    property bool wantPlay: true
    // the file did not play: where 下一个 goes (it left the episode list, so read before it did)
    property string errorNext
    readonly property var episodes: library.episodes
    readonly property int episodeIndex: {
        for (let i = 0; i < episodes.length; ++i)
            if (episodes[i].path === path)
                return i;
        return -1;
    }
    readonly property var episode: episodeIndex >= 0 ? episodes[episodeIndex] : null
    readonly property var prevEpisode: episodeIndex > 0 ? episodes[episodeIndex - 1] : null
    readonly property var nextEpisode: episodeIndex >= 0 && episodeIndex + 1 < episodes.length ? episodes[episodeIndex + 1] : null
    readonly property string fileName: path.split("/").pop()
    readonly property string titleText: episode ? App.dirOf(path).split("/").pop() + "  ·  " + episodeLabel(episode)
                                                : fileName
    // a container title (mkv "title") that is more than the file name
    readonly property string episodeTitle: {
        const t = mpv.mediaTitle || "";
        return t && t !== fileName && t !== fileName.replace(/\.[^.]+$/, "") ? t : "";
    }
    signal backRequested()
    signal fullscreenRequested()
    // the first decoded size of each file, for the window to fit it
    signal videoSizeKnown(size dims)

    // ---- zoom and pan of the picture ----
    property var view: ({ zoom: 0, panX: 0, panY: 0 })
    readonly property bool zoomed: view.zoom > 0
    property string sizedPath
    function applyView(v) {
        view = v;
        mpv.setView(v.zoom, v.panX, v.panY);
    }
    function zoomBy(delta, px, py) {
        const v = App.videoZoomAt(view, delta, Qt.point(px, py), mpv.videoSize, Qt.size(width, height));
        applyView(v);
        osd.show("缩放 " + Math.round(Math.pow(2, v.zoom) * 100) + "%", v.zoom > 0 ? "zoom-in" : "zoom-out");
    }
    function resetView() {
        if (!zoomed)
            return;
        applyView({ zoom: 0, panX: 0, panY: 0 });
        osd.show("缩放 100%", "maximize");
    }

    function episodeLabel(e) { return e.special ? "SP" : e.episode >= 0 ? "第 " + e.episode + " 話" : e.name; }
    // at the end the position is the last frame's, a little short of the duration; the end counts as the duration
    function saveProgress() {
        if (path && mpv.duration > 0)
            library.saveProgress(path, mpv.eofReached ? mpv.duration : mpv.position, mpv.duration, App.recordHistory);
    }
    function openEpisode(delta) {
        const i = episodeIndex + delta;
        if (episodeIndex < 0 || i < 0 || i >= episodes.length) {
            osd.show(delta > 0 ? "已经是最后一集" : "已经是第一集", "");
            return;
        }
        playEpisode(i);
    }
    function playEpisode(i) {
        if (i === episodeIndex || i < 0 || i >= episodes.length)
            return;
        saveProgress();
        path = episodes[i].path;
    }
    function leave() {
        saveProgress();
        mpv.pause();
        backRequested();
    }
    // External subtitle / audio files into the playing video, for drops outside the player (the main window):
    // true when loaded, false for a file of another kind (open it as a video instead)
    function loadExternalSubtitle(file) { return playerTracks.loadFile(file, "sub"); }
    function loadExternalAudio(file) { return playerTracks.loadFile(file, "audio"); }
    function loadExternalTrack(file) { return playerTracks.loadFile(file); }
    function trackName(t) { return t ? (t.title || t.lang || "#" + t.id) : "关闭"; }
    function cycleTrack(kind, dir) {
        const list = kind === "sub" ? mpv.subtitleTracks : mpv.audioTracks;
        if (!list.length)
            return;
        const ids = kind === "sub" ? [-1].concat(list.map(t => t.id)) : list.map(t => t.id);
        let cur = ids.indexOf(-1);
        list.forEach(t => { if (t.selected) cur = ids.indexOf(t.id); });
        const next = ids[(cur + dir + ids.length) % ids.length];
        mpv.selectTrack(kind, next);
        osd.show((kind === "sub" ? "字幕  " : "音轨  ") + trackName(list.find(x => x.id === next)), kind === "sub" ? "captions" : "audio-lines");
    }
    function setVolume(v) {
        v = Math.max(0, Math.min(130, Math.round(v)));
        mpv.volume = v;
        mpv.muted = false;
        osd.show("音量 " + v + "%", v === 0 ? "volume-x" : v < 50 ? "volume-1" : "volume-2");
    }
    function setSpeed(s) {
        s = Math.max(0.25, Math.min(4, Math.round(s * 100) / 100));
        mpv.speed = s;
        osd.show(bar.speedText(s), "");
    }
    function seekBy(s) {
        mpv.seek(s, true, false);
        osd.show((s > 0 ? "+" : "") + s + " 秒", "");
    }
    function togglePlay() {
        if (loading) {
            wantPlay = !wantPlay;
            osd.pulse(wantPlay ? "play-fill" : "pause-fill");
            mpv.paused = !wantPlay;
            return;
        }
        osd.pulse(mpv.paused ? "play-fill" : "pause-fill");
        mpv.togglePause();
    }
    function screenshot() {
        const file = App.newScreenshotPath(fileName);
        mpv.command(["screenshot-to-file", file, "subtitles"]);
        const dir = App.dirOf(file);
        const home = StandardPaths.writableLocation(StandardPaths.HomeLocation).toString().replace(/^file:\/\//, "");
        const shown = home && dir.startsWith(home + "/") ? "~" + dir.slice(home.length) : dir;
        host.toast("已截图 " + file.split("/").pop() + "\n保存在 " + shown, "success", 6000, "打开文件夹",
                   () => Qt.openUrlExternally(App.toUrl(dir)));
    }
    // the file playing now was opened again (file manager, a second launch): on from where it is, or from the start
    function reopened() {
        if (App.reopenFromStart && mpv.duration > 0) {
            mpv.seek(0, false, true);
            osd.show("从头播放", "");
        } else if (mpv.duration > 0) {
            osd.show("继续播放  " + clock(mpv.position), "");
        }
        if (loading) wantPlay = true; else mpv.play();
        overlay.wake();
    }
    function clock(s) { return bar.clock(s, mpv.duration); }
    function jumpChapter(dir) {
        const t = ChapterNav.target(mpv.chapters, mpv.position, dir);
        if (t.index < 0) {
            osd.show(t.count === 0 ? "没有章节" : dir > 0 ? "已经是最后一章" : "已经是第一章", "list-ordered");
            return;
        }
        mpv.seek(t.time, false, true);
        osd.show("第 " + (t.index + 1) + "/" + t.count + " 章" + (t.title ? "  ·  " + t.title : ""), dir > 0 ? "skip-forward" : "skip-back");
    }

    // ---- 补帧, 画质增强, 音效: App's per-kind settings, applied when the kind changes or a setting is saved ----
    readonly property string videoKind: path ? App.videoKind(path) : ""
    function applyEffect(setting) {
        // the refined track already is the high quality picture: no real-time shaders on top of it
        const v = setting === "enhance" && refinedOn ? "off" : App.effectFor(videoKind, setting);
        mpv[setting === "level" ? "enhanceLevel" : setting] = v;
    }
    onVideoKindChanged: if (videoKind) ["enhance", "level", "interpolation", "audioFx"].forEach(applyEffect)
    Connections {
        target: App
        function onEffectChanged(kind, setting) { if (kind === pane.videoKind) pane.applyEffect(setting); }
    }
    Connections {
        target: mpv
        function onInterpolationFellBack(message) { osd.show(message, "sparkles"); }
    }

    // ---- 离线精修 (hx-refine): the refined video as a second video track, real-time shaders off while it plays ----
    RefineTrack { id: refineTrack; pane: pane; mpv: mpv }
    property alias refine: refineTrack
    readonly property bool refinedOn: refineTrack.active
    onRefinedOnChanged: applyEffect("enhance")

    // ---- 对比: original vs enhanced at a draggable line; the settings page picks whether it starts on ----
    readonly property var enhanceStatus: mpv.effects.find(e => e.key === "enhance") || ({ state: "off", text: "" })
    function toggleCompare() {
        mpv.compare = !mpv.compare;
        osd.show(mpv.compare ? "对比  拖动竖线, 按住 X 看原画" : "对比 关", "eye");
    }
    Component.onCompleted: mpv.compare = App.compareDefault
    Keys.onPressed: e => {
        if (e.key === Qt.Key_X && !(e.modifiers & (Qt.ControlModifier | Qt.AltModifier))) {
            if (!e.isAutoRepeat) mpv.showOriginal = true;
            e.accepted = true;
        }
    }
    Keys.onReleased: e => {
        if (speedHold.holding && !e.isAutoRepeat && pane.isSeekForwardKey(e)) {
            speedHold.release();
            e.accepted = true;
        }
        if (e.key === Qt.Key_X && !e.isAutoRepeat) {
            mpv.showOriginal = false;
            e.accepted = true;
        }
    }

    readonly property bool popupOpen: bar.popupOpen || episodePopup.opened || effectsPopup.opened || bookmarkPopup.opened || menu.opened || info.opened
    function closePopups() { bar.closePopups(); episodePopup.close(); effectsPopup.close(); bookmarkPopup.close(); menu.close(); info.close(); }
    // the keys, the context menu and the palette: PlayerActions.qml
    readonly property bool dialogOpen: subDialog.visible || playerTracks.dialogOpen || typing // typing: the bookmark note field has the keys
    function loadSubtitle() { subDialog.open(); }
    function showMenu(x, y) { closePopups(); menu.show(x === undefined ? width / 2 : x, y === undefined ? height / 2 : y); }
    function showInfo() { closePopups(); info.open(); }

    SpeedHold {
        id: speedHold
        defaultSpeed: App.holdSpeed
        onSpeedRequested: s => mpv.speed = s
        onTapped: pane.seekBy(5)
    }
    // the release of → only reaches the pane while it has the keys: the window losing focus, a popup opening or focus
    // moving elsewhere while held would leave the hold speed on, so each of those restores the speed from before
    // the release of whatever key player.seekForward is bound to (→ unless rebound); a modifier let go first still counts
    function isSeekForwardKey(e) {
        const bare = Actions.sequenceFor(e.key, 0);
        return Actions.keys("player.seekForward").some(k => k === bare || k.endsWith("+" + bare));
    }
    readonly property bool keysHere: active && activeFocus && Window.active && !popupOpen
    onKeysHereChanged: if (!keysHere && !pointer.pressed) speedHold.cancel() // a long press on the picture ends on its own release
    onActiveChanged: if (!active) speedHold.cancel()

    AbLoop {
        id: abLoop
        // mpv loops A to the end of the file while B is unset, so both go over only once the loop is whole
        onChanged: {
            mpv.setOption("ab-loop-a", looping ? String(a) : "no");
            mpv.setOption("ab-loop-b", looping ? String(b) : "no");
        }
    }
    function cycleLoop() {
        const step = abLoop.cycle(mpv.position);
        if (step === AbLoop.SetA) osd.show("A 点 " + clock(abLoop.a) + "  再按 L 设 B 点", "repeat");
        else if (step === AbLoop.SetB) osd.show("A-B 循环 " + clock(abLoop.a) + " – " + clock(abLoop.b), "repeat");
        else if (step === AbLoop.TooShort) osd.show("B 点离 A 点太近", "repeat");
        else osd.show("A-B 循环 关", "repeat");
    }
    Bookmarks { id: bookmarks; path: pane.path }
    // withNote: open the list on the new bookmark's note (Ctrl+B); one already there (within 1 s) opens that one
    function addBookmark(withNote) {
        if (!path || mpv.duration <= 0)
            return;
        const t = mpv.position;
        if (bookmarks.readOnly) {
            osd.show("书签文件来自更新的版本, 只读", "bookmark");
            return;
        }
        const added = bookmarks.add(t, "");
        const near = bookmarks.list.find(b => Math.abs(b.time - t) < 1);
        if (withNote && near) bookmarkPopup.edit(near.time);
        else osd.show(added ? "已加书签 " + clock(t) : "这里已有书签 " + clock(near ? near.time : t), "bookmark");
    }
    function clearLoop() {
        if (!abLoop.hasA)
            return;
        abLoop.clear();
        osd.show("A-B 循环 关", "repeat");
    }

    onPathChanged: {
        speedHold.cancel();
        // before the file loads, so a speed remembered per show (set once it has loaded) still wins
        if (!App.keepSpeed)
            mpv.speed = 1;
        abLoop.clear();
        refineTrack.reset();
        upNextDismissed = false;
        loading = path !== "";
        wantPlay = true;
        errorNext = "";
        if (zoomed)
            applyView({ zoom: 0, panX: 0, panY: 0 });
        if (!path) mpv.stop();
    }

    Rectangle { anchors.fill: parent; color: "black" } // letterbox; video pixels are never themed
    MpvItem {
        id: mpv
        anchors.fill: parent
        path: pane.path
        hwdec: App.hwdec
        superRes: App.rtxVsr
        onFileLoaded: {
            const resume = library.resumePosition(pane.path);
            if (resume > 5 && Math.abs(position - resume) > 2)
                seek(resume, false, true);
            if (resume > 5 || position > 5)
                osd.show("从 " + pane.clock(Math.max(resume, position)) + " 继续播放", "");
            if (pane.wantPlay) play(); else pause();
            pane.loading = false;
        }
        // keep-open pauses on the last frame: the end is eof-reached, never end-file (eof)
        onEofReachedChanged: if (eofReached) pane.saveProgress()
        onEndFile: reason => { if (reason === "error") pane.loading = false; }
        onVideoSizeChanged: {
            if (videoSize.width > 0 && videoSize.height > 0 && pane.path && pane.sizedPath !== pane.path) {
                pane.sizedPath = pane.path;
                pane.videoSizeKnown(videoSize);
            }
        }
        onPlaybackErrorChanged: {
            if (!playbackError.title || !pane.path)
                return;
            pane.errorNext = library.nextEpisode(pane.path);
            library.markBroken(pane.path);
        }
    }
    AnimeLibrary { id: library; folder: pane.path ? App.dirOf(pane.path) : "" }
    MediaSessionLink { pane: pane } // MPRIS2, idle inhibition and org.hx.MiteMite1 follow this player
    // a few seconds between saves; runs only while playing
    Timer { interval: 5000; repeat: true; running: pane.visible && !mpv.paused && pane.path !== ""; onTriggered: pane.saveProgress() }

    // ---- subtitles above the bar: lift by how far the bar reaches into the picture ----
    property bool lifted: true
    readonly property real videoHeight: {
        const s = mpv.videoSize;
        return s.width > 0 && s.height > 0 ? Math.min(height, width * s.height / s.width) : height;
    }
    readonly property real subtitleLift: {
        if (!lifted || videoHeight <= 0)
            return 0;
        const videoBottom = (height + videoHeight) / 2;
        const barTop = height - bar.height - Theme.space2;
        return Math.max(0, videoBottom - barTop) / videoHeight;
    }
    onSubtitleLiftChanged: mpv.setSubtitleLift(subtitleLift)
    Connections {
        target: overlay
        function onShownChanged() { if (overlay.shown) pane.lifted = true; else liftDrop.restart(); }
    }
    Timer { id: liftDrop; interval: Theme.durBase; onTriggered: pane.lifted = overlay.shown } // after the fade

    MouseArea {
        id: pointer
        property point last
        property bool dragged: false
        anchors.fill: parent
        acceptedButtons: Qt.LeftButton | Qt.RightButton | Qt.MiddleButton | Qt.BackButton | Qt.ForwardButton
        cursorShape: pane.zoomed ? (pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor) : Qt.ArrowCursor
        pressAndHoldInterval: 500
        onPressed: m => { last = Qt.point(m.x, m.y); dragged = false; }
        // a handled press-and-hold suppresses the click, so the hold does not also pause
        onPressAndHold: m => { if (m.button === Qt.LeftButton && !dragged) speedHold.hold(mpv.speed); }
        onReleased: if (speedHold.holding) speedHold.release()
        onCanceled: if (speedHold.holding) speedHold.release()
        onPositionChanged: m => {
            if (!(pressedButtons & Qt.LeftButton) || !pane.zoomed)
                return;
            const dx = m.x - last.x, dy = m.y - last.y;
            if (!dragged && Math.abs(dx) + Math.abs(dy) < 4)
                return;
            dragged = true;
            last = Qt.point(m.x, m.y);
            pane.applyView(App.videoPanBy(pane.view, Qt.point(dx, dy), mpv.videoSize, Qt.size(pane.width, pane.height)));
        }
        onClicked: m => {
            if (m.button === Qt.RightButton) pane.showMenu(m.x, m.y);
            else if (m.button === Qt.BackButton) pane.openEpisode(-1);
            else if (m.button === Qt.ForwardButton) pane.openEpisode(1);
            else if (m.button === Qt.MiddleButton) pane.jumpChapter(m.modifiers & Qt.ShiftModifier ? -1 : 1);
            else if (!dragged) pane.togglePlay();
        }
        // the first click already toggled: undo it, then reset the zoom, or go fullscreen when not zoomed
        onDoubleClicked: m => {
            if (m.button !== Qt.LeftButton)
                return;
            mpv.togglePause();
            if (pane.zoomed) pane.resetView(); else pane.fullscreenRequested();
        }
        onWheel: w => {
            const notches = (w.angleDelta.y || w.angleDelta.x) / 120;
            if (w.modifiers & Qt.ControlModifier)
                pane.zoomBy(notches * 0.3219, w.x, w.y); // log2(1.25) per notch, as the image viewer
            else
                pane.setVolume(mpv.volume + (notches > 0 ? 5 : -5));
        }
    }

    CompareSplit {
        anchors.fill: parent
        mpv: mpv
        topInset: overlay.shown ? top.height : 0
        blockedText: pane.enhanceStatus.state === "on" ? ""
                   : pane.enhanceStatus.state === "off" ? "画质增强已关, 在底栏状态里打开" : pane.enhanceStatus.text
    }
    // held X: the original everywhere, also outside 对比
    Rectangle {
        visible: mpv.showOriginal
        anchors.horizontalCenter: parent.horizontalCenter
        y: (overlay.shown ? top.height : 0) + Theme.space3
        width: holdText.implicitWidth + Theme.space3 * 2
        height: holdText.implicitHeight + Theme.space1 * 2
        radius: height / 2
        color: "#99000000"
        Text { id: holdText; anchors.centerIn: parent; text: "原画"; color: "white"; font.pixelSize: Theme.fontSmall }
    }

    HoldSpeedHint {
        shown: speedHold.holding
        speed: speedHold.speed
        anchors.horizontalCenter: parent.horizontalCenter
        y: (overlay.shown ? top.height : 0) + Theme.space3
    }

    MediaOsd { id: osd; anchors.fill: parent }
    // subtitle delay / size / position keys, dropped subtitle and audio files, 按番剧记住
    PlayerTracks { id: playerTracks; anchors.fill: parent; pane: pane }

    PlaybackErrorPanel {
        anchors.fill: parent
        error: mpv.playbackError
        fileName: pane.fileName
        nextName: pane.errorNext ? pane.errorNext.split("/").pop() : ""
        onBackRequested: pane.leave()
        onNextRequested: pane.path = pane.errorNext
    }

    AutoHideOverlay {
        id: overlay
        timeout: 2000
        hold: pane.popupOpen || (mpv.paused && pane.holdWhilePaused) || pane.shotHold

        MediaScrim {
            edge: Qt.TopEdge
            anchors.top: parent.top
            width: parent.width
            height: 96
            strength: 0.7
        }
        MediaScrim {
            edge: Qt.BottomEdge
            anchors.bottom: parent.bottom
            width: parent.width
            height: 180
        }
        MediaTopBar {
            id: top
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            window: pane.host
            title: pane.titleText
            subtitle: [pane.episodeTitle, refineTrack.badge].filter(x => x).join("  ·  ")
            showWindowButtons: !pane.host.fullscreen
            backTip: "返回 (Esc)"
            onBackRequested: pane.leave()
        }
        PlayerBar {
            id: bar
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.bottomMargin: Theme.space1
            playing: !mpv.paused
            position: mpv.position
            duration: mpv.duration
            buffered: mpv.bufferedRanges
            chapters: mpv.chapters
            volume: mpv.volume / 100
            maxVolume: 1.3
            muted: mpv.muted
            speed: mpv.speed
            audioTracks: playerTracks.menuTracks(mpv.audioTracks)
            subtitleTracks: mpv.subtitleTracks
            subtitleLoadText: "加载字幕…"
            fullscreen: pane.host.fullscreen
            showPrevious: true
            hasPrevious: pane.prevEpisode !== null
            previousTip: pane.prevEpisode ? "上一集  " + pane.episodeLabel(pane.prevEpisode) + " (P)" : "已经是第一集"
            hasNext: pane.nextEpisode !== null
            nextTip: pane.nextEpisode ? "下一集  " + pane.episodeLabel(pane.nextEpisode) + " (N)" : "下一集"
            previewDelegate: framePreview
            onPlayPauseRequested: pane.togglePlay()
            onSeekRequested: s => mpv.seek(s, false, !bar.seeking)
            onVolumeRequested: v => pane.setVolume(v * 100)
            onMuteRequested: m => { mpv.muted = m; osd.show(m ? "静音" : "取消静音", m ? "volume-x" : "volume-2"); }
            onSpeedRequested: s => pane.setSpeed(s)
            onTrackSelected: (kind, id) => mpv.selectTrack(kind === "subtitle" ? "sub" : "audio", id)
            onFullscreenRequested: pane.fullscreenRequested()
            onPreviousRequested: pane.openEpisode(-1)
            onNextRequested: pane.openEpisode(1)
            onSubtitleLoadRequested: pane.loadSubtitle()

            EffectsButton { id: effectsButton; effects: mpv.effects; active: effectsPopup.opened; onClicked: effectsPopup.toggle() }
            MediaTextButton {
                id: bookmarkButton
                text: "书签"
                active: bookmarkPopup.opened
                onClicked: bookmarkPopup.toggle()
            }
            MediaTextButton {
                id: episodeButton
                visible: pane.episodes.length > 1 && pane.episodeIndex >= 0
                text: "选集"
                active: episodePopup.opened
                onClicked: episodePopup.toggle()
            }
            settingsContent: [
                MediaOptionList {
                    title: "播放完毕"
                    align: Text.AlignLeft
                    minWidth: 160
                    model: [{ text: "自动播放下一集", value: true }, { text: "暂停在结尾", value: false }]
                    current: pane.autoNext
                    onPicked: v => App.autoNext = v
                },
                SkipMarkList { planner: skipChip.planner; pane: pane },
                SubtitleTuner { tracks: playerTracks }
            ]
        }
        EffectsPopup {
            id: effectsPopup
            trigger: effectsButton
            bounds: bar
            mpv: pane.mpv
            kind: pane.videoKind
            osd: pane.osd
            onCompareRequested: pane.toggleCompare()
            onSettingsRequested: pane.host.openSettings("画质与补帧")
        }
        BookmarkPopup {
            id: bookmarkPopup
            trigger: bookmarkButton
            bounds: bar
            bookmarks: bookmarks
            clock: s => pane.clock(s)
            onSeekRequested: t => mpv.seek(t, false, true)
            onOpenedChanged: if (!opened) pane.forceActiveFocus()
        }
        MediaPopup {
            id: episodePopup
            trigger: episodeButton
            bounds: bar
            MediaEpisodeGrid {
                columns: 6
                current: pane.episodeIndex
                model: pane.episodes.map(e => ({
                    label: e.special ? "SP" : String(e.episode),
                    title: pane.episodeLabel(e) + (e.finished ? "  ·  已看完" : e.position > 5 ? "  ·  看到 " + bar.clock(e.position, e.duration) : ""),
                    progress: e.duration > 0 ? e.position / e.duration : 0,
                    finished: e.finished
                }))
                onPicked: i => { episodePopup.close(); pane.playEpisode(i); }
            }
        }
    }

    SeekMarks { seekBar: bar.seekBar; duration: mpv.duration; loopA: abLoop.a; loopB: abLoop.b; bookmarks: bookmarks.list }

    // the hover preview over the seek bar: a keyframe from a private headless mpv (SeekPreview), time below it
    Component {
        id: framePreview
        Rectangle {
            property real time
            property string chapter
            readonly property real step: Math.max(1, mpv.duration / 200)
            readonly property size vs: mpv.videoSize
            width: 176
            height: vs.width > 0 ? Math.round(width * vs.height / vs.width) : 99
            radius: Theme.radiusSm
            color: Theme.mediaSurface
            border.color: Theme.mediaTrack
            clip: true
            Image {
                anchors.fill: parent
                anchors.margins: 2
                asynchronous: true
                cache: false
                retainWhileLoading: true
                fillMode: Image.PreserveAspectCrop
                source: pane.path ? MiteMiteImages.frameUrl(pane.path, Math.floor(parent.time / parent.step) * parent.step, 176) : ""
            }
        }
    }

    QualityBanner { id: qualityBanner; banner: mpv.qualityBanner; fileKey: pane.path; allowed: App.qualityBanner && !pane.shotHold; topInset: overlay.shown ? top.height : 0 }

    // Bilibili's 即将播放: bottom right, above the bar while it shows
    MediaUpNextChip {
        id: upNext
        anchors.right: parent.right
        anchors.rightMargin: Theme.space4
        y: parent.height - height - (overlay.shown ? bar.height + Theme.space3 : Theme.space5)
        Behavior on y { enabled: !Theme.reducedMotion; NumberAnimation { duration: Theme.durBase; easing.type: Easing.OutCubic } }
        readonly property real lead: library.upNextLead(mpv.duration)
        // only in a folder that reads as a series; elsewhere the video stops at its end
        shown: pane.autoNext && library.series && !pane.upNextDismissed && pane.nextEpisode !== null && mpv.duration > 0
               && (mpv.eofReached || mpv.duration - mpv.position <= lead)
               && !pane.popupOpen // never over an open popup
        title: pane.nextEpisode ? pane.episodeLabel(pane.nextEpisode) : ""
        counting: mpv.eofReached
        onClicked: pane.openEpisode(1)
        onCancelled: pane.upNextDismissed = true
    }
    SkipSegmentChip {
        id: skipChip
        pane: pane
        anchors.right: parent.right
        anchors.rightMargin: Theme.space4
        y: upNext.shown ? upNext.y - height - Theme.space2
                        : parent.height - height - (overlay.shown ? bar.height + Theme.space3 : Theme.space5)
        Behavior on y { enabled: !Theme.reducedMotion; NumberAnimation { duration: Theme.durBase; easing.type: Easing.OutCubic } }
    }

    FileDialog {
        id: subDialog
        title: "加载字幕"
        currentFolder: pane.path ? App.toUrl(App.dirOf(pane.path)) : ""
        nameFilters: ["字幕 (*.ass *.ssa *.srt *.vtt *.sub *.sup *.idx)", "全部文件 (*)"]
        onAccepted: {
            mpv.addSubtitle(App.toLocalPath(selectedFile));
            osd.show("已加载字幕  " + App.toLocalPath(selectedFile).split("/").pop(), "captions");
        }
    }

    // typing a note (the bookmark list's field): ↑↓, Space and letters belong to the text, not the player. Only the
    // player's own popups count: the command palette's field must not disable the actions it lists
    readonly property bool typing: bookmarkPopup.opened && !!Window.activeFocusItem && Window.activeFocusItem.cursorPosition !== undefined
    PlayerMenu { id: menu; pane: pane }
    PlayerInfo { id: info; pane: pane }
}
