#include "SingleInstance.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalSocket>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

namespace zendrop {

SingleInstance::SingleInstance(QObject* parent) : QObject(parent) {}

SingleInstance::~SingleInstance() {
    if (m_server) {
        m_server->close();
        QLocalServer::removeServer(socketName());
        m_server = nullptr;
    }
    if (m_lockFd >= 0) {
        ::flock(m_lockFd, LOCK_UN);
        ::close(m_lockFd);
        m_lockFd = -1;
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

QString SingleInstance::lockFilePath() {
    QString base = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (base.isEmpty() || !QDir(base).exists())
        base = QDir::tempPath();
    return base + QLatin1Char('/') + socketName() + QStringLiteral(".lock");
}

bool SingleInstance::sendCommand(const QJsonObject& cmd, QJsonObject* responseOut, int timeoutMs) {
    QLocalSocket sock;
    sock.connectToServer(socketName());
    QElapsedTimer t;
    t.start();
    while (sock.state() == QLocalSocket::ConnectingState && t.elapsed() < timeoutMs) {
        if (QCoreApplication::instance())
            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        if (sock.waitForConnected(15))
            break;
    }
    if (sock.state() != QLocalSocket::ConnectedState)
        return false;

    QByteArray wire = QJsonDocument(cmd).toJson(QJsonDocument::Compact);
    wire.append('\n');
    sock.write(wire);
    sock.flush();
    while (sock.bytesToWrite() > 0 && t.elapsed() < timeoutMs) {
        if (QCoreApplication::instance())
            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        sock.waitForBytesWritten(15);
    }

    QByteArray replyBuf;
    while (!replyBuf.contains('\n') && t.elapsed() < timeoutMs) {
        if (QCoreApplication::instance())
            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        if (sock.bytesAvailable() > 0 || sock.waitForReadyRead(15))
            replyBuf.append(sock.readAll());
        if (sock.state() != QLocalSocket::ConnectedState && sock.bytesAvailable() == 0)
            break;
    }

    if (!replyBuf.trimmed().isEmpty()) {
        const QJsonDocument doc = QJsonDocument::fromJson(replyBuf.trimmed());
        if (responseOut && doc.isObject())
            *responseOut = doc.object();
    }
    sock.disconnectFromServer();
    return true;
}

bool SingleInstance::startListening(QString* errorOut) {
    if (m_server && m_server->isListening())
        return true;

    // Atomic kernel flock prevents race conditions and protects live sockets from accidental unlink!
    const QByteArray rawLock = QFile::encodeName(lockFilePath());
    const int fd = ::open(rawLock.constData(), O_CREAT | O_RDWR | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) {
        if (errorOut) *errorOut = QStringLiteral("Cannot open single-instance lock file");
        return false;
    }
    ::fchmod(fd, 0600);
    struct stat st{};
    if (::fstat(fd, &st) != 0 || st.st_uid != ::getuid()) {
        ::close(fd);
        if (errorOut) *errorOut = QStringLiteral("Single-instance lock file ownership mismatch");
        return false;
    }
    if (::flock(fd, LOCK_EX | LOCK_NB) != 0) {
        ::close(fd);
        if (errorOut) *errorOut = QStringLiteral("Another ZenDrop instance is already running");
        return false;
    }
    m_lockFd = fd;

    // Lock is exclusively ours -> any existing socket file is guaranteed stale
    QLocalServer::removeServer(socketName());
    m_server = new QLocalServer(this);
    m_server->setSocketOptions(QLocalServer::UserAccessOption);
    if (!m_server->listen(socketName())) {
        if (errorOut) *errorOut = m_server->errorString();
        m_server->deleteLater();
        m_server = nullptr;
        ::flock(m_lockFd, LOCK_UN);
        ::close(m_lockFd);
        m_lockFd = -1;
        return false;
    }
    connect(m_server, &QLocalServer::newConnection, this, &SingleInstance::onNewConnection);
    return true;
}

void SingleInstance::onNewConnection() {
    static constexpr qsizetype kMaxIpcBytes = 65536;
    while (m_server && m_server->hasPendingConnections()) {
        QLocalSocket* client = m_server->nextPendingConnection();
        if (!client) continue;

        // Defense-in-depth (CWE-284): verify peer UNIX credentials match our real UID
        // even if XDG_RUNTIME_DIR fell back to a shared /tmp directory.
        struct ucred cred{};
        socklen_t credLen = sizeof(cred);
        const qintptr sfd = client->socketDescriptor();
        if (sfd < 0 ||
            ::getsockopt(static_cast<int>(sfd), SOL_SOCKET, SO_PEERCRED, &cred, &credLen) != 0 ||
            cred.uid != ::getuid()) {
            client->abort();
            client->deleteLater();
            continue;
        }

        auto buf = std::make_shared<QByteArray>();
        auto handleData = [this, client, buf]() {
            if (client->bytesAvailable() + buf->size() > kMaxIpcBytes) {
                client->abort();
                return;
            }
            buf->append(client->readAll());
            const int nl = buf->indexOf('\n');
            if (nl < 0)
                return;
            const QByteArray raw = buf->left(nl).trimmed();
            buf->clear();
            if (raw.isEmpty()) {
                client->disconnectFromServer();
                return;
            }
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
                } else if (m_customHandler) {
                    reply = m_customHandler(o);
                }
            } else {
                reply[QStringLiteral("ok")] = false;
            }
            client->write(QJsonDocument(reply).toJson(QJsonDocument::Compact) + "\n");
            client->flush();
            client->disconnectFromServer();
        };
        connect(client, &QLocalSocket::readyRead, this, handleData);
        connect(client, &QLocalSocket::disconnected, client, &QLocalSocket::deleteLater);
        if (client->bytesAvailable() > 0)
            handleData();
    }
}

} // namespace zendrop
