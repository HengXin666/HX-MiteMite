#include "SuperRes.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QProcess>
#include <QStandardPaths>
#include <QTimer>

#include <dlfcn.h>

#include <algorithm>
#include <cmath>
#include <memory>

namespace mitemite::vsr {
namespace {

// What libnvvsr dlopens, in its order; the CUDA runtime is found by prefix (its name carries a hash)
const char *const kLibs[] = {"libnppc.so.12",   "libnppial.so.12",   "libnppicc.so.12",          "libnppidei.so.12",
                             "libnppif.so.12",  "libnppig.so.12",    "libnppim.so.12",           "libnppist.so.12",
                             "libnppitc.so.12", "libcudnn.so.9",     "libNVCVImage.so",          "libnvngxruntime.so",
                             "libVideoFXLocal.so", "libVideoFX.so",  "libnvVFXVideoSuperRes.so", "libnvidia-ngx-vsr.so.1.8.3"};

constexpr int kCheckTimeoutMs = 60000;

int evenRound(double v) { return std::max(2, int(std::lround(v / 2)) * 2); }

} // namespace

bool needed(const QString &entry)
{
    if (entry.endsWith(u'/'))
        return false;
    if (entry.startsWith(u"nvidia_vfx.libs/"))
        return true;
    if (!entry.startsWith(u"nvvfx/libs/"))
        return false;
    const QString name = entry.mid(entry.lastIndexOf(u'/') + 1);
    return !name.contains(u"FrameGeneration") && !name.contains(u"TrueHDR", Qt::CaseInsensitive);
}

std::optional<Bundle> bundled()
{
    if (!dlsym(RTLD_DEFAULT, "getVSScriptAPI"))
        return std::nullopt;
    const QString root = QDir::cleanPath(QCoreApplication::applicationDirPath() + QStringLiteral("/.."));
    Bundle b{root + QStringLiteral("/share/hx-mitemite/vs/superres.vpy"),
             root + QStringLiteral("/lib/vapoursynth/libvsnvvsr.so"),
             root + QStringLiteral("/libexec/hx-mitemite/nvvsr_bench")};
    for (const QString &f : {b.script, b.plugin, b.check})
        if (!QFileInfo::exists(f))
            return std::nullopt;
    return b;
}

QString cacheDir()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) +
           QStringLiteral("/hx-mitemite/nvidia-vfx-") + QLatin1String(kWheelVersion);
}

QString libDir(const QString &dir)
{
    return dir + QStringLiteral("/nvvfx/libs:") + dir + QStringLiteral("/nvidia_vfx.libs");
}

bool installed(const QString &dir)
{
    for (const char *lib : kLibs)
        if (!QFileInfo::exists(dir + QStringLiteral("/nvvfx/libs/") + QLatin1String(lib)))
            return false;
    return !QDir(dir + QStringLiteral("/nvidia_vfx.libs")).entryList({QStringLiteral("libcudart*.so*")}).isEmpty();
}

QSize outputSize(QSize source, QSize screen, bool quarterTurn)
{
    if (source.isEmpty() || screen.isEmpty())
        return source;
    const QSize shown = quarterTurn ? source.transposed() : source;
    const double scale = std::min({double(screen.width()) / shown.width(), double(screen.height()) / shown.height(), 4.0});
    if (scale <= 1.0)
        return source;
    const QSize out(evenRound(source.width() * scale), evenRound(source.height() * scale));
    return out.width() <= source.width() || out.height() <= source.height() ? source : out;
}

QString quality(QSize source, QSize output, double fps)
{
    if (output == source)
        return QString::fromLatin1(kRestore);
    if (source.height() <= 540)
        return QStringLiteral("ultra");
    if (source.height() > 720 && fps > 30)
        return QStringLiteral("medium");
    return QStringLiteral("high");
}

QString qualityLabel(const QString &quality)
{
    bool number = false;
    const int q = quality.toInt(&number);
    if (!number)
        return quality;
    static const char *const kModes[] = {"去噪", "去模糊", "高码率"};
    static const char *const kLevels[] = {"低", "中", "高", "极高"};
    if (q < 8 || q > 19)
        return quality;
    return QString::fromUtf8(kModes[(q - 8) / 4]) + QString::fromUtf8(kLevels[(q - 8) % 4]) + QStringLiteral(" 1x");
}

QByteArray filter(const Bundle &bundle, QSize output, const QString &quality)
{
    const QJsonObject params{{QStringLiteral("plugin"), bundle.plugin},
                             {QStringLiteral("width"), output.width()},
                             {QStringLiteral("height"), output.height()},
                             {QStringLiteral("quality"), quality}};
    const auto quoted = [](const QByteArray &v) { return '%' + QByteArray::number(v.size()) + '%' + v; };
    // one context: it keeps the GPU busy on its own, each more costs about 250 MB of video memory
    return QByteArray(kLabel) + ":vapoursynth=file=" + quoted(bundle.script.toUtf8()) +
           ":buffered-frames=4:concurrent-frames=1:user-data=" +
           quoted(QJsonDocument(params).toJson(QJsonDocument::Compact));
}

Runtime &Runtime::instance()
{
    static Runtime *runtime = new Runtime(QCoreApplication::instance());
    return *runtime;
}

Runtime::Runtime(QObject *parent) : QObject(parent), m_bundle(bundled()) {}

void Runtime::setWanted(bool on)
{
    if (on == m_wanted)
        return;
    m_wanted = on;
    if (!on) {
        // a download in flight finishes into the cache; a check in flight is ignored
        set(State::Off);
        return;
    }
    start();
}

QString Runtime::status() const
{
    switch (m_state) {
    case State::Off: return QStringLiteral("关");
    case State::Downloading:
        return QStringLiteral("下载 NVIDIA 运行库 (约 440 MB) %1%").arg(m_percent);
    case State::Checking: return QStringLiteral("检查显卡与驱动…");
    case State::Ready: return QStringLiteral("可用: 真人预设放大时用 RTX VSR");
    case State::Failed: return QStringLiteral("不可用, 真人预设用 GLSL: ") + m_note;
    }
    return {};
}

void Runtime::set(State state, const QString &note)
{
    m_state = state;
    m_note = note;
    if (state == State::Failed)
        qWarning("vsr: %s", qPrintable(note));
    emit changed();
}

void Runtime::start()
{
    if (!m_wanted || m_proc)
        return;
    if (m_reply) // turned off and on again during the download
        return set(State::Downloading);
    if (!m_bundle)
        return set(State::Failed, QStringLiteral("此版本不含 RTX VSR"));
    // on by default: without the NVIDIA driver nothing is downloaded
    if (!QFileInfo::exists(QStringLiteral("/proc/driver/nvidia/version")))
        return set(State::Failed, QStringLiteral("没有 NVIDIA 显卡驱动"));
    if (installed(cacheDir()))
        return check();
    download();
}

void Runtime::download()
{
    const QString dir = cacheDir();
    QDir().mkpath(QFileInfo(dir).path());
    auto file = std::make_shared<QFile>(dir + QStringLiteral(".whl.part"));
    if (!file->open(QIODevice::WriteOnly | QIODevice::Truncate))
        return set(State::Failed, QStringLiteral("无法写入 ") + file->fileName());
    if (!m_net)
        m_net = new QNetworkAccessManager(this);
    QNetworkRequest request{QUrl(QString::fromLatin1(kWheelUrl))};
    request.setTransferTimeout(60000);
    m_reply = m_net->get(request);
    m_percent = 0;
    set(State::Downloading);
    auto hash = std::make_shared<QCryptographicHash>(QCryptographicHash::Sha256);
    connect(m_reply, &QNetworkReply::readyRead, this, [this, file, hash] {
        const QByteArray chunk = m_reply->readAll();
        hash->addData(chunk);
        if (file->write(chunk) != chunk.size())
            m_reply->abort();
    });
    connect(m_reply, &QNetworkReply::downloadProgress, this, [this](qint64 got, qint64 total) {
        const int p = total > 0 ? int(got * 100 / total) : 0;
        if (p != m_percent) {
            m_percent = p;
            emit changed();
        }
    });
    connect(m_reply, &QNetworkReply::finished, this, [this, file, hash] {
        hash->addData(m_reply->readAll());
        const QString error = m_reply->error() == QNetworkReply::NoError ? QString() : m_reply->errorString();
        m_reply->deleteLater();
        m_reply = nullptr;
        file->close();
        const QString sum = QString::fromLatin1(hash->result().toHex());
        if (!error.isEmpty() || sum != QLatin1String(kWheelSha256)) {
            file->remove();
            return set(State::Failed, error.isEmpty() ? QStringLiteral("下载的文件校验不符 (sha256 %1)").arg(sum.left(12))
                                                      : QStringLiteral("下载失败: ") + error);
        }
        extract(file->fileName());
    });
}

void Runtime::extract(const QString &wheel)
{
    // a wheel is a zip: the first of bsdtar (libarchive), unzip and python3 on the host unpacks the two directories
    const QString part = cacheDir() + QStringLiteral(".part");
    QDir(part).removeRecursively();
    QDir().mkpath(part);
    QString program;
    QStringList args;
    if (program = QStandardPaths::findExecutable(QStringLiteral("bsdtar")); !program.isEmpty())
        args = {QStringLiteral("-xf"), wheel, QStringLiteral("-C"), part, QStringLiteral("nvvfx/libs/*"),
                QStringLiteral("nvidia_vfx.libs/*")};
    else if (program = QStandardPaths::findExecutable(QStringLiteral("unzip")); !program.isEmpty())
        args = {QStringLiteral("-q"), wheel, QStringLiteral("nvvfx/libs/*"), QStringLiteral("nvidia_vfx.libs/*"),
                QStringLiteral("-d"), part};
    else if (program = QStandardPaths::findExecutable(QStringLiteral("python3")); !program.isEmpty())
        args = {QStringLiteral("-I"), QStringLiteral("-c"),
                QStringLiteral("import sys, zipfile\nz = zipfile.ZipFile(sys.argv[1])\n"
                               "z.extractall(sys.argv[2], [n for n in z.namelist() if n.startswith(('nvvfx/libs/', "
                               "'nvidia_vfx.libs/'))])"),
                wheel, part};
    if (program.isEmpty()) {
        QFile::remove(wheel);
        return set(State::Failed, QStringLiteral("没有解压工具 (bsdtar, unzip 或 python3)"));
    }
    m_proc = new QProcess(this);
    m_proc->setProcessChannelMode(QProcess::MergedChannels);
    connect(m_proc, &QProcess::finished, this, [this, wheel, part](int code, QProcess::ExitStatus status) {
        const QString out = QString::fromUtf8(m_proc->readAll()).trimmed().section(u'\n', -1);
        m_proc->deleteLater();
        m_proc = nullptr;
        QFile::remove(wheel);
        for (QDirIterator it(part, QDir::Files, QDirIterator::Subdirectories); it.hasNext();) {
            const QString f = it.next();
            if (!needed(QDir(part).relativeFilePath(f)))
                QFile::remove(f);
        }
        const QString dir = cacheDir();
        QDir(dir).removeRecursively();
        if (status != QProcess::NormalExit || code != 0 || !installed(part) || !QDir().rename(part, dir)) {
            QDir(part).removeRecursively();
            return set(State::Failed, QStringLiteral("解压失败 ") + out);
        }
        check();
    });
    m_proc->start(program, args);
}

void Runtime::check()
{
    if (!m_wanted)
        return;
    const QString lib = libDir(cacheDir());
    m_proc = new QProcess(this);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("NVVSR_LIBDIR"), lib);
    m_proc->setProcessEnvironment(env);
    m_proc->setProcessChannelMode(QProcess::MergedChannels);
    set(State::Checking);
    auto *timeout = new QTimer(m_proc);
    timeout->setSingleShot(true);
    connect(timeout, &QTimer::timeout, m_proc, &QProcess::kill);
    connect(m_proc, &QProcess::finished, this, [this, lib](int code, QProcess::ExitStatus status) {
        const QString out = QString::fromUtf8(m_proc->readAll()).trimmed();
        m_proc->deleteLater();
        m_proc = nullptr;
        if (!m_wanted)
            return;
        if (status == QProcess::NormalExit && code == 0) {
            // libnvvsr in the player reads it when the filter first loads
            qputenv("NVVSR_LIBDIR", lib.toLocal8Bit());
            return set(State::Ready);
        }
        const QString last = out.section(u'\n', -1);
        set(State::Failed, status == QProcess::NormalExit ? (last.isEmpty() ? QStringLiteral("检查未通过") : last)
                                                          : QStringLiteral("检查进程异常退出"));
    });
    // a real effect on a small frame: the driver, the runtime and the model all have to work
    m_proc->start(m_bundle->check, {QStringLiteral("640x360"), QStringLiteral("1280x720"), QStringLiteral("-n"),
                                    QStringLiteral("3"), QStringLiteral("-q"), QStringLiteral("high")});
    timeout->start(kCheckTimeoutMs);
}

} // namespace mitemite::vsr
