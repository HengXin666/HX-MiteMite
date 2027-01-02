#include "RefineBoard.h"

#include "OfflineRefine.h"

#include <QProcessEnvironment>
#include <QStandardPaths>
#include <QTimer>

#include <memory>

namespace mitemite {

namespace {

QProcessEnvironment childEnvironment()
{
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    for (const char *var : {"PYTHONHOME", "PYTHONPATH", "PYTHONNOUSERSITE"})
        env.remove(QString::fromLatin1(var));
    return env;
}

} // namespace

RefineBoard::RefineBoard(QObject *parent)
    : QObject(parent)
    , m_program(OfflineRefine::findProgram())
{
}

RefineBoard::~RefineBoard()
{
    m_queue.clear();
    if (m_current) {
        m_current->disconnect(this);
        m_current->kill();
        m_current->waitForFinished(1000);
    }
}

void RefineBoard::setProgram(const QString &program)
{
    if (program == m_program)
        return;
    m_program = program;
    emit programChanged();
}

void RefineBoard::call(const QString &tag, const QStringList &args, int timeoutMs)
{
    if (!available()) {
        // after the caller's own code, as a real answer would be
        QTimer::singleShot(0, this, [this, tag] { emit finished(tag, false, {}, QStringLiteral("没装 hx-refine")); });
        return;
    }
    m_queue.enqueue({tag, args, timeoutMs});
    if (!m_current)
        next();
}

void RefineBoard::next()
{
    if (m_queue.isEmpty()) {
        emit busyChanged();
        return;
    }
    const Pending job = m_queue.dequeue();
    auto *p = new QProcess(this);
    const bool wasBusy = busy();
    m_current = p;
    if (!wasBusy)
        emit busyChanged();
    p->setProcessEnvironment(childEnvironment());
    struct Out
    {
        QByteArray all;
        qsizetype lineStart = 0;
    };
    auto out = std::make_shared<Out>();
    connect(p, &QProcess::readyReadStandardOutput, this, [this, p, out, tag = job.tag] {
        out->all.append(p->readAllStandardOutput());
        qsizetype nl;
        while ((nl = out->all.indexOf('\n', out->lineStart)) >= 0) {
            emit line(tag, QString::fromUtf8(out->all.mid(out->lineStart, nl - out->lineStart)));
            out->lineStart = nl + 1;
        }
    });
    if (job.timeoutMs > 0) {
        auto *timeout = new QTimer(p);
        timeout->setSingleShot(true);
        connect(timeout, &QTimer::timeout, p, [p] { p->kill(); });
        timeout->start(job.timeoutMs);
    }
    auto done = [this, p, out, tag = job.tag](bool ok, const QString &err) {
        if (m_current != p)
            return;
        out->all.append(p->readAllStandardOutput());
        m_current = nullptr;
        p->deleteLater();
        emit finished(tag, ok, QString::fromUtf8(out->all), err);
        next();
    };
    connect(p, &QProcess::finished, this, [p, done](int code, QProcess::ExitStatus status) {
        const QString err = QString::fromUtf8(p->readAllStandardError()).trimmed().section(u'\n', -1);
        done(status == QProcess::NormalExit && code == 0, status == QProcess::NormalExit ? err : QStringLiteral("hx-refine 超时或崩溃"));
    });
    connect(p, &QProcess::errorOccurred, this, [done](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            done(false, QStringLiteral("hx-refine 启动不了"));
    });
    p->start(m_program, job.args);
}

void RefineBoard::startRunner()
{
    if (!available())
        return;
    QProcess runner;
    runner.setProcessEnvironment(childEnvironment());
    const QString nice = QStandardPaths::findExecutable(QStringLiteral("nice"));
    if (nice.isEmpty()) {
        runner.setProgram(m_program);
        runner.setArguments({QStringLiteral("run"), QStringLiteral("--wait")});
    } else {
        runner.setProgram(nice);
        runner.setArguments({QStringLiteral("-n"), QStringLiteral("19"), m_program, QStringLiteral("run"), QStringLiteral("--wait")});
    }
    runner.setStandardOutputFile(QProcess::nullDevice());
    runner.setStandardErrorFile(QProcess::nullDevice());
    runner.startDetached();
}

} // namespace mitemite
