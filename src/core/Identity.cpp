#include "Identity.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <openssl/bn.h>
#include <openssl/err.h>
#include <openssl/pem.h>
#include <openssl/rand.h>
#include <openssl/sha.h>
#include <ctime>
#include <sys/stat.h>

namespace zendrop {

namespace {
QString opensslLastError() {
    unsigned long err = ERR_get_error();
    if (err == 0)
        return QStringLiteral("OpenSSL error");
    char buf[256];
    ERR_error_string_n(err, buf, sizeof(buf));
    return QString::fromLatin1(buf);
}
} // namespace

Identity::~Identity() {
    clear();
}

void Identity::clear() {
    if (m_cert) {
        X509_free(m_cert);
        m_cert = nullptr;
    }
    if (m_pkey) {
        EVP_PKEY_free(m_pkey);
        m_pkey = nullptr;
    }
    m_deviceId.clear();
    m_fingerprint.clear();
}

QString Identity::shortFingerprint() const {
    if (m_fingerprint.size() < 16)
        return m_fingerprint.toUpper();
    const QString s = m_fingerprint.left(16).toUpper();
    return QStringLiteral("%1-%2-%3-%4")
        .arg(s.mid(0, 4), s.mid(4, 4), s.mid(8, 4), s.mid(12, 4));
}

QByteArray Identity::randomBytes(int byteCount) {
    QByteArray out(byteCount, Qt::Uninitialized);
    if (byteCount > 0 && RAND_bytes(reinterpret_cast<unsigned char*>(out.data()), byteCount) != 1) {
        out.clear();
    }
    return out;
}

QString Identity::randomHex(int byteCount) {
    return QString::fromLatin1(randomBytes(byteCount).toHex());
}

QString Identity::computeSpkiFingerprint(X509* cert) {
    if (!cert)
        return {};
    int len = i2d_X509_PUBKEY(X509_get_X509_PUBKEY(cert), nullptr);
    if (len <= 0)
        return {};
    QByteArray der(len, Qt::Uninitialized);
    unsigned char* p = reinterpret_cast<unsigned char*>(der.data());
    if (i2d_X509_PUBKEY(X509_get_X509_PUBKEY(cert), &p) != len)
        return {};

    unsigned char digest[SHA256_DIGEST_LENGTH];
    if (!EVP_Digest(der.constData(), static_cast<size_t>(der.size()),
                    digest, nullptr, EVP_sha256(), nullptr)) {
        return {};
    }
    return QString::fromLatin1(
        QByteArray(reinterpret_cast<const char*>(digest), SHA256_DIGEST_LENGTH).toHex());
}

bool Identity::verifyPeerCertificate(X509* cert, QString* fingerprintOut, QString* errorOut) {
    if (!cert) {
        if (errorOut) *errorOut = QStringLiteral("Missing peer certificate");
        return false;
    }
    // Verify validity period (X509_cmp_time takes non-const time_t* in OpenSSL 3.x and const time_t* in OpenSSL 4.x)
    std::time_t now = std::time(nullptr);
    if (X509_cmp_time(X509_get0_notBefore(cert), &now) >= 0 ||
        X509_cmp_time(X509_get0_notAfter(cert), &now) <= 0) {
        if (errorOut) *errorOut = QStringLiteral("Peer certificate is expired or not yet valid");
        return false;
    }

    EVP_PKEY* pub = X509_get0_pubkey(cert);
    if (!pub) {
        if (errorOut) *errorOut = QStringLiteral("Peer certificate has no public key");
        return false;
    }

    // Enforce strong key algorithms/sizes (EC >= 256-bit, Ed25519, or RSA >= 2048-bit)
    const int baseId = EVP_PKEY_base_id(pub);
    const int bits = EVP_PKEY_bits(pub);
    const bool strongKey =
        (baseId == EVP_PKEY_EC && bits >= 256) ||
        (baseId == EVP_PKEY_ED25519) ||
        (baseId == EVP_PKEY_RSA && bits >= 2048);
    if (!strongKey) {
        if (errorOut) *errorOut = QStringLiteral("Weak peer certificate public key rejected");
        return false;
    }

    // Cryptographically verify self-signature on peer device certificate
    if (X509_verify(cert, pub) != 1) {
        if (errorOut) *errorOut = QStringLiteral("Peer certificate signature verification failed");
        return false;
    }

    const QString fp = computeSpkiFingerprint(cert);
    if (fp.size() != 64) {
        if (errorOut) *errorOut = QStringLiteral("Failed to derive peer SPKI fingerprint");
        return false;
    }
    if (fingerprintOut) *fingerprintOut = fp;
    return true;
}

QString Identity::deriveSasCode(const QByteArray& tlsExporterMaterial,
                                const QString& fpA,
                                const QString& fpB) {
    const QString lo = (fpA <= fpB) ? fpA.toLower() : fpB.toLower();
    const QString hi = (fpA <= fpB) ? fpB.toLower() : fpA.toLower();

    QByteArray material;
    material.append("ZenDrop-SAS-v1|");
    material.append(tlsExporterMaterial);
    material.append('|');
    material.append(lo.toUtf8());
    material.append('|');
    material.append(hi.toUtf8());

    unsigned char digest[SHA256_DIGEST_LENGTH];
    EVP_Digest(material.constData(), static_cast<size_t>(material.size()),
               digest, nullptr, EVP_sha256(), nullptr);

    const quint32 num =
        (static_cast<quint32>(digest[0]) << 24) |
        (static_cast<quint32>(digest[1]) << 16) |
        (static_cast<quint32>(digest[2]) << 8) |
        static_cast<quint32>(digest[3]);
    const quint32 code = num % 1000000U;
    return QStringLiteral("%1 %2")
        .arg(code / 1000U, 3, 10, QLatin1Char('0'))
        .arg(code % 1000U, 3, 10, QLatin1Char('0'));
}

bool Identity::loadOrGenerate(const QString& identityDir, QString* errorOut) {
    QDir dir(identityDir);
    if (!dir.exists() && !dir.mkpath(QStringLiteral("."))) {
        if (errorOut) *errorOut = QStringLiteral("Failed to create identity directory");
        return false;
    }
    ::chmod(QFile::encodeName(identityDir).constData(), 0700);

    m_keyPath = dir.filePath(QStringLiteral("device.key"));
    m_certPath = dir.filePath(QStringLiteral("device.crt"));

    if (QFileInfo::exists(m_keyPath) && QFileInfo::exists(m_certPath)) {
        if (loadFromDisk(identityDir, errorOut)) {
            return true;
        }
        clear();
    }
    return generateAndSave(identityDir, errorOut);
}

bool Identity::loadFromDisk(const QString& /*identityDir*/, QString* errorOut) {
    // Enforce strict 0600 permissions on private key
    ::chmod(QFile::encodeName(m_keyPath).constData(), 0600);

    FILE* kf = ::fopen(QFile::encodeName(m_keyPath).constData(), "rb");
    if (!kf) {
        if (errorOut) *errorOut = QStringLiteral("Unable to open device private key");
        return false;
    }
    m_pkey = PEM_read_PrivateKey(kf, nullptr, nullptr, nullptr);
    ::fclose(kf);
    if (!m_pkey) {
        if (errorOut) *errorOut = QStringLiteral("Invalid device private key: ") + opensslLastError();
        return false;
    }

    FILE* cf = ::fopen(QFile::encodeName(m_certPath).constData(), "rb");
    if (!cf) {
        if (errorOut) *errorOut = QStringLiteral("Unable to open device certificate");
        clear();
        return false;
    }
    m_cert = PEM_read_X509(cf, nullptr, nullptr, nullptr);
    ::fclose(cf);
    if (!m_cert) {
        if (errorOut) *errorOut = QStringLiteral("Invalid device certificate: ") + opensslLastError();
        clear();
        return false;
    }

    QString fp;
    if (!verifyPeerCertificate(m_cert, &fp, errorOut)) {
        clear();
        return false;
    }
    if (X509_check_private_key(m_cert, m_pkey) != 1) {
        if (errorOut) *errorOut = QStringLiteral("Certificate does not match private key");
        clear();
        return false;
    }
    m_fingerprint = fp;
    m_deviceId = fp.left(32);
    return true;
}

bool Identity::generateAndSave(const QString& /*identityDir*/, QString* errorOut) {
    clear();

    EVP_PKEY_CTX* pctx = EVP_PKEY_CTX_new_id(EVP_PKEY_EC, nullptr);
    if (!pctx) {
        if (errorOut) *errorOut = opensslLastError();
        return false;
    }
    if (EVP_PKEY_keygen_init(pctx) <= 0 ||
        EVP_PKEY_CTX_set_ec_paramgen_curve_nid(pctx, NID_X9_62_prime256v1) <= 0 ||
        EVP_PKEY_keygen(pctx, &m_pkey) <= 0) {
        EVP_PKEY_CTX_free(pctx);
        if (errorOut) *errorOut = QStringLiteral("ECDSA P-256 key generation failed: ") + opensslLastError();
        return false;
    }
    EVP_PKEY_CTX_free(pctx);

    m_cert = X509_new();
    if (!m_cert) {
        if (errorOut) *errorOut = QStringLiteral("X509 allocation failed: ") + opensslLastError();
        clear();
        return false;
    }
    if (X509_set_version(m_cert, 2) != 1) { // X.509 v3
        if (errorOut) *errorOut = QStringLiteral("X509_set_version failed: ") + opensslLastError();
        clear();
        return false;
    }

    // Random 128-bit positive serial number
    unsigned char serBytes[16];
    if (RAND_bytes(serBytes, sizeof(serBytes)) != 1) {
        if (errorOut) *errorOut = QStringLiteral("CSPRNG failure generating X.509 serial: ") + opensslLastError();
        clear();
        return false;
    }
    serBytes[0] &= 0x7F;
    serBytes[15] |= 0x01; // guarantee non-zero positive serial
    BIGNUM* bn = BN_bin2bn(serBytes, sizeof(serBytes), nullptr);
    if (!bn || !BN_to_ASN1_INTEGER(bn, X509_get_serialNumber(m_cert))) {
        if (bn) BN_free(bn);
        if (errorOut) *errorOut = QStringLiteral("Failed to encode X.509 serial number: ") + opensslLastError();
        clear();
        return false;
    }
    BN_free(bn);

    if (!X509_gmtime_adj(X509_getm_notBefore(m_cert), -300) ||
        !X509_gmtime_adj(X509_getm_notAfter(m_cert), 10L * 365 * 24 * 3600) ||
        X509_set_pubkey(m_cert, m_pkey) != 1) {
        if (errorOut) *errorOut = QStringLiteral("Failed to initialize X.509 validity/pubkey: ") + opensslLastError();
        clear();
        return false;
    }

    // Privacy-first subject CN: does not expose personal username or hostname
    X509_NAME* name = X509_NAME_new();
    if (!name) {
        if (errorOut) *errorOut = QStringLiteral("X509_NAME allocation failed");
        clear();
        return false;
    }
    const bool nameOk =
        X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC,
                                   reinterpret_cast<const unsigned char*>("ZenDrop-Device"), -1, -1, 0) == 1 &&
        X509_set_subject_name(m_cert, name) == 1 &&
        X509_set_issuer_name(m_cert, name) == 1;
    X509_NAME_free(name);
    if (!nameOk) {
        if (errorOut) *errorOut = QStringLiteral("Failed to set X.509 subject/issuer name: ") + opensslLastError();
        clear();
        return false;
    }

    if (X509_sign(m_cert, m_pkey, EVP_sha256()) <= 0) {
        if (errorOut) *errorOut = QStringLiteral("X.509 signing failed: ") + opensslLastError();
        clear();
        return false;
    }

    // Write private key atomically with 0600 permissions before writing bytes
    const QString tmpKey = m_keyPath + QStringLiteral(".tmp");
    {
        mode_t prevUmask = ::umask(0077);
        FILE* kf = ::fopen(QFile::encodeName(tmpKey).constData(), "wb");
        ::umask(prevUmask);
        if (!kf) {
            if (errorOut) *errorOut = QStringLiteral("Failed to write device private key");
            clear();
            return false;
        }
        const bool ok = PEM_write_PrivateKey(kf, m_pkey, nullptr, nullptr, 0, nullptr, nullptr) == 1;
        ::fclose(kf);
        if (!ok) {
            QFile::remove(tmpKey);
            if (errorOut) *errorOut = QStringLiteral("PEM write failed for private key");
            clear();
            return false;
        }
        ::chmod(QFile::encodeName(tmpKey).constData(), 0600);
        if (::rename(QFile::encodeName(tmpKey).constData(), QFile::encodeName(m_keyPath).constData()) != 0) {
            QFile::remove(tmpKey);
            if (errorOut) *errorOut = QStringLiteral("Atomic rename failed for device private key");
            clear();
            return false;
        }
    }

    const QString tmpCert = m_certPath + QStringLiteral(".tmp");
    {
        FILE* cf = ::fopen(QFile::encodeName(tmpCert).constData(), "wb");
        if (!cf) {
            if (errorOut) *errorOut = QStringLiteral("Failed to write device certificate");
            clear();
            return false;
        }
        const bool ok = PEM_write_X509(cf, m_cert) == 1;
        ::fclose(cf);
        if (!ok) {
            QFile::remove(tmpCert);
            if (errorOut) *errorOut = QStringLiteral("PEM write failed for device certificate");
            clear();
            return false;
        }
        ::chmod(QFile::encodeName(tmpCert).constData(), 0644);
        if (::rename(QFile::encodeName(tmpCert).constData(), QFile::encodeName(m_certPath).constData()) != 0) {
            QFile::remove(tmpCert);
            if (errorOut) *errorOut = QStringLiteral("Atomic rename failed for device certificate");
            clear();
            return false;
        }
    }

    m_fingerprint = computeSpkiFingerprint(m_cert);
    m_deviceId = m_fingerprint.left(32);
    return !m_fingerprint.isEmpty();
}

} // namespace zendrop
