// One 离线精修 job on the toolbox page: the video's thumbnail, name, backend and target, a state badge, the progress
// bar with segments and time left, and its actions (pause / resume / retry, cancel, open, folder, remove) on hover
//   RefineJobRow { job: model; onAction: (what, id) => pane.act(what, id) }
import QtQuick
import QtQuick.Layouts
import HxUi
import HxMiteMite.Core

Item {
    id: row
    required property var job // a row of the page's ListModel: jid, source, name, backendLabel, target, state, held...
    property bool selected: false
    signal action(string what, int id)
    readonly property bool hovered: hover.hovered
    readonly property bool unfinished: ["queued", "running", "paused"].includes(job.state)
    readonly property var stateInfo: ({
        queued: { text: job.held ? "已暂停" : "排队中", tone: job.held ? "warning" : "neutral" },
        running: { text: "精修中", tone: "brand" },
        paused: { text: job.held ? "已暂停" : "等待中", tone: "warning" },
        done: { text: "已完成", tone: "success" },
        failed: { text: "失败", tone: "danger" },
        cancelled: { text: "已取消", tone: "neutral" }
    })
    readonly property var tag: stateInfo[job.state] || { text: job.state, tone: "neutral" }
    readonly property var waitText: ({ "player-playing": "播放时暂停", "on-battery": "等接电源", "gpu-hot": "GPU 过热, 等降温",
                                       "machine-busy": "等电脑空闲", "held": "" })
    function eta(s) {
        if (s === null || s === undefined || s < 0)
            return "";
        return s < 60 ? "剩余 " + s + " 秒" : s < 3600 ? "剩余 " + Math.round(s / 60) + " 分" : "剩余 " + (s / 3600).toFixed(1) + " 小时";
    }

    implicitHeight: 84
    activeFocusOnTab: true
    Accessible.role: Accessible.ListItem
    Accessible.name: job.name + ", " + tag.text

    HoverHandler { id: hover }
    Rectangle {
        anchors.fill: parent
        radius: Theme.radiusMd
        color: row.selected ? Theme.brandSoft : row.hovered ? Theme.hover : "transparent"
        Behavior on color { ColorAnimation { duration: Theme.durFast } }
        FocusRing { shown: row.activeFocus; anchors.margins: -1; radius: Theme.radiusMd + 1 }
    }
    MouseArea {
        anchors.fill: parent
        onPressed: row.forceActiveFocus(Qt.MouseFocusReason)
        onDoubleClicked: if (row.job.state === "done") row.action("play", row.job.jid)
    }

    RowLayout {
        anchors.fill: parent
        anchors.margins: Theme.space2
        anchors.leftMargin: Theme.space3
        spacing: Theme.space3

        // 16:9 thumbnail of the source (the app's own thumbnailer)
        Rectangle {
            Layout.preferredWidth: 112
            Layout.preferredHeight: 63
            radius: Theme.radiusSm
            color: Theme.muted
            clip: true
            Image {
                id: thumb
                anchors.fill: parent
                source: row.job.thumb
                asynchronous: true
                fillMode: Image.PreserveAspectCrop
                sourceSize: Qt.size(224, 126)
                opacity: status === Image.Ready ? 1 : 0
                Behavior on opacity { NumberAnimation { duration: Theme.durBase } }
            }
            Icon {
                anchors.centerIn: parent
                visible: thumb.status !== Image.Ready
                name: "file-play"
                size: 20
                color: Theme.textFaint
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 5
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.space2
                Text {
                    Layout.fillWidth: true
                    text: row.job.name
                    elide: Text.ElideMiddle
                    color: Theme.foreground
                    font.pixelSize: Theme.fontBody
                    font.weight: Font.Medium
                }
                Badge { text: row.tag.text; tone: row.tag.tone; dot: row.job.state === "running" }
            }
            Text {
                text: row.job.backendLabel + " · " + row.job.target
                color: Theme.mutedForeground
                font.pixelSize: Theme.fontCaption
            }
            ProgressBar {
                Layout.fillWidth: true
                thickness: 4
                value: row.job.progress
                tone: row.job.state === "failed" ? "danger" : row.job.state === "done" ? "success"
                    : row.job.state === "paused" || row.job.held ? "warning" : "brand"
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.space3
                Text {
                    text: (row.job.segTotal > 0 ? "分段 " + row.job.segDone + " / " + row.job.segTotal + " · " : "")
                        + Math.floor(row.job.progress * 100) + "%"
                    color: Theme.mutedForeground
                    font.pixelSize: Theme.fontCaption
                    font.features: { "tnum": 1 }
                }
                Item { Layout.fillWidth: true }
                Text {
                    Layout.maximumWidth: row.width * 0.5
                    text: row.job.state === "failed" ? row.job.message
                        : row.job.state === "running" ? row.eta(row.job.eta)
                        : row.job.state === "paused" ? (row.waitText[row.job.message] ?? row.job.message) : row.job.message
                    elide: Text.ElideRight
                    color: row.job.state === "failed" ? Theme.destructive : Theme.mutedForeground
                    font.pixelSize: Theme.fontCaption
                }
            }
        }

        Row {
            spacing: 2
            readonly property bool shown: row.hovered || row.selected || row.activeFocus
            opacity: shown ? 1 : 0
            enabled: shown
            Behavior on opacity { NumberAnimation { duration: Theme.durFast } }
            IconButton {
                size: 28; focusPolicy: Qt.NoFocus
                visible: row.unfinished
                iconName: row.job.held ? "play" : "pause"
                tip: row.job.held ? "继续" : "暂停"
                onClicked: row.action(row.job.held ? "resume" : "pause", row.job.jid)
            }
            IconButton {
                size: 28; focusPolicy: Qt.NoFocus
                visible: row.job.state === "failed" || row.job.state === "cancelled"
                iconName: "rotate-ccw"; tip: "重试"
                onClicked: row.action("retry", row.job.jid)
            }
            IconButton {
                size: 28; focusPolicy: Qt.NoFocus
                visible: row.job.state === "done"
                iconName: "play"; tip: "播放 (精修版, 可切回原片)"
                onClicked: row.action("play", row.job.jid)
            }
            IconButton {
                size: 28; focusPolicy: Qt.NoFocus
                visible: row.job.state === "done"
                iconName: "folder-open"; tip: "打开精修文件所在文件夹"
                onClicked: row.action("reveal", row.job.jid)
            }
            IconButton {
                size: 28; focusPolicy: Qt.NoFocus
                visible: row.unfinished
                iconName: "x"; tip: "取消"
                onClicked: row.action("cancel", row.job.jid)
            }
            IconButton {
                size: 28; focusPolicy: Qt.NoFocus
                visible: !row.unfinished
                iconName: "trash-2"; tip: "从列表移除"
                onClicked: row.action("remove", row.job.jid)
            }
        }
    }
}
