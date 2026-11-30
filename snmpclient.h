#ifndef SNMPCLIENT_H
#define SNMPCLIENT_H

#include <QObject>
#include <QVariant>
#include <QMap>
#include <QHash>
#include <QString>
#include <QStringList>
#include <QByteArray>
#include <QDebug>
#include <QMutex>
#include <QCryptographicHash>
#include <QDateTime>

// ============================================================================
// ✅ SNMPv3 user (USM)
// ============================================================================
struct SnmpV3User {
    QString username;
    QString authProtocol;   // "MD5" / "SHA"
    QString authPassword;
    QString privProtocol;   // "AES" (DES пока не поддерживаем)
    QString privPassword;
    QByteArray engineId;    // ✅ если задан — discovery пропускается
    int engineBoots = -1;   // ✅ НОВОЕ: -1 означает "неизвестно, нужно получить"
    int engineTime = -1;    // ✅ НОВОЕ: -1 означает "неизвестно, нужно получить"
    int securityLevel = 1;  // 0=noAuthNoPriv, 1=authNoPriv, 2=authPriv
};

class SnmpClient : public QObject
{
    Q_OBJECT
public:
    explicit SnmpClient(QObject *parent = nullptr);
    ~SnmpClient();

    // === v1/v2c (существующее) ===
    bool get(const QString &ip, int port, const QString &community,
             const QString &oid, QVariant &result, int timeoutMs = 2000);
    bool getNext(const QString &ip, int port, const QString &community,
                 const QString &oid, QString &resultOid, QVariant &result, int timeoutMs = 2000);
    bool set(const QString &ip, int port, const QString &community,
             const QString &oid, const QVariant &value, int asnType, int timeoutMs = 2000);
    bool walk(const QString &ip, int port, const QString &community,
              const QString &baseOid, QMap<QString, QVariant> &results, int timeoutMs = 2000);
    bool getMulti(const QString &ip, int port, const QString &community,
                  const QStringList &oids, QMap<QString, QVariant> &results,
                  int timeoutMs = 2000);

    // === v3 (этап 1+2) ===
    bool getV3(const QString &ip, int port, const SnmpV3User &user,
               const QString &oid, QVariant &result, int timeoutMs = 2000);
    bool getMultiV3(const QString &ip, int port, const SnmpV3User &user,
                    const QStringList &oids, QMap<QString, QVariant> &results,
                    int timeoutMs = 2000);

    QString lastError() const { return m_lastError; }


private:
    // ASN.1
    static constexpr quint8 ASN_INTEGER       = 0x02;
    static constexpr quint8 ASN_OCTET_STRING  = 0x04;
    static constexpr quint8 ASN_NULL          = 0x05;
    static constexpr quint8 ASN_OBJECT_ID     = 0x06;
    static constexpr quint8 ASN_SEQUENCE      = 0x30;

    // SNMP PDU
    static constexpr quint8 SNMP_PDU_GET      = 0xA0;
    static constexpr quint8 SNMP_PDU_GETNEXT  = 0xA1;
    static constexpr quint8 SNMP_PDU_RESPONSE = 0xA2;
    static constexpr quint8 SNMP_PDU_SET      = 0xA3;

    // === v1/v2c кодирование/парсинг (существующее) ===
    QByteArray encodeLength(int length);
    QByteArray encodeInteger(qint32 value);
    QByteArray encodeOctetString(const QByteArray &data);
    QByteArray encodeNull();
    QByteArray encodeOid(const QString &oid);
    QByteArray encodeSequence(const QByteArray &content);
    QByteArray encodeSequenceOf(const QByteArray &content);

    QByteArray buildSnmpPacket(quint8 pduType, int requestId,
                               const QString &community, const QString &oid);
    QByteArray buildSnmpSetPacket(int requestId, const QString &community,
                                  const QString &oid, const QVariant &value, int asnType);

    bool parseSnmpResponse(const QByteArray &response, QString &resultOid,
                           QVariant &result, int &errorStatus);
    bool parseSnmpMultiResponse(const QByteArray &response,
                                QMap<QString, QVariant> &results, int &errorStatus);

    int decodeLength(const QByteArray &data, int &offset);
    qint32 decodeInteger(const QByteArray &data, int &offset, int length);
    QByteArray decodeOctetString(const QByteArray &data, int &offset, int length);
    QString decodeOid(const QByteArray &data, int &offset, int length);

    bool sendAndWait(const QString &ip, int port, const QByteArray &packet,
                     QByteArray &response, int timeoutMs);

    // === v3 (этап 1+2) ===
    struct EngineCache {
        QByteArray engineId;
        int engineBoots = 0;
        int engineTime = 0;
        qint64 lastUpdateMs = 0;
        QByteArray authKey;   // локализованный
        QByteArray privKey;   // локализованный (этап 3)
        bool keysValid = false;
    };

    QHash<QString, EngineCache> m_engineCache;

    bool discoverEngine(const QString &ip, int port, const SnmpV3User &user,
                        EngineCache &cache, int timeoutMs);

    QByteArray localizeKey(const QString &password,
                           const QByteArray &engineId,
                           const QString &authProtocol);

    QByteArray encodeUsmSecurityParams(const QByteArray &engineId,
                                       int engineBoots, int engineTime,
                                       const QString &userName,
                                       const QByteArray &authParams,
                                       const QByteArray &privParams,
                                       int *authPosInUsm = nullptr);   // ✅ новый параметр

    QByteArray buildV3Packet(quint8 pduType, const SnmpV3User &user,
                             const QString &oid,
                             const QByteArray &engineId,
                             int engineBoots, int engineTime,
                             quint8 msgFlags,
                             const QByteArray &authKey,
                             const QByteArray &privKey,     // ✅ добавлено
                             int requestId);

    bool parseV3Response(const QByteArray &response,
                         const SnmpV3User &user,
                         EngineCache &cache,
                         QString &outOid, QVariant &outValue,
                         int &outErrorStatus,
                         bool *isReport = nullptr);   // ✅ новый параметр

    bool parseV3MultiResponse(const QByteArray &response,
                              const SnmpV3User &user,
                              EngineCache &cache,
                              QMap<QString, QVariant> &results,
                              int &errorStatus,
                              bool *isReport = nullptr);   // ✅ новый параметр

    QByteArray computeHmac(const QByteArray &key, const QByteArray &message,
                           QCryptographicHash::Algorithm alg, int blockSize);

    // ✅ Шифрование/расшифровка scopedPDU для authPriv (AES-128 CFB128)
    QByteArray encryptScopedPdu(const QByteArray &plain,
                                const QByteArray &privKey,
                                const QByteArray &iv);
    QByteArray decryptScopedPdu(const QByteArray &cipher,
                                const QByteArray &privKey,
                                const QByteArray &iv);
    QByteArray buildAesIv(int engineBoots, int engineTime, const QByteArray &salt);
    // ✅ DES-CBC (RFC 3414, раздел 8)
    QByteArray encryptScopedPduDes(const QByteArray &plain,
                                    const QByteArray &privKey,
                                    int engineBoots,
                                    QByteArray &salt);
    QByteArray decryptScopedPduDes(const QByteArray &cipher,
                                    const QByteArray &privKey,
                                    int engineBoots,
                                    const QByteArray &salt);
    QByteArray buildDesSalt(int engineBoots);

    int m_requestId;
    QString m_lastError;
    QMutex m_mutex;
};

#endif // SNMPCLIENT_H
