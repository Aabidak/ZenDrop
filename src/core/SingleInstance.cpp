#include "SingleInstance.h"

#include <QCryptographicHash>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalSocket>
#include <unistd.h>

namespace zendrop {

SingleInstance::SingleInstance(QObject* parent) : QObject(parent) {}

SingleInstance::~SingleInstance() {
    if (m_server) {
        m_server->close();
        QLocalServer::removeServer(socketName());
    }
}

QString SingleInstance::socketName() {
    const QString homeOverride = qEnvironmentVariable("ZENDROP_HOME");
    if (!homeOverride.isEmpty()) {
        const QByteArray h = QCryptographicHash::hash(homeOverride.toUtf8(), QCryptographicHash::Sha256).toHex().left(12);
        return QStringLiteral("zendrop-%1-%2").arg(::getuid()).arg(QString::fromLatin1(h));
    }
    return QStringLiteral("zendrop-%1").arg(::getuid());
}

bool SingleInstance::sendCommand(const QJsonObject& cmd, QJsonObject* responseOut, int timeoutMs) {
    QLocalSocket sock;
    sock.connectToServer(socketName());
    if (!sock.waitForConnected(timeoutMs))
        return false;

    QByteArray wire = QJsonDocument(cmd).toJson(QJsonDocument::Compact);
    wire.append('\n');
    sock.write(wire);
    sock.flush();
    if (!sock.waitForBytesWritten(timeoutMs))
        return false;

    if (sock.waitForReadyRead(timeoutMs)) {
        const QJsonDocument doc = QJsonDocument::fromJson(sock.readAll());
        if (responseOut && doc.isObject())
            *responseOut = doc.object();
    }
    sock.disconnectFromServer();
    return true;
}

bool SingleInstance::startListening(QString* errorOut) {
    // Probe if an active instance already owns the socket
    QJsonObject probeResp;
    if (sendCommand(QJsonObject{{QStringLiteral("action"), QStringLiteral("ping")}}, &probeResp, 200)) {
        if (errorOut) *errorOut = QStringLiteral("Another ZenDrop instance is already running");
        return false;
    }

    QLocalServer::removeServer(socketName());
    m_server = new QLocalServer(this);
    m_server->setSocketOptions(QLocalServer::UserAccessOption);
    if (!m_server->listen(socketName())) {
        if (errorOut) *errorOut = m_server->errorString();
        return false;
    }
    connect(m_server, &QLocalServer::newConnection, this, &SingleInstance::onNewConnection);
    return true;
}

void SingleInstance::onNewConnection() {
    while (QLocalSocket* client = m_server->nextPendingConnection()) {
        connect(client, &QLocalSocket::readyRead, this, [this, client]() {
            const QByteArray raw = client->readAll().trimmed();
            if (raw.isEmpty()) return;
            const QJsonDocument doc = QJsonDocument::fromJson(raw);
            QJsonObject reply{{QStringLiteral("ok"), true}};
            if (doc.isObject()) {
                const QJsonObject o = doc.object();
                const QString action = o.value(QStringLiteral("action")).toString();
                if (action == QLatin1String("ping")) {
                    reply[QStringLiteral("pong")] = true;
                } else if (action == QLatin1String("activate")) {
                    emit activateRequested();
                } else if (action == QLatin1String("send")) {
                    QStringList paths;
                    for (const QJsonValue& v : o.value(QStringLiteral("paths")).toArray()) {
                        const QString p = v.toString();
                        if (!p.isEmpty()) paths.append(p);
                    }
                    if (!paths.isEmpty())
                        emit sendFilesRequested(paths);
                    emit activateRequested();
                } else if (action == QLatin1String("status") && m_statusProvider) {
                    reply = m_statusProvider();
                }
            }
            client->write(QJsonDocument(reply).toJson(QJsonDocument::Compact) + "\n");
            client->flush();
            client->disconnectFromServer();
        });
        connect(client, &QLocalSocket::disconnected, client, &QLocalSocket::deleteLater);
    }
}

} // namespace zendrop
