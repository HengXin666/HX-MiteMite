// The toolbox's add column: a drop box that also opens the file picker, the preset (its backend from hx-refine's
// list, the best ready one of the tier), target size, 60 fps and when to run
import QtQuick
import QtQuick.Layouts
import HxUi
import HxMiteMite.App

Item {
    id: panel
    required property var pane
    signal browseFiles()
    signal browseFolder()

    Flickable {
        anchors.fill: parent
        contentHeight: col.implicitHeight + 2 * Theme.space4
        clip: true
        ColumnLayout {
            id: col
            x: Theme.space4
            y: Theme.space4
            width: panel.width - 2 * Theme.space4
            spacing: Theme.space4

            DropZone {
                Layout.fillWidth: true
                Layout.preferredHeight: 116
                placeholder: true
                enabled: panel.pane.available
                placeholderText: "拖入视频或文件夹, 或点击选择"
                acceptText: false
                onBrowseRequested: panel.browseFiles()
                onDropped: (urls, text) => panel.pane.add(urls.map(u => App.toLocalPath(u)))
            }
            Button {
                Layout.alignment: Qt.AlignRight
                kind: "ghost"; size: "sm"; iconName: "folder"; text: "选择文件夹…"
                enabled: panel.pane.available
                onClicked: panel.browseFolder()
            }

            Section {
                Layout.fillWidth: true
                title: "预设"
                SegmentedControl {
                    Layout.fillWidth: true
                    model: panel.pane.presets.map(p => p.text)
                    currentIndex: panel.pane.preset
                    onActivated: i => panel.pane.preset = i
                }
                Text {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    text: panel.pane.presets[panel.pane.preset].hint
                    color: Theme.mutedForeground
                    font.pixelSize: Theme.fontCaption
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.space2
                    Icon {
                        name: panel.pane.chosen && panel.pane.chosen.ready ? "circle-check" : "circle-alert"
                        size: 14
                        color: panel.pane.chosen && panel.pane.chosen.ready ? Theme.success : Theme.warning
                    }
                    Text {
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                        text: !panel.pane.chosen ? "这个预设还没有可用后端"
                            : panel.pane.chosen.label + (panel.pane.chosen.ready ? " 就绪" : " 未就绪: " + panel.pane.chosen.reason)
                        color: Theme.foreground
                        font.pixelSize: Theme.fontCaption
                    }
                }
            }
            Section {
                Layout.fillWidth: true
                title: "目标"
                SegmentedControl {
                    Layout.fillWidth: true
                    model: ["1080p", "2K 1440p", "原尺寸"]
                    currentIndex: panel.pane.target
                    onActivated: i => panel.pane.target = i
                }
                RowLayout {
                    Layout.fillWidth: true
                    Text {
                        Layout.fillWidth: true
                        text: "补到 60 fps (RIFE)"
                        color: panel.pane.chosen && panel.pane.chosen.supports.includes("fps") ? Theme.foreground : Theme.textFaint
                        font.pixelSize: Theme.fontBody
                    }
                    ToggleSwitch {
                        enabled: panel.pane.chosen !== null && panel.pane.chosen.supports.includes("fps")
                        checked: panel.pane.fps60 && enabled
                        onToggled: panel.pane.fps60 = checked
                    }
                }
            }
            Section {
                Layout.fillWidth: true
                title: "什么时候跑"
                SegmentedControl {
                    Layout.fillWidth: true
                    model: ["立即", "空闲时", "仅接电源"]
                    currentIndex: panel.pane.schedule
                    onActivated: i => panel.pane.schedule = i
                }
                Text {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    text: ["用电池也跑; 播放视频或 GPU 过热时仍会暂停", "不播放, 接着电源, 电脑不忙时才跑",
                           "接着电源才跑, 播放视频时暂停"][panel.pane.schedule]
                    color: Theme.mutedForeground
                    font.pixelSize: Theme.fontCaption
                }
            }
        }
    }
}
