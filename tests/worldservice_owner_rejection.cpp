// Single-owner rejection over a real session bus.
//
// The service is a session-bus single-owner authority: a second process that
// tries to own org.nachotek.GalacticChaos.WorldService must refuse to start,
// say why, and exit non-zero — while the first owner keeps serving. This
// closes the "single-owner rejection path has no test" residual in the
// compliance matrix (S-08).
//
// Invoked by CTest as:
//   dbus-run-session -- env WORLDSERVICE=<built service> worldservice-owner-rejection
//
// The bus is disposable (dbus-run-session), so nothing here can disturb the
// live session.
#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDBusReply>
#include <QDBusVariant>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QProcess>
#include <QString>
#include <QThread>

#include <cstdio>

namespace {

constexpr auto kService = "org.nachotek.GalacticChaos.WorldService";
constexpr auto kPath = "/org/nachotek/GalacticChaos/World";
constexpr auto kInterface = "org.nachotek.GalacticChaos.World1";

int g_failures = 0;

void check(bool condition, const QString &what)
{
    std::printf("%s  %s\n", condition ? "PASS" : "FAIL", what.toLocal8Bit().constData());
    if (!condition) {
        ++g_failures;
    }
}

bool hasOwner()
{
    QDBusConnectionInterface *iface = QDBusConnection::sessionBus().interface();
    if (!iface) {
        return false;
    }
    const QDBusReply<bool> reply = iface->isServiceRegistered(QString::fromLatin1(kService));
    return reply.isValid() && reply.value();
}

qint64 ownerPid()
{
    QDBusInterface bus(QStringLiteral("org.freedesktop.DBus"),
                       QStringLiteral("/org/freedesktop/DBus"),
                       QStringLiteral("org.freedesktop.DBus"), QDBusConnection::sessionBus());
    const QDBusReply<uint> reply =
        bus.call(QStringLiteral("GetConnectionUnixProcessID"), QString::fromLatin1(kService));
    return reply.isValid() ? qint64(reply.value()) : -1;
}

bool waitForOwner(int timeoutMs)
{
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        if (hasOwner()) {
            return true;
        }
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return hasOwner();
}

// Read the same published tick that Snapshot reports without repeatedly
// transferring the entire dense World just to check owner liveness.
qulonglong publishedTick()
{
    auto message = QDBusMessage::createMethodCall(
        QString::fromLatin1(kService), QString::fromLatin1(kPath),
        QStringLiteral("org.freedesktop.DBus.Properties"), QStringLiteral("Get"));
    message << QString::fromLatin1(kInterface) << QStringLiteral("tick");
    const QDBusReply<QDBusVariant> reply =
        QDBusConnection::sessionBus().call(message, QDBus::Block, 1000);
    return reply.isValid() ? reply.value().variant().toULongLong() : 0;
}

// True when the service advances its tick within `windowMs` (it is serving,
// not merely holding the name). The very first publish happens at tick 0, so
// the baseline is the first non-zero tick observed.
bool advancesTick(int windowMs)
{
    QElapsedTimer timer;
    timer.start();
    qulonglong baseline = 0;
    while (timer.elapsed() < windowMs) {
        const qulonglong now = publishedTick();
        if (now > 0) {
            if (baseline == 0) {
                baseline = now;
            } else if (now > baseline) {
                return true;
            }
        }
        QThread::msleep(20);
    }
    return false;
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    const QString service = qEnvironmentVariable("WORLDSERVICE");
    if (service.isEmpty()) {
        std::fprintf(stderr, "owner-rejection: WORLDSERVICE is not set\n");
        return 2;
    }

    // Keep tick liveness independent of dense-scene throughput on the runner.
    const QStringList args{QStringLiteral("--default-topology"), QStringLiteral("--seed"),
                           QStringLiteral("4242"), QStringLiteral("--density"),
                           QStringLiteral("12")};

    check(!hasOwner(), QStringLiteral("no WorldService owner on the fresh disposable bus"));

    QProcess first;
    first.setProcessChannelMode(QProcess::MergedChannels);
    first.start(service, args);
    check(first.waitForStarted(5000), QStringLiteral("first service process started"));
    check(waitForOwner(10000), QStringLiteral("first service acquired %1").arg(kService));

    const qint64 firstPid = ownerPid();
    check(firstPid > 0, QStringLiteral("first owner reports a process id"));
    check(advancesTick(3000), QStringLiteral("first owner is serving (published tick advances)"));

    // The load-bearing check: a second service on the same bus must fail.
    QProcess second;
    second.setProcessChannelMode(QProcess::MergedChannels);
    second.start(service, args);
    check(second.waitForStarted(5000), QStringLiteral("second service process started"));

    const bool exited = second.waitForFinished(10000);
    check(exited, QStringLiteral("second service exited instead of running alongside the owner"));

    const int exitCode = second.exitCode();
    const QString output = QString::fromLocal8Bit(second.readAllStandardOutput());
    std::printf("owner-rejection: second exit=%d output=%s\n", exitCode,
                output.trimmed().toLocal8Bit().constData());

    check(exited && exitCode != 0,
          QStringLiteral("second service exited non-zero (got %1)").arg(exitCode));
    check(output.contains(QStringLiteral("already owned")),
          QStringLiteral("second service reported a clear single-owner message"));
    check(output.contains(QString::fromLatin1(kService)),
          QStringLiteral("the message names the contested bus name"));

    // The rejected process must not have disturbed the authority.
    const qint64 pidAfter = ownerPid();
    check(pidAfter == firstPid,
          QStringLiteral("the first owner still holds the name after the rejection"));
    check(advancesTick(3000),
          QStringLiteral("the first owner keeps serving after the rejection"));

    if (hasOwner() && pidAfter > 0) {
        // Disposable session: reap our own child so the bus/script exits.
        first.kill();
        first.waitForFinished(3000);
    }
    return g_failures == 0 ? 0 : 1;
}
