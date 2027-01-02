// 离线精修 工具箱: every hx-refine job (queued, running, done, failed) with its progress and actions, and the add
// panel (drop or pick videos and folders, preset, target, 60 fps, when to run). The backends come from
// `hx-refine backends --json` by tier, never a fixed list. Each answer is merged into the ListModel by job id, so a
// progress tick changes only its row. No hx-refine: install guidance, every action off
import QtQuick
import QtQuick.Dialogs
import QtQuick.Layouts
import HxUi
import HxMiteMite.Core
import HxMiteMite.App

FocusScope {
    id: pane
    required property var host
    property bool active: visible
    property alias board: board
    property alias jobs: jobs
    property var backends: []
    property bool demo: false // the shot script's fixed data: no hx-refine calls
    readonly property bool available: board.available || demo
    readonly property var presets: [
        { tier: "fast", text: "快速", hint: "RTX VSR / SPAN, 几分钟一集" },
        { tier: "quality", text: "精修", hint: "SeedVR2, 最好也最慢, 挂一晚" },
        { tier: "still", text: "截图精修", hint: "ID4.6, 逐帧重绘, 适合暂停的截图" }
    ]
    property int preset: 0
    property int target: 1 // 1080p | 1440p | 原尺寸
    property bool fps60: false
    property int schedule: 0 // 立即 | 空闲时 | 仅接电源
    readonly property var targetHeights: ["1080", "1440", "keep"]
    readonly property var schedules: ["now", "idle", "ac"]
    readonly property var tierBackends: backends.filter(b => b.tier === presets[preset].tier)
        .sort((a, b) => (b.ready - a.ready) || (b.priority - a.priority))
    readonly property var chosen: tierBackends.length ? tierBackends[0] : null
    readonly property int runningCount: count("running")
    readonly property int waitingCount: count("queued") + count("paused")
    signal playRequested(string path)

    property int rev: 0 // bumped by merge, so the counts follow row changes
    function count(state) {
        let n = rev * 0;
        for (let i = 0; i < jobs.count; ++i)
            if (jobs.get(i).state === state) ++n;
        return n;
    }
    function refresh() {
        if (demo || !board.available)
            return;
        board.call("status", ["status", "--json"]);
        board.call("backends", ["backends", "--json"]);
    }
    function name(p) { return p.split("/").pop(); }
    function targetText(params) {
        const h = params && params.height ? params.height + "p" : "原尺寸";
        return (h === "1440p" ? "2K 1440p" : h) + (params && params.fps ? " · " + params.fps + " fps" : "");
    }
    function labelOf(backend) {
        const b = backends.find(x => x.name === backend);
        return b ? b.label : backend;
    }
    // hx-refine status --json rows into the ListModel: rows change in place, new ones are appended, gone ones leave
    function merge(list) {
        const seen = {};
        list.forEach(j => {
            seen[j.id] = true;
            const row = {
                jid: j.id, source: j.source, name: name(j.source), thumb: MiteMiteImages.thumbUrl(j.source),
                backend: j.backend, backendLabel: labelOf(j.backend), target: targetText(j.params),
                state: j.state, held: !!j.held, progress: j.progress || 0, segDone: j.segments_done || 0,
                segTotal: j.segments_total || 0, eta: j.eta_s === null || j.eta_s === undefined ? -1 : j.eta_s,
                message: j.message || "", finalPath: j.final_path || ""
            };
            let i = 0;
            while (i < jobs.count && jobs.get(i).jid !== j.id) ++i;
            if (i === jobs.count) {
                jobs.insert(0, row); // newest on top
                return;
            }
            const old = jobs.get(i);
            for (const k in row)
                if (old[k] !== row[k]) jobs.setProperty(i, k, row[k]);
        });
        for (let i = jobs.count - 1; i >= 0; --i)
            if (!seen[jobs.get(i).jid]) jobs.remove(i);
        rev++;
    }
    function find(id) {
        for (let i = 0; i < jobs.count; ++i)
            if (jobs.get(i).jid === id) return jobs.get(i);
        return null;
    }
    function act(what, id) {
        const j = find(id);
        if (what === "play" && j)
            pane.playRequested(j.source);
        else if (what === "reveal" && j && j.finalPath)
            Qt.openUrlExternally(App.toUrl(App.dirOf(j.finalPath)));
        else if (!demo) {
            board.call("act", what === "remove" ? ["remove", String(id), "--purge"] : [what, String(id)]);
            if (what === "resume" || what === "retry")
                board.startRunner();
            refresh();
        }
    }
    function pauseAll(on) {
        if (demo)
            return;
        board.call("act", [on ? "pause" : "resume", "--all"]);
        if (!on)
            board.startRunner();
        refresh();
    }
    function add(paths) {
        if (!paths.length || !chosen)
            return;
        if (demo || !board.available) {
            host.toast("没装 hx-refine, 先按页面上的说明装好", "error");
            return;
        }
        const args = ["enqueue", ...paths, "--backend", chosen.name, "--schedule", schedules[schedule],
                      "--param", "height=" + targetHeights[target], "--json"];
        if (fps60)
            args.push("--param", "fps=60");
        board.call("enqueue", args, 60000);
        host.toast("已加入离线精修: " + (paths.length === 1 ? name(paths[0]) : paths.length + " 项"), "info");
    }

    onActiveChanged: if (active) refresh()
    Component.onCompleted: refresh()

    ListModel { id: jobs }
    RefineBoard {
        id: board
        onFinished: (tag, ok, out, err) => {
            if (tag === "status" && ok) {
                try { pane.merge(JSON.parse(out)); } catch (e) {}
            } else if (tag === "backends" && ok) {
                try { pane.backends = JSON.parse(out); } catch (e) {}
            } else if (tag === "enqueue") {
                if (ok) {
                    board.startRunner();
                    pane.refresh();
                } else {
                    pane.host.toast("离线精修没能排队: " + err, "error", 6000);
                }
            } else if (tag === "act" && !ok) {
                pane.host.toast("hx-refine: " + err, "error", 6000);
            }
        }
    }
    // only while the page shows, and only while something is unfinished
    Timer {
        interval: 2000
        repeat: true
        running: pane.active && board.available && !pane.demo && (pane.runningCount + pane.waitingCount) > 0
        onTriggered: if (!board.busy) board.call("status", ["status", "--json"])
    }
    FileDialog {
        id: picker
        title: "选择要离线精修的视频"
        fileMode: FileDialog.OpenFiles
        nameFilters: ["视频 (*.mkv *.mp4 *.webm *.avi *.mov *.m4v *.flv *.wmv *.ts *.m2ts *.rmvb)", "全部文件 (*)"]
        onAccepted: pane.add(selectedFiles.map(u => App.toLocalPath(u)))
    }
    FolderDialog {
        id: folderPicker
        title: "选择文件夹 (里面的视频都加入)"
        onAccepted: pane.add([App.toLocalPath(selectedFolder)])
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        RowLayout {
            Layout.fillWidth: true
            Layout.margins: Theme.space3
            Layout.leftMargin: Theme.space4
            spacing: Theme.space2
            Text {
                text: "离线精修"
                color: Theme.foreground
                font.pixelSize: Theme.fontLarge
                font.weight: Font.DemiBold
            }
            StatusDots {
                Layout.fillWidth: true
                Layout.leftMargin: Theme.space2
                items: [{ color: Theme.brand, text: pane.runningCount + " 精修中" },
                        { color: Theme.warning, text: pane.waitingCount + " 等待" },
                        { color: Theme.success, text: pane.count("done") + " 已完成" }, { color: Theme.destructive, text: pane.count("failed") + " 失败" }]
            }
            Button {
                kind: "ghost"; size: "sm"; iconName: "pause"; text: "全部暂停"
                enabled: pane.available && pane.runningCount + pane.waitingCount > 0
                onClicked: pane.pauseAll(true)
            }
            Button {
                kind: "ghost"; size: "sm"; iconName: "play"; text: "全部继续"
                enabled: pane.available && pane.waitingCount > 0
                onClicked: pane.pauseAll(false)
            }
        }
        Rectangle { Layout.fillWidth: true; height: 1; color: Theme.border }
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0
            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true
                ListView {
                    id: list
                    anchors.fill: parent
                    anchors.margins: Theme.space3
                    visible: jobs.count > 0
                    clip: true
                    spacing: 2
                    model: jobs
                    delegate: RefineJobRow {
                        required property var model
                        required property int index
                        width: ListView.view.width
                        job: model
                        selected: list.currentIndex === index && list.activeFocus
                        onAction: (what, id) => pane.act(what, id)
                    }
                    add: Transition { enabled: !Theme.reducedMotion; NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.durBase } }
                    displaced: Transition { enabled: !Theme.reducedMotion; NumberAnimation { property: "y"; duration: Theme.durBase; easing.type: Easing.OutCubic } }
                }
                EmptyState {
                    anchors.centerIn: parent
                    visible: jobs.count === 0
                    iconName: pane.available ? "sparkles" : "package"
                    title: pane.available ? "还没有精修任务" : "没装 hx-refine"
                    text: pane.available ? "把视频或文件夹拖进右边, 选好预设, 不播放时在后台渲染"
                        : "离线精修是单独的进程: 在仓库里运行 tools/hx-refine/install.sh, 装好后回到这页"
                }
            }
            Rectangle { Layout.fillHeight: true; width: 1; color: Theme.border }
            RefineAddPanel {
                Layout.preferredWidth: 340
                Layout.fillHeight: true
                pane: pane
                onBrowseFiles: picker.open()
                onBrowseFolder: folderPicker.open()
            }
        }
    }
    DropZone {
        anchors.fill: parent
        enabled: pane.available
        title: "松开加入离线精修"
        subtitle: "视频或文件夹, 用右边选好的预设"
        acceptText: false
        onDropped: (urls, text) => pane.add(urls.map(u => App.toLocalPath(u)))
    }
}
