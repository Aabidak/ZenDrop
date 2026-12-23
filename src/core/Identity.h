#pragma once

#include <QByteArray>
#include <QString>
#include <openssl/x509.h>
#include <openssl/evp.h>

namespace zendrop {

class Identity {
public:
    Identity() = default;
    ~Identity();

    Identity(const Identity&) = delete;
    Identity& operator=(const Identity&) = delete;

    bool loadOrGenerate(const QString& identityDir, QString* errorOut = nullptr);

    bool isValid() const { return m_pkey != nullptr && m_cert != nullptr; }
    QString deviceId() const { return m_deviceId; }
    QString fingerprint() const { return m_fingerprint; }
    QString shortFingerprint() const;
    QString keyPath() const { return m_keyPath; }
    QString certPath() const { return m_certPath; }

    EVP_PKEY* pkey() const { return m_pkey; }
    X509* cert() const { return m_cert; }

    static QString computeSpkiFingerprint(X509* cert);
    static bool verifyPeerCertificate(X509* cert, QString* fingerprintOut, QString* errorOut = nullptr);
    static QString deriveSasCode(const QByteArray& tlsExporterMaterial,
                                 const QString& fpA,
                                 const QString& fpB);
    static QString randomHex(int byteCount);
    static QByteArray randomBytes(int byteCount);

private:
    bool generateAndSave(const QString& identityDir, QString* errorOut);
    bool loadFromDisk(const QString& identityDir, QString* errorOut);
    void clear();

    EVP_PKEY* m_pkey = nullptr;
    X509* m_cert = nullptr;
    QString m_deviceId;
    QString m_fingerprint;
    QString m_keyPath;
    QString m_certPath;
};

} // namespace zendrop
