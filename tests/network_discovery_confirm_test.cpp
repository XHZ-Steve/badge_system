#include "netclient.h"
#include "netserver.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QHostInfo>
#include <QTextStream>
#include <functional>

namespace {

bool waitUntil(const std::function<bool()> &predicate, int timeoutMs = 4000)
{
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        if (predicate()) return true;
    }
    return predicate();
}

int fail(const QString &msg)
{
    QTextStream(stderr) << "FAILED: " << msg << Qt::endl;
    return 1;
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    constexpr quint16 kTcpPort = 17991;
    constexpr quint16 kDiscPort = 17994;

    // 1. UDP auto-discovery finds running NetServer with port, name, requireConfirm
    {
        NetServer server;
        server.setRequireClientConfirmation(true);
        if (!server.start(kTcpPort, kDiscPort))
            return fail(QStringLiteral("NetServer failed to start on test ports"));

        MasterDiscoveryClient discovery;
        discovery.setDiscoveryPort(kDiscPort);
        QVector<DiscoveredMaster> found;
        QObject::connect(&discovery, &MasterDiscoveryClient::mastersChanged,
                         &discovery, [&](const QVector<DiscoveredMaster> &masters) {
                             found = masters;
                         });
        discovery.start(1000);
        if (!waitUntil([&] { return !found.isEmpty(); }, 3000))
            return fail(QStringLiteral("MasterDiscoveryClient did not discover NetServer"));
        if (found.first().port != kTcpPort)
            return fail(QStringLiteral("Discovered port mismatch"));
        if (!found.first().requireConfirm)
            return fail(QStringLiteral("Discovered requireConfirm flag should be true"));
        if (found.first().name.isEmpty())
            return fail(QStringLiteral("Discovered server name should not be empty"));
        discovery.stop();
        server.stop();
    }

    // 2. Direct connection succeeds immediately when confirmation is disabled
    {
        NetServer server;
        server.setRequireClientConfirmation(false);
        if (!server.start(kTcpPort, 0))
            return fail(QStringLiteral("NetServer direct test failed to start"));
        bool serverConnected = false;
        QObject::connect(&server, &NetServer::slaveConnected, &server,
                         [&](const QString &, const QString &, const QString &) {
                             serverConnected = true;
                         });

        NetClient client;
        client.setServer(QStringLiteral("127.0.0.1"), kTcpPort);
        client.setIdentity(QStringLiteral("s-direct"), QStringLiteral("DirectPC"));
        client.connectToServer();
        if (!waitUntil([&] { return serverConnected && client.isReady(); }, 3000))
            return fail(QStringLiteral("Direct connection did not become ready"));
        client.disconnectFromServer();
        server.stop();
    }

    // 3. Dual-code confirmation: Order A (Client confirms first -> Master approves)
    {
        NetServer server;
        server.setRequireClientConfirmation(true);
        if (!server.start(kTcpPort, 0))
            return fail(QStringLiteral("NetServer confirm A failed to start"));

        QString masterPendingId, masterCode, clientCode;
        bool masterSawClientConfirm = false;
        bool connected = false;
        bool canceled = false;

        QObject::connect(&server, &NetServer::slaveConfirmationRequested, &server,
                         [&](const QString &pid, const QString &, const QString &,
                             const QString &, const QString &code) {
                             masterPendingId = pid;
                             masterCode = code;
                         });
        QObject::connect(&server, &NetServer::slaveConfirmationStateChanged, &server,
                         [&](const QString &pid, bool confirmed) {
                             if (pid == masterPendingId && confirmed) masterSawClientConfirm = true;
                         });
        QObject::connect(&server, &NetServer::slaveConfirmationCanceled, &server,
                         [&](const QString &pid) {
                             if (pid == masterPendingId) canceled = true;
                         });
        QObject::connect(&server, &NetServer::slaveConnected, &server,
                         [&](const QString &, const QString &, const QString &) {
                             connected = true;
                         });

        NetClient client;
        bool cleared = false;
        QObject::connect(&client, &NetClient::confirmationRequired, &client,
                         [&](const QString &code, const QString &) {
                             clientCode = code;
                         });
        QObject::connect(&client, &NetClient::confirmationCleared, &client, [&] {
            cleared = true;
        });

        client.setServer(QStringLiteral("127.0.0.1"), kTcpPort);
        client.setIdentity(QStringLiteral("s-a"), QStringLiteral("ClientA"));
        client.connectToServer();

        if (!waitUntil([&] { return !masterCode.isEmpty() && !clientCode.isEmpty(); }, 3000))
            return fail(QStringLiteral("Both sides did not receive confirmation code (A)"));
        if (masterCode != clientCode || masterCode.length() != 7 || masterCode[3] != QLatin1Char('-'))
            return fail(QStringLiteral("Confirmation code mismatch or bad format: %1 vs %2").arg(masterCode, clientCode));
        if (client.isReady() || connected)
            return fail(QStringLiteral("Client must not be ready before both confirm (A)"));

        client.confirmConnection(clientCode);
        if (!waitUntil([&] { return masterSawClientConfirm; }, 3000))
            return fail(QStringLiteral("Server did not receive client confirmation (A)"));
        if (client.isReady() || connected)
            return fail(QStringLiteral("Client must not be ready before master approves (A)"));

        server.approvePendingSlave(masterPendingId);
        if (!waitUntil([&] { return client.isReady() && connected && cleared && canceled; }, 3000))
            return fail(QStringLiteral("Order A did not finalize welcome cleanly"));
        client.disconnectFromServer();
        server.stop();
    }

    // 4. Dual-code confirmation: Order B (Master approves first -> Client confirms)
    {
        NetServer server;
        server.setRequireClientConfirmation(true);
        if (!server.start(kTcpPort, 0))
            return fail(QStringLiteral("NetServer confirm B failed to start"));

        QString masterPendingId, masterCode, clientCode;
        bool connected = false;
        QObject::connect(&server, &NetServer::slaveConfirmationRequested, &server,
                         [&](const QString &pid, const QString &, const QString &,
                             const QString &, const QString &code) {
                             masterPendingId = pid;
                             masterCode = code;
                         });
        QObject::connect(&server, &NetServer::slaveConnected, &server,
                         [&](const QString &, const QString &, const QString &) {
                             connected = true;
                         });

        NetClient client;
        QObject::connect(&client, &NetClient::confirmationRequired, &client,
                         [&](const QString &code, const QString &) {
                             clientCode = code;
                         });

        client.setServer(QStringLiteral("127.0.0.1"), kTcpPort);
        client.setIdentity(QStringLiteral("s-b"), QStringLiteral("ClientB"));
        client.connectToServer();

        if (!waitUntil([&] { return !masterCode.isEmpty() && !clientCode.isEmpty(); }, 3000))
            return fail(QStringLiteral("Both sides did not receive confirmation code (B)"));

        server.approvePendingSlave(masterPendingId);
        waitUntil([] { return false; }, 120);
        if (client.isReady() || connected)
            return fail(QStringLiteral("Client must not be ready before client confirms (B)"));

        client.confirmConnection(clientCode);
        if (!waitUntil([&] { return client.isReady() && connected; }, 3000))
            return fail(QStringLiteral("Order B did not finalize welcome cleanly"));
        client.disconnectFromServer();
        server.stop();
    }

    // 5. Master rejection stops reconnect and notifies client
    {
        NetServer server;
        server.setRequireClientConfirmation(true);
        if (!server.start(kTcpPort, 0))
            return fail(QStringLiteral("NetServer reject test failed to start"));

        QString masterPendingId;
        QObject::connect(&server, &NetServer::slaveConfirmationRequested, &server,
                         [&](const QString &pid, const QString &, const QString &,
                             const QString &, const QString &) {
                             masterPendingId = pid;
                         });

        NetClient client;
        bool rejected = false;
        QString rejectReason;
        QObject::connect(&client, &NetClient::confirmationRejected, &client,
                         [&](const QString &reason) {
                             rejected = true;
                             rejectReason = reason;
                         });
        client.setServer(QStringLiteral("127.0.0.1"), kTcpPort);
        client.setIdentity(QStringLiteral("s-r"), QStringLiteral("ClientR"));
        client.connectToServer();

        if (!waitUntil([&] { return !masterPendingId.isEmpty(); }, 3000))
            return fail(QStringLiteral("Reject test did not reach pending state"));

        server.rejectPendingSlave(masterPendingId, QStringLiteral("识别码不一致"));
        if (!waitUntil([&] { return rejected; }, 3000))
            return fail(QStringLiteral("Client did not receive rejection"));
        if (rejectReason != QStringLiteral("识别码不一致"))
            return fail(QStringLiteral("Reject reason mismatch: %1").arg(rejectReason));
        if (client.isReconnectScheduled())
            return fail(QStringLiteral("Client should not schedule reconnect after rejection"));
        server.stop();
    }

    // 6. Client disconnect cancels master pending confirmation
    {
        NetServer server;
        server.setRequireClientConfirmation(true);
        if (!server.start(kTcpPort, 0))
            return fail(QStringLiteral("NetServer cancel test failed to start"));

        QString masterPendingId;
        bool canceled = false;
        QObject::connect(&server, &NetServer::slaveConfirmationRequested, &server,
                         [&](const QString &pid, const QString &, const QString &,
                             const QString &, const QString &) {
                             masterPendingId = pid;
                         });
        QObject::connect(&server, &NetServer::slaveConfirmationCanceled, &server,
                         [&](const QString &pid) {
                             if (pid == masterPendingId) canceled = true;
                         });

        NetClient client;
        bool clientSawPending = false;
        QObject::connect(&client, &NetClient::confirmationRequired, &client,
                         [&](const QString &, const QString &) { clientSawPending = true; });
        client.setServer(QStringLiteral("127.0.0.1"), kTcpPort);
        client.setIdentity(QStringLiteral("s-c"), QStringLiteral("ClientC"));
        client.connectToServer();

        if (!waitUntil([&] { return !masterPendingId.isEmpty() && clientSawPending; }, 3000))
            return fail(QStringLiteral("Cancel test did not reach pending state"));

        client.disconnectFromServer();
        if (!waitUntil([&] { return canceled; }, 3000))
            return fail(QStringLiteral("Server did not emit slaveConfirmationCanceled on client disconnect"));
        server.stop();
    }

    QTextStream(stdout) << "PASS: LAN discovery and dual-code confirmation tests passed" << Qt::endl;
    return 0;
}
