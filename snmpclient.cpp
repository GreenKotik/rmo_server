#include "snmpclient.h"
#include "qaesencryption.h"
#include <QRandomGenerator>
#include <QUdpSocket>
#include <QHostAddress>
#include <QRegularExpression>  // ✅ Нужен для parseSnmpResponse
#include <QCryptographicHash>   // ✅ добавить
#include <QDateTime>            // ✅ добавить (для lastUpdateMs)

// ============================================================================
// ✅ КОНСТРУКТОР / ДЕСТРУКТОР
// ============================================================================

SnmpClient::SnmpClient(QObject *parent)
    : QObject(parent)
    , m_requestId(1)  // ✅ Инициализируем счётчик запросов
{
    // ✅ Сокет больше не создаётся здесь — он создаётся локально в sendAndWait()
}

SnmpClient::~SnmpClient()
{
    qDebug() << "[SnmpClient] Деструктор вызван";
    // ✅ Ничего очищать не нужно, сокет создается локально
    qDebug() << "[SnmpClient] Деструктор завершён";
}

// ============================================================================
// ✅ SNMP GET запрос
// ============================================================================
bool SnmpClient::get(const QString &ip, int port, const QString &community,
                     const QString &oid, QVariant &result, int timeoutMs)
{
    QByteArray packet = buildSnmpPacket(SNMP_PDU_GET, m_requestId++,
                                        community, oid);
    QByteArray response;
    if (!sendAndWait(ip, port, packet, response, timeoutMs)) {
        m_lastError = "Ошибка отправки/приёма SNMP GET запроса";
        qWarning() << "[SnmpClient] GET:" << m_lastError << "для OID:" << oid;
        return false;
    }

    QString resultOid;
    int errorStatus = 0;
    if (!parseSnmpResponse(response, resultOid, result, errorStatus)) {
        m_lastError = "Ошибка парсинга SNMP ответа";
        qWarning() << "[SnmpClient] GET:" << m_lastError;
        return false;
    }

    if (errorStatus != 0) {
        m_lastError = QString("SNMP errorStatus = %1 (OID не найден или недоступен)").arg(errorStatus);
        qWarning() << "[SnmpClient] GET:" << m_lastError << "для OID:" << oid;
        return false;
    }

    m_lastError.clear();
    return true;
}

// ============================================================================
// ✅ SNMP GETNEXT запрос
// ============================================================================
bool SnmpClient::getNext(const QString &ip, int port, const QString &community,
                         const QString &oid, QString &resultOid, QVariant &result, int timeoutMs)
{
    QByteArray packet = buildSnmpPacket(SNMP_PDU_GETNEXT, m_requestId++,
                                        community, oid);
    QByteArray response;
    if (!sendAndWait(ip, port, packet, response, timeoutMs)) {
        m_lastError = "Ошибка отправки/приёма SNMP GETNEXT запроса";
        qWarning() << "[SnmpClient] GETNEXT:" << m_lastError << "для OID:" << oid;
        return false;
    }

    int errorStatus = 0;
    if (!parseSnmpResponse(response, resultOid, result, errorStatus)) {
        m_lastError = "Ошибка парсинга SNMP ответа";
        qWarning() << "[SnmpClient] GETNEXT:" << m_lastError;
        return false;
    }

    if (errorStatus != 0) {
        m_lastError = QString("SNMP errorStatus = %1").arg(errorStatus);
        qWarning() << "[SnmpClient] GETNEXT:" << m_lastError << "для OID:" << oid;
        return false;
    }

    m_lastError.clear();
    return true;
}

// ============================================================================
// ✅ SNMP SET запрос (для команд управления)
// ============================================================================
bool SnmpClient::set(const QString &ip, int port, const QString &community,
                     const QString &oid, const QVariant &value, int asnType, int timeoutMs)
{
    QByteArray packet = buildSnmpSetPacket(m_requestId++, community, oid, value, asnType);
    QByteArray response;
    if (!sendAndWait(ip, port, packet, response, timeoutMs)) {
        m_lastError = "Ошибка отправки/приёма SNMP SET запроса";
        qWarning() << "[SnmpClient] SET:" << m_lastError << "для OID:" << oid;
        return false;
    }

    QString resultOid;
    QVariant result;
    int errorStatus = 0;
    if (!parseSnmpResponse(response, resultOid, result, errorStatus)) {
        m_lastError = "Ошибка парсинга SNMP ответа";
        qWarning() << "[SnmpClient] SET:" << m_lastError;
        return false;
    }

    if (errorStatus != 0) {
        m_lastError = QString("SNMP errorStatus = %1 (запись запрещена или OID недоступен)").arg(errorStatus);
        qWarning() << "[SnmpClient] SET:" << m_lastError << "для OID:" << oid;
        return false;
    }

    m_lastError.clear();
    return true;
}

// ============================================================================
// ✅ SNMP WALK (обход дерева)
// ============================================================================
bool SnmpClient::walk(const QString &ip, int port, const QString &community,
                      const QString &baseOid, QMap<QString, QVariant> &results, int timeoutMs)
{
    QString currentOid = baseOid;
    int maxIterations = 1000; // Защита от бесконечного цикла

    while (maxIterations-- > 0) {
        QString resultOid;
        QVariant result;
        if (!getNext(ip, port, community, currentOid, resultOid, result, timeoutMs)) {
            break;
        }

        // Проверяем, что результат всё ещё под базовым OID
        if (!resultOid.startsWith(baseOid)) {
            break;
        }

        results[resultOid] = result;
        currentOid = resultOid;
    }

    return !results.isEmpty();
}

// ============================================================================
// ✅ КОДИРОВАНИЕ ДЛИНЫ (ASN.1/BER)
// ============================================================================
QByteArray SnmpClient::encodeLength(int length)
{
    QByteArray result;
    if (length < 128) {
        result.append(static_cast<char>(length));
    } else if (length < 256) {
        result.append(static_cast<char>(0x81));
        result.append(static_cast<char>(length));
    } else {
        result.append(static_cast<char>(0x82));
        result.append(static_cast<char>((length >> 8) & 0xFF));
        result.append(static_cast<char>(length & 0xFF));
    }
    return result;
}

// ============================================================================
// ✅ КОДИРОВАНИЕ INTEGER
// ============================================================================
QByteArray SnmpClient::encodeInteger(qint32 value)
{
    QByteArray result;
    result.append(static_cast<char>(ASN_INTEGER));

    QByteArray temp;
    if (value == 0) {
        temp.append(static_cast<char>(0));
    } else {
        qint32 v = value;
        while (v != 0 && v != -1) {
            temp.prepend(static_cast<char>(v & 0xFF));
            v >>= 8;
        }
        if (!temp.isEmpty()) {
            if ((temp[0] & 0x80) && value >= 0) {
                temp.prepend(static_cast<char>(0x00));
            } else if (!(temp[0] & 0x80) && value < 0) {
                temp.prepend(static_cast<char>(0xFF));
            }
        }
    }

    result.append(encodeLength(temp.size()));
    result.append(temp);
    return result;
}

// ============================================================================
// ✅ КОДИРОВАНИЕ OCTET STRING
// ============================================================================
QByteArray SnmpClient::encodeOctetString(const QByteArray &data)
{
    QByteArray result;
    result.append(static_cast<char>(ASN_OCTET_STRING));
    result.append(encodeLength(data.size()));
    result.append(data);
    return result;
}

// ============================================================================
// ✅ КОДИРОВАНИЕ NULL
// ============================================================================
QByteArray SnmpClient::encodeNull()
{
    QByteArray result;
    result.append(static_cast<char>(ASN_NULL));
    result.append(static_cast<char>(0));
    return result;
}

// ============================================================================
// ✅ КОДИРОВАНИЕ OID
// ============================================================================
QByteArray SnmpClient::encodeOid(const QString &oid)
{
    QStringList parts = oid.split('.', Qt::SkipEmptyParts);
    if (parts.size() < 2) return QByteArray();

    QByteArray encoded;

    // Первые два компонента кодируются как first*40 + second
    int first = parts[0].toInt();
    int second = parts[1].toInt();
    encoded.append(static_cast<char>(first * 40 + second));

    // Остальные компоненты — base-128 кодирование
    for (int i = 2; i < parts.size(); ++i) {
        int value = parts[i].toInt();
        if (value < 128) {
            encoded.append(static_cast<char>(value));
        } else {
            QByteArray temp;
            temp.prepend(static_cast<char>(value & 0x7F));
            value >>= 7;
            while (value > 0) {
                temp.prepend(static_cast<char>((value & 0x7F) | 0x80));
                value >>= 7;
            }
            encoded.append(temp);
        }
    }

    QByteArray result;
    result.append(static_cast<char>(ASN_OBJECT_ID));
    result.append(encodeLength(encoded.size()));
    result.append(encoded);
    return result;
}

// ============================================================================
// ✅ КОДИРОВАНИЕ SEQUENCE
// ============================================================================
QByteArray SnmpClient::encodeSequence(const QByteArray &content)
{
    QByteArray result;
    result.append(static_cast<char>(ASN_SEQUENCE));
    result.append(encodeLength(content.size()));
    result.append(content);
    return result;
}

QByteArray SnmpClient::encodeSequenceOf(const QByteArray &content)
{
    return encodeSequence(content);
}

// ============================================================================
// ✅ СБОРКА SNMP ПАКЕТА (GET/GETNEXT)
// ============================================================================
QByteArray SnmpClient::buildSnmpPacket(quint8 pduType, int requestId,
                                       const QString &community,
                                       const QString &oid)
{
    QByteArray version = encodeInteger(0);  // SNMPv1
    QByteArray comm = encodeOctetString(community.toUtf8());
    QByteArray reqId = encodeInteger(requestId);
    QByteArray errorStatus = encodeInteger(0);
    QByteArray errorIndex = encodeInteger(0);

    QByteArray varBindOid = encodeOid(oid);
    QByteArray varBindValue = encodeNull();
    QByteArray varBind = encodeSequence(varBindOid + varBindValue);
    QByteArray varBindList = encodeSequenceOf(varBind);

    QByteArray pduContent = reqId + errorStatus + errorIndex + varBindList;
    QByteArray pdu;
    pdu.append(static_cast<char>(pduType));
    pdu.append(encodeLength(pduContent.size()));
    pdu.append(pduContent);

    return encodeSequence(version + comm + pdu);
}

// ============================================================================
// ✅ СБОРКА SNMP SET ПАКЕТА
// ============================================================================
QByteArray SnmpClient::buildSnmpSetPacket(int requestId, const QString &community,
                                          const QString &oid, const QVariant &value, int asnType)
{
    QByteArray version = encodeInteger(0);
    QByteArray comm = encodeOctetString(community.toUtf8());
    QByteArray reqId = encodeInteger(requestId);
    QByteArray errorStatus = encodeInteger(0);
    QByteArray errorIndex = encodeInteger(0);

    QByteArray varBindOid = encodeOid(oid);
    QByteArray varBindValue;

    if (asnType == ASN_INTEGER) {
        varBindValue = encodeInteger(value.toInt());
    } else if (asnType == ASN_OCTET_STRING) {
        varBindValue = encodeOctetString(value.toString().toUtf8());
    } else {
        varBindValue = encodeNull();
    }

    QByteArray varBind = encodeSequence(varBindOid + varBindValue);
    QByteArray varBindList = encodeSequenceOf(varBind);

    QByteArray pduContent = reqId + errorStatus + errorIndex + varBindList;
    QByteArray pdu;
    pdu.append(static_cast<char>(SNMP_PDU_SET));
    pdu.append(encodeLength(pduContent.size()));
    pdu.append(pduContent);

    return encodeSequence(version + comm + pdu);
}

// ============================================================================
// ✅ ОТПРАВКА И ОЖИДАНИЕ ОТВЕТА (ПОТОКОБЕЗОПАСНАЯ ВЕРСИЯ)
// ============================================================================
bool SnmpClient::sendAndWait(const QString &ip, int port, const QByteArray &packet,
                             QByteArray &response, int timeoutMs)
{
    QMutexLocker locker(&m_mutex);

    // ✅ КРИТИЧЕСКИ ВАЖНО: Создаём сокет ЛОКАЛЬНО на стеке!
    // Это гарантирует, что сокет принадлежит текущему рабочему потоку (PollChain),
    // а не главному потоку, что полностью устраняет предупреждение Qt.
    QUdpSocket socket;

    // Привязываем сокет к любому свободному порту
    if (!socket.bind()) {
        m_lastError = "Не удалось привязать сокет";
        qWarning() << "[SnmpClient]" << m_lastError;
        return false;
    }

    // Отправляем пакет
    qint64 bytesSent = socket.writeDatagram(packet, QHostAddress(ip), quint16(port));
    if (bytesSent != packet.size()) {
        m_lastError = "Ошибка отправки пакета";
        qWarning() << "[SnmpClient]" << m_lastError;
        return false;
    }

    // Ожидаем ответ с таймаутом
    if (!socket.waitForReadyRead(timeoutMs)) {
        m_lastError = "Таймаут ожидания ответа от " + ip;
        qWarning() << "[SnmpClient]" << m_lastError;
        return false;
    }

    // Читаем ответ
    if (socket.hasPendingDatagrams()) {
        response.resize(socket.pendingDatagramSize());
        socket.readDatagram(response.data(), response.size());
        m_lastError.clear();  // Успех, очищаем ошибку
        return true;
    }

    m_lastError = "Нет доступных дейтаграмм после таймаута";
    qWarning() << "[SnmpClient]" << m_lastError;
    return false;
}

// ============================================================================
// ✅ ДЕКОДИРОВАНИЕ ДЛИНЫ
// ============================================================================
int SnmpClient::decodeLength(const QByteArray &data, int &offset)
{
    if (offset >= data.size()) return 0;

    quint8 firstByte = static_cast<quint8>(data[offset++]);
    if (firstByte < 128) {
        return firstByte;
    } else if (firstByte == 0x81) {
        if (offset >= data.size()) return 0;
        return static_cast<quint8>(data[offset++]);
    } else if (firstByte == 0x82) {
        if (offset + 1 >= data.size()) return 0;
        int length = (static_cast<quint8>(data[offset]) << 8) |
                     static_cast<quint8>(data[offset + 1]);
        offset += 2;
        return length;
    }
    return 0;
}

// ============================================================================
// ✅ ДЕКОДИРОВАНИЕ INTEGER
// ============================================================================
qint32 SnmpClient::decodeInteger(const QByteArray &data, int &offset, int length)
{
    qint32 value = 0;
    for (int i = 0; i < length; ++i) {
        value = (value << 8) | static_cast<quint8>(data[offset++]);
    }

    // Знаковое расширение
    if (length > 0 && (data[offset - length] & 0x80)) {
        qint32 mask = ~((1 << (length * 8)) - 1);
        value |= mask;
    }

    return value;
}

// ============================================================================
// ✅ ДЕКОДИРОВАНИЕ OCTET STRING
// ============================================================================
QByteArray SnmpClient::decodeOctetString(const QByteArray &data, int &offset, int length)
{
    QByteArray result = data.mid(offset, length);
    offset += length;
    return result;
}

// ============================================================================
// ✅ ДЕКОДИРОВАНИЕ OID
// ============================================================================
QString SnmpClient::decodeOid(const QByteArray &data, int &offset, int length)
{
    if (length <= 0) return QString();

    QStringList parts;
    int endOffset = offset + length;

    // Первый байт: first*40 + second
    quint8 firstByte = static_cast<quint8>(data[offset++]);
    parts << QString::number(firstByte / 40);
    parts << QString::number(firstByte % 40);

    // Остальные компоненты
    while (offset < endOffset) {
        int value = 0;
        bool moreBytes = true;
        while (moreBytes && offset < endOffset) {
            quint8 byte = static_cast<quint8>(data[offset++]);
            value = (value << 7) | (byte & 0x7F);
            moreBytes = (byte & 0x80) != 0;
        }
        parts << QString::number(value);
    }

    return parts.join(".");
}

// ============================================================================
// ✅ ПАРСИНГ SNMP ОТВЕТА
// ============================================================================
bool SnmpClient::parseSnmpResponse(const QByteArray &response,
                                   QString &resultOid,
                                   QVariant &result,
                                   int &errorStatus)
{
    if (response.size() < 10) {
        qWarning() << "[SnmpClient] Ответ слишком короткий";
        return false;
    }

    int offset = 0;

    // 1. SEQUENCE (весь пакет)
    if (static_cast<quint8>(response[offset++]) != ASN_SEQUENCE) {
        qWarning() << "[SnmpClient] Ожидается SEQUENCE";
        return false;
    }
    int totalLen = decodeLength(response, offset);
    Q_UNUSED(totalLen);

    // 2. Version (INTEGER)
    if (static_cast<quint8>(response[offset++]) != ASN_INTEGER) {
        qWarning() << "[SnmpClient] Ожидается INTEGER (version)";
        return false;
    }
    int versionLen = decodeLength(response, offset);
    offset += versionLen;

    // 3. Community (OCTET STRING)
    if (static_cast<quint8>(response[offset++]) != ASN_OCTET_STRING) {
        qWarning() << "[SnmpClient] Ожидается OCTET STRING (community)";
        return false;
    }
    int commLen = decodeLength(response, offset);
    offset += commLen;

    // 4. PDU (RESPONSE = 0xA2)
    quint8 pduType = static_cast<quint8>(response[offset++]);
    if (pduType != SNMP_PDU_RESPONSE) {
        qWarning() << "[SnmpClient] Ожидается RESPONSE PDU, получено" << QString::number(pduType, 16);
        return false;
    }
    int pduLen = decodeLength(response, offset);
    Q_UNUSED(pduLen);

    // 5. Request ID (INTEGER)
    if (static_cast<quint8>(response[offset++]) != ASN_INTEGER) {
        qWarning() << "[SnmpClient] Ожидается INTEGER (request-id)";
        return false;
    }
    int reqIdLen = decodeLength(response, offset);
    offset += reqIdLen;

    // 6. Error Status (INTEGER)
    if (static_cast<quint8>(response[offset++]) != ASN_INTEGER) {
        qWarning() << "[SnmpClient] Ожидается INTEGER (error-status)";
        return false;
    }
    int errStatusLen = decodeLength(response, offset);
    errorStatus = decodeInteger(response, offset, errStatusLen);

    // 7. Error Index (INTEGER)
    if (static_cast<quint8>(response[offset++]) != ASN_INTEGER) {
        qWarning() << "[SnmpClient] Ожидается INTEGER (error-index)";
        return false;
    }
    int errIndexLen = decodeLength(response, offset);
    offset += errIndexLen;

    // 8. Variable Bindings (SEQUENCE OF)
    if (static_cast<quint8>(response[offset++]) != ASN_SEQUENCE) {
        qWarning() << "[SnmpClient] Ожидается SEQUENCE (var-bind-list)";
        return false;
    }
    int varBindListLen = decodeLength(response, offset);
    Q_UNUSED(varBindListLen);

    // 9. Variable Binding (SEQUENCE)
    if (static_cast<quint8>(response[offset++]) != ASN_SEQUENCE) {
        qWarning() << "[SnmpClient] Ожидается SEQUENCE (var-bind)";
        return false;
    }
    int varBindLen = decodeLength(response, offset);
    Q_UNUSED(varBindLen);

    // 10. OID
    if (static_cast<quint8>(response[offset++]) != ASN_OBJECT_ID) {
        qWarning() << "[SnmpClient] Ожидается OID";
        return false;
    }
    int oidLen = decodeLength(response, offset);
    resultOid = decodeOid(response, offset, oidLen);

    // 11. Value
    quint8 valueType = static_cast<quint8>(response[offset++]);
    int valueLen = decodeLength(response, offset);

    switch (valueType) {
        case ASN_INTEGER: {
            qint32 intValue = decodeInteger(response, offset, valueLen);
            result = intValue;
            break;
        }
        case ASN_OCTET_STRING: {
            QByteArray strData = decodeOctetString(response, offset, valueLen);
            QString strValue = QString::fromUtf8(strData);
            bool ok;
            double dVal = strValue.toDouble(&ok);
            QRegularExpression numRegex("^[0-9.\\-]+$");
            if (ok && numRegex.match(strValue).hasMatch()) {
                result = dVal;
            } else {
                result = strValue;
            }
            break;
        }
        case ASN_NULL: {
            result = QVariant();
            offset += valueLen;
            break;
        }
        case ASN_OBJECT_ID: {
            result = decodeOid(response, offset, valueLen);
            break;
        }
        default:
            qWarning() << "[SnmpClient] Неизвестный тип значения:" << QString::number(valueType, 16);
            result = QVariant();
            offset += valueLen;
            break;
    }

    return true;
}

// ============================================================================
// ✅ SNMP GET MULTI: несколько OID в одном запросе
// ============================================================================
bool SnmpClient::getMulti(const QString &ip, int port, const QString &community,
                          const QStringList &oids, QMap<QString, QVariant> &results,
                          int timeoutMs)
{
    results.clear();

    if (oids.isEmpty()) {
        m_lastError = "Пустой список OID";
        return false;
    }

    // --- Сборка varBindList: SEQUENCE OF { SEQUENCE { OID, NULL } } ---
    QByteArray varBindListContent;
    for (const QString &oid : oids) {
        QByteArray vb = encodeSequence(encodeOid(oid) + encodeNull());
        varBindListContent.append(vb);
    }

    QByteArray version   = encodeInteger(0);   // SNMPv1
    QByteArray comm      = encodeOctetString(community.toUtf8());
    QByteArray reqId     = encodeInteger(m_requestId++);
    QByteArray errStatus = encodeInteger(0);
    QByteArray errIndex  = encodeInteger(0);

    QByteArray pduContent = reqId + errStatus + errIndex
                            + encodeSequenceOf(varBindListContent);
    QByteArray pdu;
    pdu.append(static_cast<char>(SNMP_PDU_GET));
    pdu.append(encodeLength(pduContent.size()));
    pdu.append(pduContent);

    QByteArray packet = encodeSequence(version + comm + pdu);

    // --- Отправка ---
    QByteArray response;
    if (!sendAndWait(ip, port, packet, response, timeoutMs)) {
        m_lastError = "Ошибка отправки/приёма SNMP GET (multi)";
        qWarning() << "[SnmpClient] GETMULTI:" << m_lastError
                   << "OID count:" << oids.size();
        return false;
    }

    // --- Парсинг ---
    int errorStatus = 0;
    if (!parseSnmpMultiResponse(response, results, errorStatus)) {
        m_lastError = "Ошибка парсинга SNMP multi-ответа";
        qWarning() << "[SnmpClient] GETMULTI:" << m_lastError;
        return false;
    }

    if (errorStatus != 0) {
        m_lastError = QString("SNMP errorStatus = %1").arg(errorStatus);
        qWarning() << "[SnmpClient] GETMULTI:" << m_lastError;
        return false;
    }

    m_lastError.clear();
    return true;
}

// ============================================================================
// ✅ ПАРСИНГ MULTI-ОТВЕТА: обход всего SEQUENCE OF varBind
// ============================================================================
bool SnmpClient::parseSnmpMultiResponse(const QByteArray &response,
                                        QMap<QString, QVariant> &results,
                                        int &errorStatus)
{
    results.clear();
    errorStatus = 0;

    if (response.size() < 10) {
        qWarning() << "[SnmpClient] Multi-ответ слишком короткий";
        return false;
    }

    int offset = 0;

    // 1. SEQUENCE (весь пакет)
    if (static_cast<quint8>(response[offset++]) != ASN_SEQUENCE) {
        qWarning() << "[SnmpClient] Multi: ожидается SEQUENCE";
        return false;
    }
    decodeLength(response, offset);

    // 2. Version
    if (static_cast<quint8>(response[offset++]) != ASN_INTEGER) return false;
    offset += decodeLength(response, offset);

    // 3. Community
    if (static_cast<quint8>(response[offset++]) != ASN_OCTET_STRING) return false;
    offset += decodeLength(response, offset);

    // 4. PDU RESPONSE
    if (static_cast<quint8>(response[offset++]) != SNMP_PDU_RESPONSE) {
        qWarning() << "[SnmpClient] Multi: ожидается RESPONSE PDU";
        return false;
    }
    decodeLength(response, offset);

    // 5. Request ID
    if (static_cast<quint8>(response[offset++]) != ASN_INTEGER) return false;
    offset += decodeLength(response, offset);

    // 6. Error Status
    if (static_cast<quint8>(response[offset++]) != ASN_INTEGER) return false;
    errorStatus = decodeInteger(response, offset, decodeLength(response, offset));

    // 7. Error Index
    if (static_cast<quint8>(response[offset++]) != ASN_INTEGER) return false;
    offset += decodeLength(response, offset);

    // 8. SEQUENCE OF varBinds
    if (static_cast<quint8>(response[offset++]) != ASN_SEQUENCE) return false;
    int listLen = decodeLength(response, offset);
    int listEnd = offset + listLen;

    // 9. Обход всех varBind
    while (offset < listEnd && offset < response.size()) {
        // SEQUENCE (varBind)
        if (static_cast<quint8>(response[offset++]) != ASN_SEQUENCE) break;
        int vbLen = decodeLength(response, offset);
        int vbEnd = offset + vbLen;

        // OID
        if (static_cast<quint8>(response[offset++]) != ASN_OBJECT_ID) break;
        int oidLen = decodeLength(response, offset);
        QString oid = decodeOid(response, offset, oidLen);

        // Value
        quint8 vType = static_cast<quint8>(response[offset++]);
        int vLen = decodeLength(response, offset);
        QVariant v;
        switch (vType) {
            case ASN_INTEGER:
                v = decodeInteger(response, offset, vLen);
                break;
            case ASN_OCTET_STRING: {
                QByteArray d = decodeOctetString(response, offset, vLen);
                QString s = QString::fromUtf8(d);
                bool ok; double dv = s.toDouble(&ok);
                v = (ok ? QVariant(dv) : QVariant(s));
                break;
            }
            case ASN_NULL:
                v = QVariant();
                offset += vLen;
                break;
            case ASN_OBJECT_ID:
                v = decodeOid(response, offset, vLen);
                break;
            default:
                qWarning() << "[SnmpClient] Multi: неизвестный тип"
                           << QString::number(vType, 16);
                offset += vLen;
                v = QVariant();
                break;
        }
        results[oid] = v;

        // Защита от рассинхронизации парсера
        offset = vbEnd;
    }

    return true;
}


// ============================================================================
// ✅ Discovery: получение engineID / engineBoots / engineTime
// ============================================================================
bool SnmpClient::discoverEngine(const QString &ip, int port,
                                 const SnmpV3User &user, EngineCache &cache,
                                 int timeoutMs)
{
    qDebug() << "[SnmpClient] SNMPv3 discovery для" << ip << ":" << port
             << "user:" << user.username;

    // ✅ КРИТИЧЕСКИ ВАЖНО: Для discovery ВСЕГДА отправляем ПУСТОЙ engineID.
    // Это заставит агент вернуть Report PDU с его реальными engineID, boots и time.
    // Если отправить известный engineID с time=0, агент отбросит пакет как "out of time window".
    QByteArray packet = buildV3Packet(
        SNMP_PDU_GET, user,
        "1.3.6.1.6.3.10.2.1.1.0",   // usmStatsUnknownEngineIDs
        QByteArray(), 0, 0,          // engineId ПУСТОЙ, boots=0, time=0
        0x04,                        // reportable, noAuthNoPriv
        QByteArray(),                // authKey пустой
        QByteArray(),                // privKey пустой
        m_requestId++
    );

    if (packet.isEmpty()) {
        m_lastError = "SNMPv3 discovery: ошибка сборки пакета";
        qWarning() << "[SnmpClient]" << m_lastError;
        return false;
    }

    QByteArray response;
    if (!sendAndWait(ip, port, packet, response, timeoutMs)) {
        m_lastError = "SNMPv3 discovery: timeout";
        qWarning() << "[SnmpClient]" << m_lastError;
        return false;
    }

    QString oid;
    QVariant val;
    int errStatus = 0;
    bool isReport = false;

    if (!parseV3Response(response, user, cache, oid, val, errStatus, &isReport)) {
        m_lastError = "SNMPv3 discovery: parse error";
        qWarning() << "[SnmpClient]" << m_lastError;
        return false;
    }

    if (cache.engineId.isEmpty()) {
        m_lastError = "SNMPv3 discovery: engineID пуст в ответе";
        qWarning() << "[SnmpClient]" << m_lastError;
        return false;
    }

    cache.lastUpdateMs = QDateTime::currentMSecsSinceEpoch();
    cache.keysValid = false;
    cache.authKey.clear();
    cache.privKey.clear();

    qDebug() << "[SnmpClient] SNMPv3 discovery OK: engineID ="
             << cache.engineId.toHex() << "boots =" << cache.engineBoots
             << "time =" << cache.engineTime;
    return true;
}




QByteArray SnmpClient::computeHmac(const QByteArray &key, const QByteArray &message,
                                   QCryptographicHash::Algorithm alg, int blockSize)
{
    QByteArray k = key;

    // Если ключ длиннее blockSize — хешируем его
    if (k.size() > blockSize) {
        QCryptographicHash h(alg);
        h.addData(k);
        k = h.result();
    }

    // ✅ Дополняем ключ НУЛЯМИ до blockSize (RFC 2104)
    if (k.size() < blockSize) {
        k.append(QByteArray(blockSize - k.size(), '\0'));
    }

    QByteArray ipad(blockSize, 0x36);
    QByteArray opad(blockSize, 0x5C);
    for (int i = 0; i < blockSize; ++i) {
        ipad[i] = static_cast<char>(ipad[i] ^ k[i]);
        opad[i] = static_cast<char>(opad[i] ^ k[i]);
    }

    QCryptographicHash inner(alg);
    inner.addData(ipad);
    inner.addData(message);
    QByteArray innerHash = inner.result();

    QCryptographicHash outer(alg);
    outer.addData(opad);
    outer.addData(innerHash);
    return outer.result();
}



// ============================================================================
// ✅ Локализация пароля в ключ (Password to Key) по RFC 3414 A.2
// ============================================================================
QByteArray SnmpClient::localizeKey(const QString &password,
                                   const QByteArray &engineId,
                                   const QString &authProtocol)
{
    QByteArray pass = password.toUtf8();
    if (pass.isEmpty()) return {};

    const bool useSha = (authProtocol.compare("SHA", Qt::CaseInsensitive) == 0);
    const QCryptographicHash::Algorithm alg = useSha
        ? QCryptographicHash::Sha1
        : QCryptographicHash::Md5;

    // Шаг 1: расширение пароля до 1 048 576 байт
    QByteArray extended;
    extended.reserve(1048576);
    while (extended.size() < 1048576) {
        extended.append(pass);
    }
    extended.truncate(1048576);

    // Шаг 2: первый дайджест
    QCryptographicHash hash1(alg);
    hash1.addData(extended);
    QByteArray digest1 = hash1.result();

    // Шаг 3: локализация с engineID
    QCryptographicHash hash2(alg);
    hash2.addData(digest1);
    hash2.addData(engineId);
    hash2.addData(digest1);
    return hash2.result();
}

QByteArray SnmpClient::encodeUsmSecurityParams(const QByteArray &engineId,
                                                int engineBoots, int engineTime,
                                                const QString &userName,
                                                const QByteArray &authParams,
                                                const QByteArray &privParams,
                                                int *authPosInUsm)
{
    QByteArray content;
    content.append(encodeOctetString(engineId));
    content.append(encodeInteger(engineBoots));
    content.append(encodeInteger(engineTime));
    content.append(encodeOctetString(userName.toUtf8()));

    int posBeforeAuth = content.size();
    content.append(encodeOctetString(authParams));
    content.append(encodeOctetString(privParams));

    QByteArray seq = encodeSequence(content);

    if (authPosInUsm) {
        // ✅ Позиция от НАЧАЛА seq (включая 0x30 + length)
        int seqHeaderLen = 1 + encodeLength(content.size()).size();
        int authHeaderLen = 1 + encodeLength(authParams.size()).size();
        *authPosInUsm = seqHeaderLen + posBeforeAuth + authHeaderLen;
    }

    return seq;
}


// ============================================================================
// ✅ Сборка SNMPv3-пакета (discovery / noAuthNoPriv / authNoPriv / authPriv)
// ============================================================================
QByteArray SnmpClient::buildV3Packet(quint8 pduType, const SnmpV3User &user,
                                      const QString &oid,
                                      const QByteArray &engineId,
                                      int engineBoots, int engineTime,
                                      quint8 msgFlags,
                                      const QByteArray &authKey,
                                      const QByteArray &privKey,
                                      int requestId)
{
    // --- PDU (GET / GETNEXT) ---
    QByteArray varBindOid = encodeOid(oid);
    QByteArray varBindValue = encodeNull();
    QByteArray varBind = encodeSequence(varBindOid + varBindValue);
    QByteArray varBindList = encodeSequenceOf(varBind);

    QByteArray reqId = encodeInteger(requestId);
    QByteArray errStatus = encodeInteger(0);
    QByteArray errIndex = encodeInteger(0);

    QByteArray pduContent = reqId + errStatus + errIndex + varBindList;
    QByteArray pdu;
    pdu.append(static_cast<char>(pduType));
    pdu.append(encodeLength(pduContent.size()));
    pdu.append(pduContent);

    // --- scopedPDU (plaintext) ---
    QByteArray scopedPdu = encodeSequence(
        encodeOctetString(engineId) +   // contextEngineID
        encodeOctetString("") +          // contextName
        pdu
    );

    // --- Шифрование для authPriv ---
    QByteArray finalScopedPdu = scopedPdu;
    QByteArray privParams;
    if (msgFlags & 0x02) {
        if (user.privProtocol.compare("DES", Qt::CaseInsensitive) == 0) {
            // ✅ DES-CBC (RFC 3414)
            QByteArray desSalt;
            QByteArray cipher = encryptScopedPduDes(scopedPdu, privKey, engineBoots, desSalt);
            if (cipher.isEmpty()) {
                qWarning() << "[SnmpClient] buildV3Packet: DES-шифрование не удалось";
                return QByteArray();
            }
            finalScopedPdu = cipher;
            privParams = desSalt;
        } else {
            // ✅ AES-128 CFB128 (RFC 3826) — по умолчанию
            QByteArray salt(8, 0);
            for (int i = 0; i < 8; ++i) {
                salt[i] = static_cast<char>(QRandomGenerator::global()->bounded(256));
            }
            const QByteArray iv = buildAesIv(engineBoots, engineTime, salt);

            QByteArray cipher = encryptScopedPdu(scopedPdu, privKey, iv);
            if (cipher.isEmpty()) {
                qWarning() << "[SnmpClient] buildV3Packet: AES-шифрование не удалось";
                return QByteArray();
            }
            finalScopedPdu = cipher;
            privParams = salt;
        }
    }

    // --- msgGlobalData ---
    QByteArray msgId = encodeInteger(requestId); // ✅ Используем requestId, чтобы он совпадал с PDU
    QByteArray msgMaxSize = encodeInteger(4096);
    QByteArray flags = encodeOctetString(QByteArray(1, static_cast<char>(msgFlags)));
    QByteArray secModel = encodeInteger(3);  // USM
    QByteArray globalData = encodeSequence(msgId + msgMaxSize + flags + secModel);

    // --- USM Security Parameters ---
    QByteArray authParams;
    if (msgFlags & 0x01) {
        authParams = QByteArray(12, '\0');
    }

    int authPosInUsm = -1;
    QByteArray usmParams = encodeUsmSecurityParams(
        engineId, engineBoots, engineTime, user.username,
        authParams, privParams,
        &authPosInUsm
    );

    // --- Сборка всего сообщения (Message) ---
    // ✅ СТРОГО ПО RFC 3412 и дампу SnmpGet.exe:
    // Message ::= SEQUENCE {
    //     msgVersion INTEGER,
    //     msgGlobalData SEQUENCE,
    //     msgSecurityParameters OCTET STRING,
    //     msgData OCTET STRING
    // }
    QByteArray wholeMsg = encodeSequence(
        encodeInteger(3) +
        globalData +
        encodeOctetString(usmParams) +          // ✅ msgSecurityParameters
        encodeOctetString(finalScopedPdu)       // ✅ msgData (всегда OCTET STRING!)
    );

    // --- HMAC для auth ---
    if ((msgFlags & 0x01) && authPosInUsm >= 0) {
        QByteArray wrappedUsm = encodeOctetString(usmParams);
        int usmOctetPos = wholeMsg.indexOf(wrappedUsm);
        if (usmOctetPos < 0) {
            qWarning() << "[SnmpClient] buildV3Packet: USM не найден в пакете";
            return QByteArray();
        }
        int octetHeaderLen = 1 + encodeLength(usmParams.size()).size();
        int usmContentPos = usmOctetPos + octetHeaderLen;
        int authPos = usmContentPos + authPosInUsm;

        const bool useSha = (user.authProtocol.compare("SHA", Qt::CaseInsensitive) == 0);
        QCryptographicHash::Algorithm alg = useSha
            ? QCryptographicHash::Sha1 : QCryptographicHash::Md5;
        QByteArray mac = computeHmac(authKey, wholeMsg, alg, 64);
        wholeMsg.replace(authPos, 12, mac.left(12));
    }

    return wholeMsg;
}



// ============================================================================
// ✅ Парсинг SNMPv3-ответа (Response и Report), с расшифровкой authPriv
// ============================================================================
bool SnmpClient::parseV3Response(const QByteArray &response,
                                  const SnmpV3User &user,
                                  EngineCache &cache,
                                  QString &outOid, QVariant &outValue,
                                  int &outErrorStatus,
                                  bool *isReport)
{
    if (isReport) *isReport = false;

    outOid.clear();
    outValue = QVariant();
    outErrorStatus = 0;

    if (response.size() < 20) {
        qWarning() << "[SnmpClient] v3-ответ слишком короткий:" << response.size();
        return false;
    }

    int offset = 0;

    // 1. Внешний SEQUENCE
    if (static_cast<quint8>(response[offset++]) != ASN_SEQUENCE) return false;
    decodeLength(response, offset);

    // 2. msgVersion
    if (static_cast<quint8>(response[offset++]) != ASN_INTEGER) return false;
    int verLen = decodeLength(response, offset);
    int msgVersion = decodeInteger(response, offset, verLen);
    if (msgVersion != 3) return false;

    // 3. msgGlobalData — пропускаем, но запомним флаги
    if (static_cast<quint8>(response[offset++]) != ASN_SEQUENCE) return false;
    int globalLen = decodeLength(response, offset);
    int globalEnd = offset + globalLen;

    if (static_cast<quint8>(response[offset++]) != ASN_INTEGER) return false;
    offset += decodeLength(response, offset);
    if (static_cast<quint8>(response[offset++]) != ASN_INTEGER) return false;
    offset += decodeLength(response, offset);
    if (static_cast<quint8>(response[offset++]) != ASN_OCTET_STRING) return false;
    int flagsLen = decodeLength(response, offset);
    quint8 respFlags = 0;
    if (flagsLen == 1) {
        respFlags = static_cast<quint8>(response[offset]);
    }
    offset += flagsLen;
    offset = globalEnd;

    // 4. msgSecurityParameters OCTET STRING (USM SEQUENCE)
    if (static_cast<quint8>(response[offset++]) != ASN_OCTET_STRING) return false;
    int usmOctetLen = decodeLength(response, offset);
    int usmStart = offset;
    int usmEnd = usmStart + usmOctetLen;

    if (static_cast<quint8>(response[usmStart++]) != ASN_SEQUENCE) return false;
    decodeLength(response, usmStart);

    // engineID
    if (static_cast<quint8>(response[usmStart++]) != ASN_OCTET_STRING) return false;
    int eidLen = decodeLength(response, usmStart);
    QByteArray respEngineId = response.mid(usmStart, eidLen);
    usmStart += eidLen;

    // engineBoots
    if (static_cast<quint8>(response[usmStart++]) != ASN_INTEGER) return false;
    int bootsLen = decodeLength(response, usmStart);
    int respBoots = decodeInteger(response, usmStart, bootsLen);

    // engineTime
    if (static_cast<quint8>(response[usmStart++]) != ASN_INTEGER) return false;
    int timeLen = decodeLength(response, usmStart);
    int respTime = decodeInteger(response, usmStart, timeLen);

    // username
    if (static_cast<quint8>(response[usmStart++]) != ASN_OCTET_STRING) return false;
    int unLen = decodeLength(response, usmStart);
    usmStart += unLen;

    // authParams
    // ✅ ИСПРАВЛЕНО: authParams — пропускаем содержимое
    if (static_cast<quint8>(response[usmStart++]) != ASN_OCTET_STRING) return false;
    int apLen = decodeLength(response, usmStart);
    usmStart += apLen;  // ← пропускаем authParams

    // privParams (salt)
    if (static_cast<quint8>(response[usmStart++]) != ASN_OCTET_STRING) return false;
    int ppLen = decodeLength(response, usmStart);
    QByteArray respSalt = response.mid(usmStart, ppLen);
    usmStart += ppLen;

    offset = usmEnd;

    // ✅ Обновляем кэш движка ДО проверки Report PDU
    if (!respEngineId.isEmpty()) {
        cache.engineId = respEngineId;
        cache.engineBoots = respBoots;
        cache.engineTime = respTime;
        cache.lastUpdateMs = QDateTime::currentMSecsSinceEpoch();
    }

    // 5. msgData SEQUENCE
    // ✅ ИСПРАВЛЕНО: msgData может быть OCTET STRING (encrypted) или SEQUENCE (plaintext)
    quint8 msgDataTag = static_cast<quint8>(response[offset++]);
    int msgDataLen = decodeLength(response, offset);

    QByteArray pduBytes;

    if (respFlags & 0x02) {
        // encryptedPDU — OCTET STRING
        if (msgDataTag != ASN_OCTET_STRING) {
            qWarning() << "[SnmpClient] v3: ожидается OCTET STRING (encryptedPDU), получено"
                       << QString::number(msgDataTag, 16);
            return false;
        }
        QByteArray encryptedPdu = response.mid(offset, msgDataLen);
        offset += msgDataLen;

        QByteArray decrypted;
        if (user.privProtocol.compare("DES", Qt::CaseInsensitive) == 0) {
            // ✅ DES-CBC
            decrypted = decryptScopedPduDes(encryptedPdu, cache.privKey, respBoots, respSalt);
        } else {
            // ✅ AES-128 CFB128
            const QByteArray iv = buildAesIv(respBoots, respTime, respSalt);
            decrypted = decryptScopedPdu(encryptedPdu, cache.privKey, iv);
        }

        if (decrypted.isEmpty()) {
            qWarning() << "[SnmpClient] v3: не удалось расшифровать ответ";
            return false;
        }
        pduBytes = decrypted;
    }
    else {
        // plaintext scopedPDU — SEQUENCE
        if (msgDataTag != ASN_SEQUENCE) {
            qWarning() << "[SnmpClient] v3: ожидается SEQUENCE (scopedPDU), получено"
                       << QString::number(msgDataTag, 16);
            return false;
        }
        pduBytes = response.mid(offset, msgDataLen);
        offset += msgDataLen;
    }

    // 6. Парсим scopedPDU
    int pOffset = 0;
    if (static_cast<quint8>(pduBytes[pOffset++]) != ASN_SEQUENCE) return false;
    int scopedContentLen = decodeLength(pduBytes, pOffset);
    Q_UNUSED(scopedContentLen);

    // contextEngineID
    if (static_cast<quint8>(pduBytes[pOffset++]) != ASN_OCTET_STRING) return false;
    pOffset += decodeLength(pduBytes, pOffset);

    // contextName
    if (static_cast<quint8>(pduBytes[pOffset++]) != ASN_OCTET_STRING) return false;
    pOffset += decodeLength(pduBytes, pOffset);

    // 7. PDU (Response или Report)
    quint8 pduType = static_cast<quint8>(pduBytes[pOffset++]);
    if (pduType == 0xA8) {
        // ✅ Report PDU — кэш уже обновлён выше
        if (isReport) *isReport = true;
        qDebug() << "[SnmpClient] v3: Report PDU получен, boots ="
                 << cache.engineBoots << "time =" << cache.engineTime;
        return true;
    }
    if (pduType != SNMP_PDU_RESPONSE) {
        qWarning() << "[SnmpClient] v3: ожидается RESPONSE/Report, получено"
                   << QString::number(pduType, 16);
        return false;
    }
    decodeLength(pduBytes, pOffset);

    // requestId
    if (static_cast<quint8>(pduBytes[pOffset++]) != ASN_INTEGER) return false;
    pOffset += decodeLength(pduBytes, pOffset);

    // errorStatus
    if (static_cast<quint8>(pduBytes[pOffset++]) != ASN_INTEGER) return false;
    int errLen = decodeLength(pduBytes, pOffset);
    outErrorStatus = decodeInteger(pduBytes, pOffset, errLen);

    // errorIndex
    if (static_cast<quint8>(pduBytes[pOffset++]) != ASN_INTEGER) return false;
    pOffset += decodeLength(pduBytes, pOffset);

    // varBindList
    if (static_cast<quint8>(pduBytes[pOffset++]) != ASN_SEQUENCE) return false;
    decodeLength(pduBytes, pOffset);

    // Первый varBind
    if (static_cast<quint8>(pduBytes[pOffset++]) != ASN_SEQUENCE) return false;
    decodeLength(pduBytes, pOffset);

    // OID
    if (static_cast<quint8>(pduBytes[pOffset++]) != ASN_OBJECT_ID) return false;
    int oidLen = decodeLength(pduBytes, pOffset);
    outOid = decodeOid(pduBytes, pOffset, oidLen);

    // Value
    quint8 vType = static_cast<quint8>(pduBytes[pOffset++]);
    int vLen = decodeLength(pduBytes, pOffset);

    switch (vType) {
        case ASN_INTEGER:
            outValue = decodeInteger(pduBytes, pOffset, vLen);
            break;
        case ASN_OCTET_STRING: {
            QByteArray d = decodeOctetString(pduBytes, pOffset, vLen);
            QString s = QString::fromUtf8(d);
            bool ok = false;
            double dv = s.toDouble(&ok);
            QRegularExpression numRe("^-?[0-9]+(\\.[0-9]+)?$");
            outValue = (ok && numRe.match(s).hasMatch()) ? QVariant(dv) : QVariant(s);
            break;
        }
        case ASN_NULL:
            outValue = QVariant();
            pOffset += vLen;
            break;
        case ASN_OBJECT_ID:
            outValue = decodeOid(pduBytes, pOffset, vLen);
            break;
        default:
            qWarning() << "[SnmpClient] v3: неизвестный тип значения"
                       << QString::number(vType, 16);
            pOffset += vLen;
            break;
    }

    return true;
}



// ============================================================================
// ✅ SNMPv3 GET (noAuthNoPriv / authNoPriv / authPriv)
//    С автоматическим повтором после Report PDU (time sync)
//    Поддержка DES-CBC и AES-128 CFB128
// ============================================================================
bool SnmpClient::getV3(const QString &ip, int port, const SnmpV3User &user,
                        const QString &oid, QVariant &result, int timeoutMs)
{
    // 1. Инициализация кэша Engine (engineId, boots, time)
    if (!m_engineCache.contains(ip) || m_engineCache[ip].engineId.isEmpty() ||
        (m_engineCache[ip].engineTime == 0 && !user.engineId.isEmpty())) {
        EngineCache cache;

        if (!user.engineId.isEmpty()) {
            // ✅ Engine ID задан вручную — используем его
            cache.engineId = user.engineId;
            cache.engineBoots = (user.engineBoots >= 0) ? user.engineBoots : 0;
            cache.engineTime = (user.engineTime >= 0) ? user.engineTime : 0;
            cache.lastUpdateMs = QDateTime::currentMSecsSinceEpoch();
            cache.keysValid = false;

            // ✅ Если boots/time = 0, делаем discovery для синхронизации времени
            // BOREAS-3 отбрасывает пакеты с time=0, поэтому нужно получить актуальное
            if (cache.engineBoots == 0 && cache.engineTime == 0) {
                qDebug() << "[SnmpClient] boots/time = 0, выполняю discovery для синхронизации времени";
                if (!discoverEngine(ip, port, user, cache, timeoutMs)) {
                    qWarning() << "[SnmpClient] Discovery не удался, продолжаем с boots=0 (может не сработать)";
                }
            }
        } else {
            // ✅ Engine ID не задан — полный discovery
            if (!discoverEngine(ip, port, user, cache, timeoutMs)) return false;
        }
        m_engineCache[ip] = cache;
    }

    EngineCache &cache = m_engineCache[ip];

    // 2. Локализация ключей (если ещё не вычислены)
    if (!cache.keysValid && user.securityLevel >= 1) {
        cache.authKey = localizeKey(user.authPassword, cache.engineId, user.authProtocol);
        if (user.securityLevel >= 2) {
            // Для DES и AES используем первые 16 байт локализованного ключа
            // (DES возьмёт left(8) для ключа + mid(8,8) для pre-IV)
            cache.privKey = localizeKey(user.privPassword, cache.engineId, user.authProtocol);
        }
        cache.keysValid = true;
        qDebug() << "[SnmpClient] Ключи локализованы: authKey =" << cache.authKey.toHex()
                 << "privKey =" << cache.privKey.toHex();
    }

    // 3. Формирование msgFlags
    quint8 msgFlags = 0x04;  // reportable
    if (user.securityLevel >= 1) msgFlags |= 0x01;  // auth
    if (user.securityLevel >= 2) msgFlags |= 0x02;  // priv

    // 4. Сборка пакета
    QByteArray packet = buildV3Packet(
        SNMP_PDU_GET, user, oid,
        cache.engineId, cache.engineBoots, cache.engineTime,
        msgFlags, cache.authKey, cache.privKey,
        m_requestId++
    );

    if (packet.isEmpty()) {
        m_lastError = "SNMPv3 GET: build error";
        qWarning() << "[SnmpClient]" << m_lastError;
        return false;
    }

    // 5. Отправка пакета
    QByteArray response;
    if (!sendAndWait(ip, port, packet, response, timeoutMs)) {
        m_lastError = "SNMPv3 GET: timeout";
        qWarning() << "[SnmpClient]" << m_lastError;
        return false;
    }

    // 6. Парсинг ответа
    QString respOid;
    QVariant respValue;
    int errStatus = 0;
    bool isReport = false;

    if (!parseV3Response(response, user, cache, respOid, respValue, errStatus, &isReport)) {
        m_lastError = "SNMPv3 GET: parse error";
        qWarning() << "[SnmpClient]" << m_lastError;
        return false;
    }

    // 7. Обработка Report PDU (time synchronization)
    //    Если агент вернул Report PDU, значит boots/time устарели.
    //    Повторяем запрос с обновлёнными значениями из кэша.
    if (isReport) {
        qDebug() << "[SnmpClient] v3: Report PDU, повтор с boots ="
                 << cache.engineBoots << "time =" << cache.engineTime;

        // Защита от бесконечной рекурсии: один повтор
        static thread_local int reportRetry = 0;
        if (++reportRetry > 1) {
            reportRetry = 0;
            m_lastError = "SNMPv3 GET: Report PDU после повтора";
            qWarning() << "[SnmpClient]" << m_lastError;
            return false;
        }

        // Сбрасываем валидность ключей, если изменился engineId
        cache.keysValid = false;

        bool ok = getV3(ip, port, user, oid, result, timeoutMs);
        reportRetry = 0;
        return ok;
    }

    // 8. Проверка errorStatus
    if (errStatus != 0) {
        m_lastError = QString("SNMPv3 errorStatus = %1").arg(errStatus);
        qWarning() << "[SnmpClient]" << m_lastError;
        return false;
    }

    // 9. Успех
    result = respValue;
    m_lastError.clear();
    return true;
}



// ============================================================================
// ✅ Парсинг множественного SNMPv3-ответа (с расшифровкой authPriv)
// ============================================================================
bool SnmpClient::parseV3MultiResponse(const QByteArray &response,
                                       const SnmpV3User &user,
                                       EngineCache &cache,
                                       QMap<QString, QVariant> &results,
                                       int &errorStatus,
                                       bool *isReport)
{
    if (isReport) *isReport = false;

    results.clear();
    errorStatus = 0;

    if (response.size() < 20) return false;

    int offset = 0;

    if (static_cast<quint8>(response[offset++]) != ASN_SEQUENCE) return false;
    decodeLength(response, offset);

    if (static_cast<quint8>(response[offset++]) != ASN_INTEGER) return false;
    int verLen = decodeLength(response, offset);
    if (decodeInteger(response, offset, verLen) != 3) return false;

    if (static_cast<quint8>(response[offset++]) != ASN_SEQUENCE) return false;
    int globalLen = decodeLength(response, offset);
    int globalEnd = offset + globalLen;

    if (static_cast<quint8>(response[offset++]) != ASN_INTEGER) return false;
    offset += decodeLength(response, offset);
    if (static_cast<quint8>(response[offset++]) != ASN_INTEGER) return false;
    offset += decodeLength(response, offset);
    if (static_cast<quint8>(response[offset++]) != ASN_OCTET_STRING) return false;
    int flagsLen = decodeLength(response, offset);
    quint8 respFlags = (flagsLen == 1) ? static_cast<quint8>(response[offset]) : 0;
    offset += flagsLen;
    offset = globalEnd;

    if (static_cast<quint8>(response[offset++]) != ASN_OCTET_STRING) return false;
    int usmOctetLen = decodeLength(response, offset);
    int usmStart = offset;
    int usmEnd = usmStart + usmOctetLen;

    if (static_cast<quint8>(response[usmStart++]) != ASN_SEQUENCE) return false;
    decodeLength(response, usmStart);

    if (static_cast<quint8>(response[usmStart++]) != ASN_OCTET_STRING) return false;
    int eidLen = decodeLength(response, usmStart);
    QByteArray respEngineId = response.mid(usmStart, eidLen);
    usmStart += eidLen;

    if (static_cast<quint8>(response[usmStart++]) != ASN_INTEGER) return false;
    int bootsLen = decodeLength(response, usmStart);
    int respBoots = decodeInteger(response, usmStart, bootsLen);

    if (static_cast<quint8>(response[usmStart++]) != ASN_INTEGER) return false;
    int timeLen = decodeLength(response, usmStart);
    int respTime = decodeInteger(response, usmStart, timeLen);

    if (static_cast<quint8>(response[usmStart++]) != ASN_OCTET_STRING) return false;
    usmStart += decodeLength(response, usmStart);

    if (static_cast<quint8>(response[usmStart++]) != ASN_OCTET_STRING) return false;
    usmStart += decodeLength(response, usmStart);

    if (static_cast<quint8>(response[usmStart++]) != ASN_OCTET_STRING) return false;
    int ppLen = decodeLength(response, usmStart);
    QByteArray respSalt = response.mid(usmStart, ppLen);
    usmStart += ppLen;

    offset = usmEnd;

    if (!respEngineId.isEmpty()) {
        cache.engineId = respEngineId;
        cache.engineBoots = respBoots;
        cache.engineTime = respTime;
        cache.lastUpdateMs = QDateTime::currentMSecsSinceEpoch();
    }

    // ✅ Читаем тег msgData (OCTET STRING для encrypted или SEQUENCE для plaintext)
    quint8 msgDataTag = static_cast<quint8>(response[offset++]);
    int msgDataLen = decodeLength(response, offset);

    QByteArray pduBytes;
    if (respFlags & 0x02) {
        // encryptedPDU — OCTET STRING
        if (msgDataTag != ASN_OCTET_STRING) {
            qWarning() << "[SnmpClient] v3 multi: ожидается OCTET STRING (encryptedPDU), получено"
                       << QString::number(msgDataTag, 16);
            return false;
        }
        QByteArray encrypted = response.mid(offset, msgDataLen);
        offset += msgDataLen;

        QByteArray decrypted;
        if (user.privProtocol.compare("DES", Qt::CaseInsensitive) == 0) {
            decrypted = decryptScopedPduDes(encrypted, cache.privKey, respBoots, respSalt);
        } else {
            const QByteArray iv = buildAesIv(respBoots, respTime, respSalt);
            decrypted = decryptScopedPdu(encrypted, cache.privKey, iv);
        }

        if (decrypted.isEmpty()) {
            qWarning() << "[SnmpClient] v3 multi: расшифровка не удалась";
            return false;
        }
        pduBytes = decrypted;
    } else {
        // plaintext scopedPDU — SEQUENCE
        if (msgDataTag != ASN_SEQUENCE) {
            qWarning() << "[SnmpClient] v3 multi: ожидается SEQUENCE (scopedPDU), получено"
                       << QString::number(msgDataTag, 16);
            return false;
        }
        pduBytes = response.mid(offset, msgDataLen);
        offset += msgDataLen;
    }

    int pOffset = 0;
    if (static_cast<quint8>(pduBytes[pOffset++]) != ASN_SEQUENCE) return false;
    decodeLength(pduBytes, pOffset);

    if (static_cast<quint8>(pduBytes[pOffset++]) != ASN_OCTET_STRING) return false;
    pOffset += decodeLength(pduBytes, pOffset);

    if (static_cast<quint8>(pduBytes[pOffset++]) != ASN_OCTET_STRING) return false;
    pOffset += decodeLength(pduBytes, pOffset);

    quint8 pduType = static_cast<quint8>(pduBytes[pOffset++]);
    if (pduType == 0xA8) {
        if (isReport) *isReport = true;
        qDebug() << "[SnmpClient] v3 multi: Report PDU, boots ="
                 << cache.engineBoots << "time =" << cache.engineTime;
        return true;
    }
    if (pduType != SNMP_PDU_RESPONSE) {
        qWarning() << "[SnmpClient] v3 multi: ожидается RESPONSE, получено"
                   << QString::number(pduType, 16);
        return false;
    }
    decodeLength(pduBytes, pOffset);

    if (static_cast<quint8>(pduBytes[pOffset++]) != ASN_INTEGER) return false;
    pOffset += decodeLength(pduBytes, pOffset);

    if (static_cast<quint8>(pduBytes[pOffset++]) != ASN_INTEGER) return false;
    int errLen = decodeLength(pduBytes, pOffset);
    errorStatus = decodeInteger(pduBytes, pOffset, errLen);

    if (static_cast<quint8>(pduBytes[pOffset++]) != ASN_INTEGER) return false;
    pOffset += decodeLength(pduBytes, pOffset);

    if (static_cast<quint8>(pduBytes[pOffset++]) != ASN_SEQUENCE) return false;
    int listLen = decodeLength(pduBytes, pOffset);
    int listEnd = pOffset + listLen;

    while (pOffset < listEnd && pOffset < pduBytes.size()) {
        if (static_cast<quint8>(pduBytes[pOffset++]) != ASN_SEQUENCE) break;
        int vbLen = decodeLength(pduBytes, pOffset);
        int vbEnd = pOffset + vbLen;

        if (static_cast<quint8>(pduBytes[pOffset++]) != ASN_OBJECT_ID) break;
        int oidLen = decodeLength(pduBytes, pOffset);
        QString oid = decodeOid(pduBytes, pOffset, oidLen);

        quint8 vType = static_cast<quint8>(pduBytes[pOffset++]);
        int vLen = decodeLength(pduBytes, pOffset);
        QVariant v;

        switch (vType) {
            case ASN_INTEGER:
                v = decodeInteger(pduBytes, pOffset, vLen);
                break;
            case ASN_OCTET_STRING: {
                QByteArray d = decodeOctetString(pduBytes, pOffset, vLen);
                QString s = QString::fromUtf8(d);
                bool ok = false;
                double dv = s.toDouble(&ok);
                QRegularExpression numRe("^-?[0-9]+(\\.[0-9]+)?$");
                v = (ok && numRe.match(s).hasMatch()) ? QVariant(dv) : QVariant(s);
                break;
            }
            case ASN_NULL:
                v = QVariant();
                pOffset += vLen;
                break;
            case ASN_OBJECT_ID:
                v = decodeOid(pduBytes, pOffset, vLen);
                break;
            default:
                pOffset += vLen;
                v = QVariant();
                break;
        }
        results[oid] = v;
        pOffset = vbEnd;
    }

    return true;
}

// ============================================================================
// ✅ SNMPv3 GET MULTI (noAuthNoPriv / authNoPriv / authPriv)
// ============================================================================
bool SnmpClient::getMultiV3(const QString &ip, int port, const SnmpV3User &user,
                             const QStringList &oids, QMap<QString, QVariant> &results,
                             int timeoutMs)
{
    results.clear();
    if (oids.isEmpty()) {
        m_lastError = "Пустой список OID";
        return false;
    }

    // 1. Инициализация кэша
    if (!m_engineCache.contains(ip) || m_engineCache[ip].engineId.isEmpty()) {
        EngineCache cache;

        if (!user.engineId.isEmpty()) {
            cache.engineId = user.engineId;
            cache.engineBoots = 0;  // ✅ Начинаем с 0, как в SnmpGet.exe
            cache.engineTime = 0;   // ✅ Начинаем с 0, как в SnmpGet.exe
            cache.lastUpdateMs = QDateTime::currentMSecsSinceEpoch();
            cache.keysValid = false;
            // ✅ НЕ вызываем discoverEngine — BOREAS-3 не отвечает на discovery
        } else {
            // Если engineId не задан, пытаемся discovery (для других устройств)
            if (!discoverEngine(ip, port, user, cache, timeoutMs)) return false;
        }
        m_engineCache[ip] = cache;
    }
    EngineCache &cache = m_engineCache[ip];

    if (!cache.keysValid && user.securityLevel >= 1) {
        cache.authKey = localizeKey(user.authPassword, cache.engineId, user.authProtocol);
        if (user.securityLevel >= 2) {
            cache.privKey = localizeKey(user.privPassword, cache.engineId, user.authProtocol);
        }
        cache.keysValid = true;
    }

    quint8 msgFlags = 0x04;
    if (user.securityLevel >= 1) msgFlags |= 0x01;
    if (user.securityLevel >= 2) msgFlags |= 0x02;

    QByteArray varBindListContent;
    for (const QString &oid : oids) {
        QByteArray vb = encodeSequence(encodeOid(oid) + encodeNull());
        varBindListContent.append(vb);
    }

    int reqIdVal = m_requestId++;
    QByteArray reqId = encodeInteger(reqIdVal);
    QByteArray errStatus = encodeInteger(0);
    QByteArray errIndex = encodeInteger(0);
    QByteArray pduContent = reqId + errStatus + errIndex
                            + encodeSequenceOf(varBindListContent);
    QByteArray pdu;
    pdu.append(static_cast<char>(SNMP_PDU_GET));
    pdu.append(encodeLength(pduContent.size()));
    pdu.append(pduContent);

    QByteArray scopedPdu = encodeSequence(
        encodeOctetString(cache.engineId) +
        encodeOctetString("") +
        pdu
    );

    QByteArray finalScopedPdu = scopedPdu;
    QByteArray privParams;
    if (msgFlags & 0x02) {
        if (user.privProtocol.compare("DES", Qt::CaseInsensitive) == 0) {
            // ✅ DES-CBC
            QByteArray desSalt;
            QByteArray cipher = encryptScopedPduDes(scopedPdu, cache.privKey, cache.engineBoots, desSalt);
            if (cipher.isEmpty()) {
                m_lastError = "SNMPv3 GETMULTI: DES-шифрование не удалось";
                return false;
            }
            finalScopedPdu = cipher;
            privParams = desSalt;
        } else {
            // ✅ AES-128 CFB128
            QByteArray salt(8, 0);
            for (int i = 0; i < 8; ++i)
                salt[i] = static_cast<char>(QRandomGenerator::global()->bounded(256));
            const QByteArray iv = buildAesIv(cache.engineBoots, cache.engineTime, salt);
            QByteArray cipher = encryptScopedPdu(scopedPdu, cache.privKey, iv);
            if (cipher.isEmpty()) {
                m_lastError = "SNMPv3 GETMULTI: AES-шифрование не удалось";
                return false;
            }
            finalScopedPdu = cipher;
            privParams = salt;
        }
    }

    QByteArray msgId = encodeInteger(reqIdVal);  // ✅ Используем тот же ID
    QByteArray msgMaxSize = encodeInteger(4096);
    QByteArray flags = encodeOctetString(QByteArray(1, static_cast<char>(msgFlags)));  // ✅ Правильное кодирование
    QByteArray secModel = encodeInteger(3);
    QByteArray globalData = encodeSequence(msgId + msgMaxSize + flags + secModel);

    QByteArray authParams;
    if (msgFlags & 0x01) authParams = QByteArray(12, '\0');
    int authPosInUsm = -1;
    QByteArray usmParams = encodeUsmSecurityParams(
        cache.engineId, cache.engineBoots, cache.engineTime,
        user.username, authParams, privParams,
        &authPosInUsm
    );

    QByteArray msgData;
    if (msgFlags & 0x02) {
        msgData = encodeSequence(
            encodeOctetString(usmParams) +
            encodeOctetString(finalScopedPdu)
        );
    } else {
        msgData = encodeSequence(
            encodeOctetString(usmParams) +
            finalScopedPdu
        );
    }

    QByteArray wholeMsg = encodeSequence(
        encodeInteger(3) + globalData + msgData
    );

    if ((msgFlags & 0x01) && authPosInUsm >= 0) {
        // ✅ ИСПРАВЛЕНО: Вычисляем позицию USM напрямую, без indexOf
        // Структура: SEQUENCE { version, globalData, msgData }
        // msgData = SEQUENCE { OCTET STRING (usmParams), ... }

        int offset = 0;
        // Внешний SEQUENCE
        offset++; // 0x30
        offset += decodeLength(wholeMsg, offset) > 0 ? encodeLength(decodeLength(wholeMsg, offset)).size() : 0;
        // version (INTEGER)
        offset++; // 0x02
        int verLen = decodeLength(wholeMsg, offset);
        offset += encodeLength(verLen).size() + verLen;
        // globalData (SEQUENCE)
        offset++; // 0x30
        int globalLen = decodeLength(wholeMsg, offset);
        offset += encodeLength(globalLen).size() + globalLen;
        // msgData (SEQUENCE)
        offset++; // 0x30
        offset += decodeLength(wholeMsg, offset) > 0 ? encodeLength(decodeLength(wholeMsg, offset)).size() : 0;
        // OCTET STRING (usmParams)
        offset++; // 0x04
        int usmOctetLen = decodeLength(wholeMsg, offset);
        offset += encodeLength(usmOctetLen).size();
        int usmContentPos = offset;
        int authPos = usmContentPos + authPosInUsm;

        const bool useSha = (user.authProtocol.compare("SHA", Qt::CaseInsensitive) == 0);
        QCryptographicHash::Algorithm alg = useSha
            ? QCryptographicHash::Sha1 : QCryptographicHash::Md5;
        QByteArray mac = computeHmac(cache.authKey, wholeMsg, alg, 64);
        wholeMsg.replace(authPos, 12, mac.left(12));
    }

    QByteArray response;
    if (!sendAndWait(ip, port, wholeMsg, response, timeoutMs)) {
        m_lastError = "SNMPv3 GETMULTI: timeout";
        return false;
    }

    int errorStatus = 0;
    bool isReport = false;
    if (!parseV3MultiResponse(response, user, cache, results, errorStatus, &isReport)) {
        m_lastError = "SNMPv3 GETMULTI: parse error";
        return false;
    }

    if (isReport) {
        qDebug() << "[SnmpClient] v3 multi: Report PDU, повтор с boots ="
                 << cache.engineBoots << "time =" << cache.engineTime;

        static thread_local int reportRetry = 0;
        if (++reportRetry > 1) {
            reportRetry = 0;
            m_lastError = "SNMPv3 GETMULTI: Report PDU после повтора";
            return false;
        }
        bool ok = getMultiV3(ip, port, user, oids, results, timeoutMs);
        reportRetry = 0;
        return ok;
    }

    if (errorStatus != 0) {
        m_lastError = QString("SNMPv3 errorStatus = %1").arg(errorStatus);
        return false;
    }

    m_lastError.clear();
    return true;
}

// ============================================================================
// ✅ Построение IV для AES-128 CFB128: boots(4) || time(4) || salt(8)
// ============================================================================
QByteArray SnmpClient::buildAesIv(int engineBoots, int engineTime,
                                   const QByteArray &salt)
{
    QByteArray iv(16, 0);

    // engineBoots big-endian
    iv[0] = static_cast<char>((engineBoots >> 24) & 0xFF);
    iv[1] = static_cast<char>((engineBoots >> 16) & 0xFF);
    iv[2] = static_cast<char>((engineBoots >> 8)  & 0xFF);
    iv[3] = static_cast<char>( engineBoots        & 0xFF);

    // engineTime big-endian
    iv[4] = static_cast<char>((engineTime >> 24) & 0xFF);
    iv[5] = static_cast<char>((engineTime >> 16) & 0xFF);
    iv[6] = static_cast<char>((engineTime >> 8)  & 0xFF);
    iv[7] = static_cast<char>( engineTime        & 0xFF);

    // salt (8 байт)
    for (int i = 0; i < 8 && i < salt.size(); ++i) {
        iv[8 + i] = salt[i];
    }
    return iv;
}

// ============================================================================
// ✅ Шифрование scopedPDU (AES-128 CFB128, без padding)
// ============================================================================
QByteArray SnmpClient::encryptScopedPdu(const QByteArray &plain,
                                         const QByteArray &privKey,
                                         const QByteArray &iv)
{
    if (privKey.size() < 16) {
        qWarning() << "[SnmpClient] encryptScopedPdu: privKey короче 16 байт";
        return QByteArray();
    }
    if (iv.size() != 16) {
        qWarning() << "[SnmpClient] encryptScopedPdu: IV должен быть 16 байт";
        return QByteArray();
    }

    QAESEncryption aes(QAESEncryption::AES_128,
                       QAESEncryption::CFB,
                       QAESEncryption::NONE);
    bool ok = false;
    QByteArray cipher = aes.encode(plain, privKey.left(16), iv, &ok);
    if (!ok || cipher.size() != plain.size()) {
        qWarning() << "[SnmpClient] encryptScopedPdu: ошибка шифрования"
                   << "plain=" << plain.size() << "cipher=" << cipher.size();
        return QByteArray();
    }
    return cipher;
}

// ============================================================================
// ✅ Расшифровка encryptedPDU (AES-128 CFB128, без padding)
// ============================================================================
QByteArray SnmpClient::decryptScopedPdu(const QByteArray &cipher,
                                         const QByteArray &privKey,
                                         const QByteArray &iv)
{
    if (privKey.size() < 16) {
        qWarning() << "[SnmpClient] decryptScopedPdu: privKey короче 16 байт";
        return QByteArray();
    }
    if (iv.size() != 16) {
        qWarning() << "[SnmpClient] decryptScopedPdu: IV должен быть 16 байт";
        return QByteArray();
    }

    QAESEncryption aes(QAESEncryption::AES_128,
                       QAESEncryption::CFB,
                       QAESEncryption::NONE);
    bool ok = false;
    QByteArray plain = aes.decode(cipher, privKey.left(16), iv, &ok);
    if (!ok || plain.size() != cipher.size()) {
        qWarning() << "[SnmpClient] decryptScopedPdu: ошибка расшифровки"
                   << "cipher=" << cipher.size() << "plain=" << plain.size();
        return QByteArray();
    }
    return plain;
}

// ============================================================================
// ✅ DES-CBC для SNMPv3 (RFC 3414, раздел 8.1.1)
// ============================================================================

QByteArray SnmpClient::buildDesSalt(int engineBoots)
{
    // Salt = engineBoots (4 байта, big-endian) + local random (4 байта)
    QByteArray salt(8, 0);
    salt[0] = static_cast<char>((engineBoots >> 24) & 0xFF);
    salt[1] = static_cast<char>((engineBoots >> 16) & 0xFF);
    salt[2] = static_cast<char>((engineBoots >> 8)  & 0xFF);
    salt[3] = static_cast<char>( engineBoots        & 0xFF);

    for (int i = 4; i < 8; ++i) {
        salt[i] = static_cast<char>(QRandomGenerator::global()->bounded(256));
    }
    return salt;
}


// ============================================================================
// ✅ Минимальная реализация DES-CBC для SNMPv3 (RFC 3414)
//    Основана на стандарте FIPS 46-3
// ============================================================================
namespace {

// DES-таблицы (стандартные, из FIPS 46-3)
static const quint8 IP_TABLE[64] = {
    58,50,42,34,26,18,10, 2,60,52,44,36,28,20,12, 4,
    62,54,46,38,30,22,14, 6,64,56,48,40,32,24,16, 8,
    57,49,41,33,25,17, 9, 1,59,51,43,35,27,19,11, 3,
    61,53,45,37,29,21,13, 5,63,55,47,39,31,23,15, 7
};

static const quint8 FP_TABLE[64] = {
    40, 8,48,16,56,24,64,32,39, 7,47,15,55,23,63,31,
    38, 6,46,14,54,22,62,30,37, 5,45,13,53,21,61,29,
    36, 4,44,12,52,20,60,28,35, 3,43,11,51,19,59,27,
    34, 2,42,10,50,18,58,26,33, 1,41, 9,49,17,57,25
};

static const quint8 E_TABLE[48] = {
    32, 1, 2, 3, 4, 5, 4, 5, 6, 7, 8, 9,
     8, 9,10,11,12,13,12,13,14,15,16,17,
    16,17,18,19,20,21,20,21,22,23,24,25,
    24,25,26,27,28,29,28,29,30,31,32, 1
};

static const quint8 P_TABLE[32] = {
    16, 7,20,21,29,12,28,17, 1,15,23,26, 5,18,31,10,
     2, 8,24,14,32,27, 3, 9,19,13,30, 6,22,11, 4,25
};

static const quint8 PC1_TABLE[56] = {
    57,49,41,33,25,17, 9, 1,58,50,42,34,26,18,
    10, 2,59,51,43,35,27,19,11, 3,60,52,44,36,
    63,55,47,39,31,23,15, 7,62,54,46,38,30,22,
    14, 6,61,53,45,37,29,21,13, 5,28,20,12, 4
};

static const quint8 PC2_TABLE[48] = {
    14,17,11,24, 1, 5, 3,28,15, 6,21,10,
    23,19,12, 4,26, 8,16, 7,27,20,13, 2,
    41,52,31,37,47,55,30,40,51,45,33,48,
    44,49,39,56,34,53,46,42,50,36,29,32
};

static const quint8 SHIFT_TABLE[16] = {1,1,2,2,2,2,2,2,1,2,2,2,2,2,2,1};

static const quint8 S_BOXES[8][64] = {
    {14, 4,13, 1, 2,15,11, 8, 3,10, 6,12, 5, 9, 0, 7,
      0,15, 7, 4,14, 2,13, 1,10, 6,12,11, 9, 5, 3, 8,
      4, 1,14, 8,13, 6, 2,11,15,12, 9, 7, 3,10, 5, 0,
     15,12, 8, 2, 4, 9, 1, 7, 5,11, 3,14,10, 0, 6,13},
    {15, 1, 8,14, 6,11, 3, 4, 9, 7, 2,13,12, 0, 5,10,
      3,13, 4, 7,15, 2, 8,14,12, 0, 1,10, 6, 9,11, 5,
      0,14, 7,11,10, 4,13, 1, 5, 8,12, 6, 9, 3, 2,15,
     13, 8,10, 1, 3,15, 4, 2,11, 6, 7,12, 0, 5,14, 9},
    {10, 0, 9,14, 6, 3,15, 5, 1,13,12, 7,11, 4, 2, 8,
     13, 7, 0, 9, 3, 4, 6,10, 2, 8, 5,14,12,11,15, 1,
     13, 6, 4, 9, 8,15, 3, 0,11, 1, 2,12, 5,10,14, 7,
      1,10,13, 0, 6, 9, 8, 7, 4,15,14, 3,11, 5, 2,12},
    { 7,13,14, 3, 0, 6, 9,10, 1, 2, 8, 5,11,12, 4,15,
     13, 8,11, 5, 6,15, 0, 3, 4, 7, 2,12, 1,10,14, 9,
     10, 6, 9, 0,12,11, 7,13,15, 1, 3,14, 5, 2, 8, 4,
      3,15, 0, 6,10, 1,13, 8, 9, 4, 5,11,12, 7, 2,14},
    { 2,12, 4, 1, 7,10,11, 6, 8, 5, 3,15,13, 0,14, 9,
     14,11, 2,12, 4, 7,13, 1, 5, 0,15,10, 3, 9, 8, 6,
      4, 2, 1,11,10,13, 7, 8,15, 9,12, 5, 6, 3, 0,14,
     11, 8,12, 7, 1,14, 2,13, 6,15, 0, 9,10, 4, 5, 3},
    {12, 1,10,15, 9, 2, 6, 8, 0,13, 3, 4,14, 7, 5,11,
     10,15, 4, 2, 7,12, 9, 5, 6, 1,13,14, 0,11, 3, 8,
      9,14,15, 5, 2, 8,12, 3, 7, 0, 4,10, 1,13,11, 6,
      4, 3, 2,12, 9, 5,15,10,11,14, 1, 7, 6, 0, 8,13},
    { 4,11, 2,14,15, 0, 8,13, 3,12, 9, 7, 5,10, 6, 1,
     13, 0,11, 7, 4, 9, 1,10,14, 3, 5,12, 2,15, 8, 6,
      1, 4,11,13,12, 3, 7,14,10,15, 6, 8, 0, 5, 9, 2,
      6,11,13, 8, 1, 4,10, 7, 9, 5, 0,15,14, 2, 3,12},
    {13, 2, 8, 4, 6,15,11, 1,10, 9, 3,14, 5, 0,12, 7,
      1,15,13, 8,10, 3, 7, 4,12, 5, 6,11, 0,14, 9, 2,
      7,11, 4, 1, 9,12,14, 2, 0, 6,10,13,15, 3, 5, 8,
      2, 1,14, 7, 4,10, 8,13,15,12, 9, 0, 3, 5, 6,11}
};

// Извлечение бита из массива байт (1-индексация, как в стандарте)
inline int getBit(const QByteArray &data, int bit) {
    int byteIdx = (bit - 1) / 8;
    int bitIdx  = 7 - ((bit - 1) % 8);
    if (byteIdx >= data.size()) return 0;
    return (static_cast<quint8>(data[byteIdx]) >> bitIdx) & 1;
}

// Установка бита в массиве байт
inline void setBit(QByteArray &data, int bit, int value) {
    int byteIdx = (bit - 1) / 8;
    int bitIdx  = 7 - ((bit - 1) % 8);
    if (byteIdx >= data.size()) return;
    quint8 b = static_cast<quint8>(data[byteIdx]);
    if (value) b |= (1 << bitIdx);
    else       b &= ~(1 << bitIdx);
    data[byteIdx] = static_cast<char>(b);
}

// Применение перестановочной таблицы
QByteArray permute(const QByteArray &input, const quint8 *table, int outBits) {
    QByteArray output((outBits + 7) / 8, '\0');
    for (int i = 0; i < outBits; ++i) {
        setBit(output, i + 1, getBit(input, table[i]));
    }
    return output;
}

// Левый циклический сдвиг 28-битного значения
quint32 leftShift28(quint32 val, int shifts) {
    val &= 0x0FFFFFFF;
    for (int i = 0; i < shifts; ++i) {
        int top = (val >> 27) & 1;
        val = ((val << 1) & 0x0FFFFFFF) | top;
    }
    return val;
}

// Генерация 16 подключей DES
QVector<QByteArray> desKeySchedule(const QByteArray &key8) {
    QVector<QByteArray> subkeys(16);

    // Применяем PC1 к 64-битному ключу → 56 бит
    QByteArray key56 = permute(key8, PC1_TABLE, 56);

    // Разделяем на C и D (по 28 бит)
    quint32 C = 0, D = 0;
    for (int i = 0; i < 28; ++i) {
        if (getBit(key56, i + 1)) C |= (1 << (27 - i));
        if (getBit(key56, i + 29)) D |= (1 << (27 - i));
    }

    // Генерируем 16 подключей
    for (int round = 0; round < 16; ++round) {
        C = leftShift28(C, SHIFT_TABLE[round]);
        D = leftShift28(D, SHIFT_TABLE[round]);

        // Объединяем C и D обратно в 56 бит
        QByteArray cd56(7, '\0');
        for (int i = 0; i < 28; ++i) {
            setBit(cd56, i + 1, (C >> (27 - i)) & 1);
            setBit(cd56, i + 29, (D >> (27 - i)) & 1);
        }

        // Применяем PC2 → 48 бит
        subkeys[round] = permute(cd56, PC2_TABLE, 48);
    }

    return subkeys;
}

// DES F-функция
QByteArray desF(const QByteArray &R, const QByteArray &subkey) {
    // 1. Расширение E: 32 → 48 бит
    QByteArray expanded = permute(R, E_TABLE, 48);

    // 2. XOR с подключом
    for (int i = 0; i < 6; ++i) {
        expanded[i] = static_cast<char>(
            static_cast<quint8>(expanded[i]) ^ static_cast<quint8>(subkey[i])
        );
    }

    // 3. S-boxes: 48 → 32 бит
    QByteArray sboxOut(4, '\0');
    for (int i = 0; i < 8; ++i) {
        // Извлекаем 6 бит
        int bits[6];
        for (int j = 0; j < 6; ++j) {
            bits[j] = getBit(expanded, i * 6 + j + 1);
        }
        int row = (bits[0] << 1) | bits[5];
        int col = (bits[1] << 3) | (bits[2] << 2) | (bits[3] << 1) | bits[4];
        int val = S_BOXES[i][row * 16 + col];

        // Записываем 4 бита результата
        for (int j = 0; j < 4; ++j) {
            setBit(sboxOut, i * 4 + j + 1, (val >> (3 - j)) & 1);
        }
    }

    // 4. Перестановка P
    return permute(sboxOut, P_TABLE, 32);
}

// DES: шифрование/дешифрование одного блока (8 байт)
QByteArray desProcessBlock(const QByteArray &block, const QVector<QByteArray> &subkeys, bool decrypt) {
    // 1. Начальная перестановка IP
    QByteArray data = permute(block, IP_TABLE, 64);

    // Разделяем на L и R (по 32 бита)
    QByteArray L = data.left(4);
    QByteArray R = data.mid(4, 4);

    // 2. 16 раундов Feistel
    for (int round = 0; round < 16; ++round) {
        int keyIdx = decrypt ? (15 - round) : round;
        QByteArray fOut = desF(R, subkeys[keyIdx]);

        // newR = L XOR f(R, K)
        QByteArray newR(4, '\0');
        for (int i = 0; i < 4; ++i) {
            newR[i] = static_cast<char>(
                static_cast<quint8>(L[i]) ^ static_cast<quint8>(fOut[i])
            );
        }

        L = R;
        R = newR;
    }

    // 3. Финальная перестановка: R + L (обратный порядок!)
    QByteArray preOutput = R + L;
    return permute(preOutput, FP_TABLE, 64);
}

} // anonymous namespace

QByteArray SnmpClient::encryptScopedPduDes(const QByteArray &plain,
                                            const QByteArray &privKey,
                                            int engineBoots,
                                            QByteArray &salt)
{
    if (privKey.size() < 16) {
        qWarning() << "[SnmpClient] encryptScopedPduDes: privKey короче 16 байт";
        return QByteArray();
    }

    QByteArray desKey = privKey.left(8);
    QByteArray preIV  = privKey.mid(8, 8);

    salt = buildDesSalt(engineBoots);

    // IV = preIV XOR salt
    QByteArray iv(8, '\0');
    for (int i = 0; i < 8; ++i) {
        iv[i] = static_cast<char>(
            static_cast<quint8>(preIV[i]) ^ static_cast<quint8>(salt[i])
        );
    }

    // Padding до кратного 8
    QByteArray padded = plain;
    int padLen = (8 - (plain.size() % 8)) % 8;
    if (padLen > 0) {
        padded.append(QByteArray(padLen, '\0'));
    }

    // Генерируем расписание ключей
    QVector<QByteArray> subkeys = desKeySchedule(desKey);

    // DES-CBC
    QByteArray cipher;
    cipher.reserve(padded.size());
    QByteArray feedback = iv;

    for (int i = 0; i < padded.size(); i += 8) {
        QByteArray block = padded.mid(i, 8);
        // XOR с feedback
        for (int j = 0; j < 8; ++j) {
            block[j] = static_cast<char>(
                static_cast<quint8>(block[j]) ^ static_cast<quint8>(feedback[j])
            );
        }
        QByteArray encrypted = desProcessBlock(block, subkeys, false);
        cipher.append(encrypted);
        feedback = encrypted;
    }

    return cipher;
}

QByteArray SnmpClient::decryptScopedPduDes(const QByteArray &cipher,
                                            const QByteArray &privKey,
                                            int engineBoots,
                                            const QByteArray &salt)
{
    Q_UNUSED(engineBoots);  // ✅ Убираем warning

    if (privKey.size() < 16) {
        qWarning() << "[SnmpClient] decryptScopedPduDes: privKey короче 16 байт";
        return QByteArray();
    }

    if (salt.size() != 8) {
        qWarning() << "[SnmpClient] decryptScopedPduDes: salt должен быть 8 байт";
        return QByteArray();
    }

    if (cipher.size() % 8 != 0) {
        qWarning() << "[SnmpClient] decryptScopedPduDes: длина шифротекста не кратна 8";
        return QByteArray();
    }

    QByteArray desKey = privKey.left(8);
    QByteArray preIV  = privKey.mid(8, 8);

    // IV = preIV XOR salt
    QByteArray iv(8, '\0');
    for (int i = 0; i < 8; ++i) {
        iv[i] = static_cast<char>(
            static_cast<quint8>(preIV[i]) ^ static_cast<quint8>(salt[i])
        );
    }

    QVector<QByteArray> subkeys = desKeySchedule(desKey);

    // DES-CBC decrypt
    QByteArray plain;
    plain.reserve(cipher.size());
    QByteArray feedback = iv;

    for (int i = 0; i < cipher.size(); i += 8) {
        QByteArray block = cipher.mid(i, 8);
        QByteArray decrypted = desProcessBlock(block, subkeys, true);
        // XOR с feedback
        for (int j = 0; j < 8; ++j) {
            decrypted[j] = static_cast<char>(
                static_cast<quint8>(decrypted[j]) ^ static_cast<quint8>(feedback[j])
            );
        }
        plain.append(decrypted);
        feedback = block;
    }

    return plain;
}

