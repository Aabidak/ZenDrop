#pragma once

#include <QJsonObject>
#include <QLocalServer>
#include <QObject>
#include <QString>
#include <functional>

namespace zendrop {

class SingleInstance : public QObject {
    Q_OBJECT
public:
    explicit SingleInstance(QObject* parent = nullptr);
    ~SingleInstance() override;

    static QString socketName();
    static QString lockFilePath();
    static QString tokenFilePath();
    static bool sendCommand(const QJsonObject& cmd, QJsonObject* responseOut = nullptr, int timeoutMs = 800);

    bool startListening(QString* errorOut = nullptr);
    void setStatusProvider(std::function<QJsonObject()> fn) { m_statusProvider = std::move(fn); }
    void setCustomCommandHandler(std::function<QJsonObject(const QJsonObject&)> fn) { m_customHandler = std::move(fn); }

signals:
    void activateRequested();
    void sendFilesRequested(const QStringList& paths);

private slots:
    void onNewConnection();

private:
    int m_lockFd = -1;
    QString m_boundSocketName;
    QString m_boundTokenPath;
    QByteArray m_ipcTokenHex;
    QLocalServer* m_server = nullptr;
    std::function<QJsonObject()> m_statusProvider;
    std::function<QJsonObject(const QJsonObject&)> m_customHandler;
};

} // namespace zendrop
