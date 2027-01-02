// RTX VSR: which wheel entries are kept, the size and quality it runs at, the vf entry, the runtime check, and that
// the effect bar reports VSR from `vf` rather than from the shaders
#include "EffectStatus.h"
#include "SuperRes.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtTest>

using namespace mitemite;

class TstSuperRes : public QObject
{
    Q_OBJECT
private slots:
    void keepsOnlyWhatVsrLoads()
    {
        QVERIFY(vsr::needed(QStringLiteral("nvvfx/libs/libnvVFXVideoSuperRes.so")));
        QVERIFY(vsr::needed(QStringLiteral("nvvfx/libs/libnvidia-ngx-vsr.so.1.8.3")));
        QVERIFY(vsr::needed(QStringLiteral("nvidia_vfx.libs/libcudart-256e6409.so.12.9.79")));
        QVERIFY(!vsr::needed(QStringLiteral("nvvfx/libs/libnvVFXVideoFrameGeneration.so")));
        QVERIFY(!vsr::needed(QStringLiteral("nvvfx/libs/libnvVFXTrueHDR.so")));
        QVERIFY(!vsr::needed(QStringLiteral("nvvfx/libs/libnvidia-ngx-truehdr.so.1.2.3")));
        QVERIFY(!vsr::needed(QStringLiteral("nvvfx/_ext.abi3.so")));
        QVERIFY(!vsr::needed(QStringLiteral("nvvfx/libs/")));
    }

    void fitsTheScreen()
    {
        QCOMPARE(vsr::outputSize({1280, 720}, {2560, 1600}, false), QSize(2560, 1440));
        QCOMPARE(vsr::outputSize({1920, 1080}, {3840, 2160}, false), QSize(3840, 2160));
        // at most 4x, and nothing to gain on a screen no larger than the source
        QCOMPARE(vsr::outputSize({480, 270}, {3840, 2160}, false), QSize(1920, 1080));
        QCOMPARE(vsr::outputSize({1920, 1080}, {1920, 1080}, false), QSize(1920, 1080));
        QCOMPARE(vsr::outputSize({3840, 2160}, {2560, 1600}, false), QSize(3840, 2160));
        // a quarter turn fits the source's height to the screen's width
        QCOMPARE(vsr::outputSize({1280, 720}, {2560, 1600}, true), QSize(1600, 900));
        QCOMPARE(vsr::outputSize({}, {2560, 1600}, false), QSize());
    }

    void qualityBySize()
    {
        QCOMPARE(vsr::quality({854, 480}, {1920, 1080}, 30), QStringLiteral("ultra"));
        QCOMPARE(vsr::quality({1280, 720}, {2560, 1440}, 60), QStringLiteral("high"));
        QCOMPARE(vsr::quality({1920, 1080}, {2560, 1440}, 24), QStringLiteral("high"));
        QCOMPARE(vsr::quality({1920, 1080}, {3840, 2160}, 60), QStringLiteral("medium"));
        // not scaled up: the 1x deblur mode
        QCOMPARE(vsr::quality({1920, 1080}, {1920, 1080}, 60), QString::fromLatin1(vsr::kRestore));
        QCOMPARE(vsr::qualityLabel(QStringLiteral("13")), QStringLiteral("去模糊中 1x"));
        QCOMPARE(vsr::qualityLabel(QStringLiteral("high")), QStringLiteral("high"));
    }

    void filterCarriesItsParameters()
    {
        const vsr::Bundle b{QStringLiteral("/a b/superres.vpy"), QStringLiteral("/p/libvsnvvsr.so"), QStringLiteral("/c")};
        const QByteArray vf = vsr::filter(b, {2560, 1440}, QStringLiteral("high"));
        QVERIFY(vf.startsWith(QByteArray(vsr::kLabel) + ":vapoursynth=file=%17%/a b/superres.vpy:"));
        const QByteArray tail = vf.mid(vf.indexOf(":user-data=%") + 12);
        const QByteArray json = tail.mid(tail.indexOf('%') + 1);
        QCOMPARE(tail.left(tail.indexOf('%')).toInt(), json.size());
        const QJsonObject o = QJsonDocument::fromJson(json).object();
        QCOMPARE(o.value(QStringLiteral("width")).toInt(), 2560);
        QCOMPARE(o.value(QStringLiteral("height")).toInt(), 1440);
        QCOMPARE(o.value(QStringLiteral("quality")).toString(), QStringLiteral("high"));
        QCOMPARE(o.value(QStringLiteral("plugin")).toString(), b.plugin);
    }

    void installedNeedsEveryLibrary()
    {
        QTemporaryDir dir;
        QVERIFY(!vsr::installed(dir.path()));
        QDir(dir.path()).mkpath(QStringLiteral("nvvfx/libs"));
        QDir(dir.path()).mkpath(QStringLiteral("nvidia_vfx.libs"));
        for (const char *name : {"libnppc.so.12", "libnppial.so.12", "libnppicc.so.12", "libnppidei.so.12", "libnppif.so.12",
                                 "libnppig.so.12", "libnppim.so.12", "libnppist.so.12", "libnppitc.so.12", "libcudnn.so.9",
                                 "libNVCVImage.so", "libnvngxruntime.so", "libVideoFXLocal.so", "libVideoFX.so",
                                 "libnvVFXVideoSuperRes.so", "libnvidia-ngx-vsr.so.1.8.3"}) {
            QFile f(dir.path() + QStringLiteral("/nvvfx/libs/") + QLatin1String(name));
            QVERIFY(f.open(QIODevice::WriteOnly));
        }
        QVERIFY(!vsr::installed(dir.path())); // no CUDA runtime yet
        QFile rt(dir.path() + QStringLiteral("/nvidia_vfx.libs/libcudart-256e6409.so.12.9.79"));
        QVERIFY(rt.open(QIODevice::WriteOnly));
        QVERIFY(vsr::installed(dir.path()));
        QCOMPARE(vsr::libDir(QStringLiteral("/x")), QStringLiteral("/x/nvvfx/libs:/x/nvidia_vfx.libs"));
    }

    // a test binary has no bundle: turning it on ends in Failed, with GLSL as the answer, and nothing downloaded
    void noBundleFailsWithoutDownloading()
    {
        QTemporaryDir home;
        qputenv("XDG_CACHE_HOME", home.path().toLocal8Bit());
        auto &rt = vsr::Runtime::instance();
        rt.setWanted(true);
        QCOMPARE(rt.state(), vsr::Runtime::State::Failed);
        QVERIFY(rt.status().contains(QStringLiteral("GLSL")));
        QVERIFY(QDir(home.path()).entryList(QDir::AllEntries | QDir::NoDotAndDotDot).isEmpty());
        rt.setWanted(false);
        QCOMPARE(rt.state(), vsr::Runtime::State::Off);
    }

    void effectBarReadsVf()
    {
        effects::Wanted w;
        w.enhance = true;
        w.enhanceVsr = true;
        w.enhanceInfo = QStringLiteral("RTX VSR high");
        effects::Readback r;
        r.loaded = true;
        QCOMPARE(effects::evaluate(w, r).at(1).state, effects::State::Blocked);
        r.vf = QByteArray(vsr::kLabel) + ":vapoursynth=file=x";
        QCOMPARE(effects::evaluate(w, r).at(1).state, effects::State::On);
        QCOMPARE(effects::evaluate(w, r).at(1).text, QStringLiteral("RTX VSR high"));
    }
};

QTEST_GUILESS_MAIN(TstSuperRes)
#include "tst_superres.moc"
