// RTX VSR (NVIDIA video super resolution) for the live preset: the bundled VapourSynth filter, NVIDIA's runtime
// downloaded on first use, and the one-off check that decides between it and the GLSL chain
#pragma once

#include <QByteArray>
#include <QObject>
#include <QSize>
#include <QString>

#include <memory>
#include <optional>

class QNetworkAccessManager;
class QNetworkReply;
class QProcess;

namespace mitemite::vsr {

// NVIDIA's VFX SDK runtime from the nvidia-vfx wheel (SDK 1.3.1, VSR model 1.8.3, the library names libnvvsr loads);
// the index's #sha256 fragment is the pin
inline constexpr char kWheelVersion[] = "0.2.1.0";
inline constexpr char kWheelUrl[] = "https://pypi.nvidia.com/nvidia-vfx/"
                                    "nvidia_vfx-0.2.1.0-cp312-abi3-manylinux_2_27_x86_64.manylinux_2_28_x86_64.whl";
inline constexpr char kWheelSha256[] = "ade6f9191d43cf9d94d9e950cc11e38c3a790788f85b4565df8ceb578baf37e8";

// Wheel entries VSR needs: nvvfx/libs and nvidia_vfx.libs, without frame generation and TrueHDR (about 230 MB)
bool needed(const QString &entry);

// The bundled filter: the .vpy, the VapourSynth plugin and nvvsr_bench (the check)
struct Bundle
{
    QString script;
    QString plugin;
    QString check;
};
// Beside the binary when the AppImage was built with it and the loaded libmpv has the vapoursynth filter
std::optional<Bundle> bundled();

// $XDG_CACHE_HOME/hx-mitemite/nvidia-vfx-<version>; NVVSR_LIBDIR is its two library directories
QString cacheDir();
QString libDir(const QString &dir);
// Every library the chain loads is there
bool installed(const QString &dir);

// The label of the VSR entry in `vf`; mpv logs "Disabling filter mitemite-vsr" when it fails
inline constexpr char kLabel[] = "@mitemite-vsr";

// The picture fitted to the screen, at most 4x, even sides; the source size when nothing is gained
QSize outputSize(QSize source, QSize screen, bool quarterTurn);
// Sources from 720 to 1440 lines that are not scaled up still go through VSR at 1x, in its deblur mode (soft and
// blocky 1080p on a 1080p screen)
inline constexpr int kRestoreMin = 720;
inline constexpr int kRestoreMax = 1440;
// The SDK's QualityLevel as the plugin takes it: a name for scaling up, a number for the 1x modes
inline constexpr char kRestore[] = "13"; // DEBLUR_MEDIUM
// high up to 720p, medium above it past 30 fps, ultra at 540p and below; kRestore at 1x. RTX 4080 Laptop, whole
// frame with upload and download: 720p->1440p high 3.0 ms, medium 1.6; 1080p->2160p high 6.5, medium 3.8
QString quality(QSize source, QSize output, double fps);
// For the menu: "high", or what a 1x mode does
QString qualityLabel(const QString &quality);
QByteArray filter(const Bundle &bundle, QSize output, const QString &quality);

// The runtime as the player sees it: turned on in 设置, downloaded, then checked once in a child process, so a
// driver or runtime that crashes takes only the check down
class Runtime : public QObject
{
    Q_OBJECT
public:
    enum class State { Off, Downloading, Checking, Ready, Failed };

    static Runtime &instance();
    void setWanted(bool on);
    bool wanted() const { return m_wanted; }
    State state() const { return m_state; }
    bool ready() const { return m_state == State::Ready; }
    QString status() const; // one line for 设置

signals:
    void changed();

private:
    explicit Runtime(QObject *parent = nullptr);
    void start();
    void download();
    void extract(const QString &wheel);
    void check();
    void set(State state, const QString &note = {});

    bool m_wanted = false;
    State m_state = State::Off;
    QString m_note;
    int m_percent = 0;
    std::optional<Bundle> m_bundle;
    QNetworkAccessManager *m_net = nullptr;
    QNetworkReply *m_reply = nullptr;
    QProcess *m_proc = nullptr;
};

} // namespace mitemite::vsr
