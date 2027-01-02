# 设置页

标题栏齿轮或 `Ctrl+,` 打开, `Esc` 返回原来的页面. 播放中也能打开 (`Ctrl+,` 或播放弹层的「更多设置…」): 视频暂停, 返回时回到播放页. 设置存 `~/.config/hx-mitemite/hx-mitemite.ini` (XDG, `MiteMiteApp` 的 `QSettings`).

## 分组怎么来的

设置页左边的每一组是 `qml/` 下一个 `SettingsGroup<名字>.qml`, 根元素是 `SettingsSection`. `MiteMiteApp::settingsGroupFiles()` 列出模块里所有 `SettingsGroup*.qml`, `SettingsPane` 逐个加载, 按 `order` 排. 没有注册表要改, 几个 PR 各加各的文件不会冲突.

| 文件 | 组 | order |
|---|---|---|
| `SettingsGroupGeneral.qml` | 通用 (主页, 主题) | 10 |
| `SettingsGroupViewer.qml` | 看图 | 20 |
| `SettingsGroupPlayer.qml` | 播放 | 30 |
| `SettingsGroupSubtitles.qml` | 字幕与音轨 (字号, 位置, 按番剧记住) | 31 |
| `SettingsGroupPicture.qml` | 画质与补帧 (补帧, 画质增强, RTX VSR, 硬解) | 32 |
| `SettingsGroupAudio.qml` | 音效 | 34 |
| `SettingsGroupAnime.qml` | 番剧 | 40 |
| `SettingsGroupKeys.qml` | 快捷键 (改绑, 冲突, 恢复默认; 见 `docs/actions.md`) | 60 |

## 加一组

1. 新建 `qml/SettingsGroup<名字>.qml` (CMake 按 `qml/*.qml` 收, 不用改 `CMakeLists.txt`):

   ```qml
   import QtQuick
   import HxUi
   import HxMiteMite.App

   SettingsSection {
       title: "补帧"          // 左栏名字, 也是 win.openSettings("补帧") 的参数
       iconName: "gauge"      // HX-UI-Qt 的 Lucide 图标名
       order: 50              // 已有 10 20 30 40; 留空档
       // available: false    // 条件不满足时整组隐藏 (如非 AppImage)
       Card {
           title: "默认"
           SettingRow {
               title: "番剧默认补帧"
               text: "一行说明"
               ToggleSwitch { checked: App.xxx; onToggled: App.xxx = checked }
           }
       }
   }
   ```

2. 值放在 `MiteMiteApp` (Q_PROPERTY + `settingsChanged`, 键名用 `<组>/<项>`), 画质增强 / 补帧 / 音效这类按视频种类记的值用 `effectFor(kind, setting)` / `setEffectFor(kind, setting, value)` / `effectLastOn(kind, setting)` (变更发 `effectChanged`; 旧的 `enhanceFor` / `audioFxFor` / `pictureFor` 已并进这三个并删掉), 硬解用全局 `hwdec`.
3. 想从别处直接跳到这一组: `win.openSettings("补帧")`.
4. 截图: `qml/Shots.qml` 的 `list()` 加 `{ name: "settings-xxx" }`, `prepare` 里 `win.openSettings("<title>")`.

控件只用 HX-UI-Qt: `Card`, `SettingRow`, `ToggleSwitch`, `SegmentedControl`, `Button`, `TextField`.
