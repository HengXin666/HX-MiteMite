// 设置 → 画质与补帧: 补帧 and 画质增强 per kind of video, 硬件解码 for all. Saved through App (XDG config); an
// open player follows at once
import QtQuick
import HxUi
import HxMiteMite.App
import "effects.js" as Fx

SettingsSection {
    id: group
    title: "画质与补帧"
    iconName: "sparkles"
    order: 32
    property string kind: "anime"

    property int rev: 0
    Connections { target: App; function onEffectChanged() { ++group.rev; } }
    // rev < 0 never holds; it is there so the read of rev is used (a bare `group.rev;` is dropped by AOT, see EffectsPopup)
    function value(setting) { return group.rev < 0 ? "" : App.effectFor(kind, setting); }
    // while off, the choice shows the one the switch turns back on
    function shown(setting) { const v = value(setting); return v === "off" ? App.effectLastOn(kind, setting) : v; }
    function index(setting, v) { return Math.max(0, Fx.choices[setting].findIndex(c => c.value === v)); }
    function setSwitch(setting, on) { App.setEffectFor(kind, setting, on ? App.effectLastOn(kind, setting) : "off"); }

    SettingsGroup {
        title: "按视频种类"
        KindPicker { kind: group.kind; onPicked: k => group.kind = k }
        SettingRow {
            title: "补帧"
            text: App.interpolationBuilt ? "RIFE 实时补帧. 2x 翻倍帧率, 满帧补到屏幕刷新率; 显卡跟不上时自动降档"
                                         : "此版本不含补帧 (libmpv 没带 VapourSynth)"
            SegmentedControl {
                size: "sm"
                enabled: App.interpolationBuilt && group.value("interpolation") !== "off"
                model: Fx.choices.interpolation.map(c => c.text)
                currentIndex: group.index("interpolation", group.shown("interpolation"))
                onActivated: i => App.setEffectFor(group.kind, "interpolation", Fx.choices.interpolation[i].value)
            }
            ToggleSwitch {
                enabled: App.interpolationBuilt
                checked: group.value("interpolation") !== "off"
                onToggled: group.setSwitch("interpolation", checked)
            }
        }
        SettingRow {
            title: "画质增强"
            text: "番剧: Anime4K, 线条锐利; 真人: ArtCNN 放大并压块边, KrigBilateral 放大色度. 番剧在画面放大不到 1.2 倍, 真人在没有放大 (全屏或 Ctrl+= 缩放后) 时不跑; 番剧放大局部时只算看得见的部分"
            SegmentedControl {
                size: "sm"
                enabled: group.value("enhance") !== "off"
                model: Fx.choices.enhance.map(c => c.text)
                currentIndex: group.index("enhance", group.shown("enhance"))
                onActivated: i => App.setEffectFor(group.kind, "enhance", Fx.choices.enhance[i].value)
            }
            ToggleSwitch { checked: group.value("enhance") !== "off"; onToggled: group.setSwitch("enhance", checked) }
        }
        SettingRow {
            visible: group.shown("enhance") !== "off"
            title: "增强强度"
            text: group.shown("enhance") === "live"
                  ? "高: 2xLiveActionV1_SPAN (TensorRT, NVIDIA 显卡), 每个分辨率首次使用先在后台构建引擎约 1 分钟, 跟不上或未安装时用标准"
                  : "高: Anime4K VL, 显卡开销约为标准的 3 倍"
            SegmentedControl {
                size: "sm"
                enabled: group.value("enhance") !== "off"
                model: Fx.choices.level.map(c => c.text)
                currentIndex: group.index("level", group.value("level"))
                onActivated: i => App.setEffectFor(group.kind, "level", Fx.choices.level[i].value)
            }
        }
    }
    SettingsGroup {
        title: "对比"
        SettingRow {
            title: "打开播放器时进入对比"
            text: "竖线左边原画、右边增强后, 拖动比较, 点中间圆钮交换左右; 播放时按 C 开关, 按住 X 看原画"
            ToggleSwitch { checked: App.compareDefault; onToggled: App.compareDefault = checked }
        }
    }
    SettingsGroup {
        title: "所有视频"
        SettingRow {
            title: "真人放大用 NVIDIA RTX VSR"
            text: "默认开. RTX 显卡的 AI 超分, 代替真人预设的 GLSL 链. 首次打开下载 NVIDIA 运行库 (约 440 MB, 校验后存到缓存目录); 显卡或驱动不支持, 下载或运行出错时自动回到 GLSL. 当前: " + App.rtxVsrStatus
            ToggleSwitch { checked: App.rtxVsr; onToggled: App.rtxVsr = checked }
        }
        SettingRow {
            title: "硬件解码"
            text: "自动: 能硬解就硬解; 兼容: 解码后拷回内存, 驱动出问题时用; 软解: 全用 CPU"
            SegmentedControl {
                size: "sm"
                readonly property var modes: ["auto-safe", "auto-copy-safe", "no"]
                model: ["自动", "兼容", "软解"]
                currentIndex: Math.max(0, modes.indexOf(App.hwdec))
                onActivated: i => App.hwdec = modes[i]
            }
        }
    }
}
