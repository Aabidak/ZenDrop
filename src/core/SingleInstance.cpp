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
#include <openssl/crypto.h>
#include <openssl/rand.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

namespace zendrop {

SingleInstance::SingleInstance(QObject* parent) : QObject(parent) {}

SingleInstance::~SingleInstance() {
    if (m_server) {
        m_server->close();
        if (!m_boundSocketName.isEmpty())
            QLocalServer::removeServer(m_boundSocketName);
        if (!m_boundTokenPath.isEmpty())
            QFile::remove(m_boundTokenPath);
        m_server = nullptr;
    }
    if (!m_ipcTokenHex.isEmpty()) {
        OPENSSL_cleanse(m_ipcTokenHex.data(), static_cast<size_t>(m_ipcTokenHex.size()));
        m_ipcTokenHex.clear();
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

QString SingleInstance::tokenFilePath() {
    const QString homeOverride = qEnvironmentVariable("ZENDROP_HOME");
    QString dataDir;
    if (!homeOverride.isEmpty()) {
        dataDir = homeOverride + QStringLiteral("/data");
    } else {
        const QString xdgData = qEnvironmentVariable("XDG_DATA_HOME",
                                                     QDir::homePath() + QStringLiteral("/.local/share"));
        dataDir = xdgData + QStringLiteral("/zendrop");
    }
    return dataDir + QStringLiteral("/ipc.token");
}

namespace {
QByteArray readLocalIpcToken() {
    const QByteArray rawPath = QFile::encodeName(SingleInstance::tokenFilePath());
    const int fd = ::open(rawPath.constData(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0)
        return {};
    struct stat st{};
    if (::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != ::getuid() || st.st_size != 64) {
        ::close(fd);
        return {};
    }
    char buf[64]{};
    const ssize_t n = ::read(fd, buf, sizeof(buf));
    ::close(fd);
    return (n == 64) ? QByteArray(buf, 64) : QByteArray();
}
} // namespace

bool SingleInstance::sendCommand(const QJsonObject& cmd, QJsonObject* responseOut, int timeoutMs) {
    const QByteArray tok = readLocalIpcToken();
    if (tok.size() != 64)
        return false;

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

    QJsonObject authedCmd = cmd;
    authedCmd[QStringLiteral("_ipc_token")] = QString::fromLatin1(tok);
    QByteArray wire = QJsonDocument(authedCmd).toJson(QJsonDocument::Compact);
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

    // Mint 256-bit CSPRNG local IPC authentication token inside 0700 dataDir (0600, O_NOFOLLOW)
    const QString tokPath = tokenFilePath();
    const QString tokParent = tokPath.left(tokPath.lastIndexOf(QLatin1Char('/')));
    QDir().mkpath(tokParent);
    ::chmod(QFile::encodeName(tokParent).constData(), 0700);
    unsigned char rawTok[32]{};
    if (RAND_bytes(rawTok, sizeof(rawTok)) != 1) {
        ::flock(m_lockFd, LOCK_UN);
        ::close(m_lockFd);
        m_lockFd = -1;
        if (errorOut) *errorOut = QStringLiteral("CSPRNG failure generating local IPC token");
        return false;
    }
    m_ipcTokenHex = QByteArray(reinterpret_cast<const char*>(rawTok), sizeof(rawTok)).toHex();
    OPENSSL_cleanse(rawTok, sizeof(rawTok));

    QFile::remove(tokPath);
    const int tfd = ::open(QFile::encodeName(tokPath).constData(),
                           O_CREAT | O_EXCL | O_WRONLY | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (tfd < 0 || ::write(tfd, m_ipcTokenHex.constData(), 64) != 64) {
        if (tfd >= 0) ::close(tfd);
        ::flock(m_lockFd, LOCK_UN);
        ::close(m_lockFd);
        m_lockFd = -1;
        if (errorOut) *errorOut = QStringLiteral("Cannot write local IPC authentication token");
        return false;
    }
    ::fchmod(tfd, 0600);
    ::close(tfd);

    // Lock is exclusively ours -> any existing socket file is guaranteed stale
    const QString sockName = socketName();
    QLocalServer::removeServer(sockName);
    m_server = new QLocalServer(this);
    m_server->setSocketOptions(QLocalServer::UserAccessOption);
    if (!m_server->listen(sockName)) {
        if (errorOut) *errorOut = m_server->errorString();
        m_server->deleteLater();
        m_server = nullptr;
        QFile::remove(tokPath);
        ::flock(m_lockFd, LOCK_UN);
        ::close(m_lockFd);
        m_lockFd = -1;
        return false;
    }
    m_boundSocketName = sockName;
    m_boundTokenPath = tokPath;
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
                const QByteArray peerTok = o.value(QStringLiteral("_ipc_token")).toString().toLatin1();
                if (m_ipcTokenHex.size() != 64 || peerTok.size() != 64 ||
                    CRYPTO_memcmp(peerTok.constData(), m_ipcTokenHex.constData(), 64) != 0) {
                    QJsonObject denied{{QStringLiteral("ok"), false}, {QStringLiteral("error"), QStringLiteral("Unauthorized IPC token")}};
                    client->write(QJsonDocument(denied).toJson(QJsonDocument::Compact) + "\n");
                    client->flush();
                    client->disconnectFromServer();
                    return;
                }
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
