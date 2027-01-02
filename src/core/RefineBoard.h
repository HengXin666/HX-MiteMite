// 离线精修 工具箱: the page's async line to hx-refine (tools/hx-refine). Every call is a QProcess with a timeout;
// the answer comes back as finished(tag, ok, out, err) and the page merges it. No hx-refine: available is false and
// call() answers at once with ok false; nothing here can block or crash the UI
#pragma once

#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QQueue>
#include <QString>
#include <QStringList>

namespace mitemite {

class RefineBoard : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString program READ program WRITE setProgram NOTIFY programChanged)
    Q_PROPERTY(bool available READ available NOTIFY programChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)

public:
    explicit RefineBoard(QObject *parent = nullptr);
    ~RefineBoard() override;

    QString program() const { return m_program; }
    void setProgram(const QString &program);
    bool available() const { return !m_program.isEmpty(); }
    bool busy() const { return !m_current.isNull(); }

    // queued behind the running call; timeoutMs 0: no limit (model downloads)
    Q_INVOKABLE void call(const QString &tag, const QStringList &args, int timeoutMs = kCallTimeoutMs);
    // nice -n 19 hx-refine run --wait, detached (it holds a lock: a second start just exits)
    Q_INVOKABLE void startRunner();

    static constexpr int kCallTimeoutMs = 15000;

signals:
    void programChanged();
    void busyChanged();
    void finished(const QString &tag, bool ok, const QString &out, const QString &err);
    // one stdout line of a running call (install / verify --json progress)
    void line(const QString &tag, const QString &text);

private:
    struct Pending
    {
        QString tag;
        QStringList args;
        int timeoutMs;
    };
    void next();

    QString m_program;
    QQueue<Pending> m_queue;
    QPointer<QProcess> m_current;
};

} // namespace mitemite
