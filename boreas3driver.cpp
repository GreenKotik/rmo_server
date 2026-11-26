#include "boreas3driver.h"
#include <cmath>

// ============================================================================
// ✅ OID-ы для Boreas 3
// ============================================================================
const QString Boreas3Driver::OID_BASE = ".1.3.6.1.4.1.61858";

const QString Boreas3Driver::OID_TEMP[4] = {
    ".1.3.6.1.4.1.61858.5.1.1.2.0",
    ".1.3.6.1.4.1.61858.5.1.2.2.0",
    ".1.3.6.1.4.1.61858.5.1.3.2.0",
    ".1.3.6.1.4.1.61858.5.1.4.2.0"
};

const QString Boreas3Driver::OID_ALARM[4] = {
    ".1.3.6.1.4.1.61858.5.1.1.1.0",
    ".1.3.6.1.4.1.61858.5.1.2.1.0",
    ".1.3.6.1.4.1.61858.5.1.3.1.0",
    ".1.3.6.1.4.1.61858.5.1.4.1.0"
};

// ============================================================================
// КОНСТРУКТОР / ДЕСТРУКТОР
// ============================================================================

Boreas3Driver::Boreas3Driver(int deviceId, QObject *parent)
    : IDeviceDriver(deviceId, parent)
    , m_port(161)
    , m_community("public")
{
    qDebug() << "[Boreas3Driver] Создан драйвер для deviceId:" << deviceId;
}

Boreas3Driver::~Boreas3Driver()
{
    qDebug() << "[Boreas3Driver] Деструктор вызван для deviceId:" << m_deviceId;
    disconnect();
}

// ============================================================================
// ПАРАМЕТРЫ ПОДКЛЮЧЕНИЯ И НАСТРОЙКИ
// ============================================================================

void Boreas3Driver::setConnectionParams(const EquipmentConnection &conn)
{
    m_ip   = conn.ipAddress;
    m_port = conn.port > 0 ? conn.port : 161;

    // ✅ Выбор версии: если в конфиге включён SNMPv3 — используем его
    m_useV3 = conn.snmpV3Enabled;

    if (m_useV3) {
        m_v3User.username     = conn.snmpV3Username;
        m_v3User.authProtocol = conn.snmpV3AuthProtocol;   // "MD5" / "SHA"
        m_v3User.authPassword = conn.snmpV3AuthPassword;
        m_v3User.privProtocol = conn.snmpV3PrivProtocol;   // "DES" / "AES"
        m_v3User.privPassword = conn.snmpV3PrivPassword;

        // Пытаемся получить engineID через SNMPv1 (если community известен)
/*        if (!conn.snmpV1CommunityRead.isEmpty()) {
            SnmpClient probe;
            QVariant engineIdVal;
            if (probe.get(conn.ipAddress, conn.port, conn.snmpV1CommunityRead,
                          "1.3.6.1.6.3.10.2.1.1.0", engineIdVal, 2000)) {
                m_v3User.engineId = engineIdVal.toByteArray();
                qDebug() << "[Boreas3Driver] engineID получен через SNMPv1:"
                         << m_v3User.engineId.toHex();
            } else {
                qWarning() << "[Boreas3Driver] Не удалось получить engineID через SNMPv1:"
                           << probe.lastError();
            }
        }*/

        m_v3User.engineId = QByteArray::fromHex("8000F1A203049162C43274"); // ← вставьте реальный Engine ID
//        m_v3User.engineId = QByteArray::fromHex("000000000000000000000002"); // ← вставьте реальный Engine ID

        // securityLevel:
        //   0 = noAuthNoPriv (только username)
        //   1 = authNoPriv   (auth-пароль задан)
        //   2 = authPriv     (auth + priv-пароли заданы)
        if (m_v3User.authPassword.isEmpty()) {
            m_v3User.securityLevel = 0;
        } else if (m_v3User.privPassword.isEmpty()) {
            m_v3User.securityLevel = 1;
        } else {
            m_v3User.securityLevel = 2;
        }
        if (m_v3User.securityLevel == 2
            && m_v3User.privProtocol.compare("AES", Qt::CaseInsensitive) != 0) {
            qWarning() << "[Boreas3Driver] privProtocol" << m_v3User.privProtocol
                       << "не поддерживается (только AES-128)";
            // можно понизить до authNoPriv или оставить как есть — решать вам
        }

        m_v3Discovered = false;   // при смене параметров — discovery заново

        qDebug() << "[Boreas3Driver] Параметры SNMPv3:"
                 << "IP=" << m_ip
                 << "Port=" << m_port
                 << "User=" << m_v3User.username
                 << "Auth=" << m_v3User.authProtocol
                 << "Priv=" << m_v3User.privProtocol
                 << "Level=" << m_v3User.securityLevel;
    } else {
        m_community = conn.snmpV1CommunityRead.isEmpty()
                      ? "public" : conn.snmpV1CommunityRead;
        qDebug() << "[Boreas3Driver] Параметры SNMPv1:"
                 << "IP=" << m_ip
                 << "Port=" << m_port
                 << "Community=" << m_community;
    }
}

void Boreas3Driver::setDeviceSettings(const QJsonObject &settings)
{
    m_settings = settings;

    QJsonArray sensors = m_settings.value("sensors").toArray();
    qDebug() << "[Boreas3Driver] setDeviceSettings: датчиков =" << sensors.size();
}

// ============================================================================
// ✅ ПОДКЛЮЧЕНИЕ (только проверка конфигурации)
//
// Реальная проверка доступности устройства происходит в poll() через
// retry + early exit. Это экономит 2 секунды при каждом connect()
// и устраняет дублирование работы.
// ============================================================================
bool Boreas3Driver::connect()
{
    if (m_ip.isEmpty()) {
        qWarning() << "[Boreas3Driver] IP-адрес не указан!";
        m_connected = false;
        return false;
    }
    if (m_port <= 0 || m_port > 65535) {
        qWarning() << "[Boreas3Driver] Неверный порт:" << m_port;
        m_connected = false;
        return false;
    }



    // ✅ Для SNMPv3 — проверка доступности через discovery (внутри getV3)
    if (m_useV3) {
        QVariant testVal;
        if (!m_snmp.getV3(m_ip, m_port, m_v3User,
                          OID_TEMP[0], testVal, 2000)) {
            qWarning() << "[Boreas3Driver] SNMPv3 connect не удался:"
                       << m_snmp.lastError();
            m_connected = false;
            return false;
        }
        m_v3Discovered = true;
    }

    m_connected = true;
    emit connected(m_deviceId);

    qDebug() << "[Boreas3Driver] Конфигурация подключения OK:"
             << "IP=" << m_ip << "Port=" << m_port
             << (m_useV3 ? QString("SNMPv3 user=%1 level=%2")
                              .arg(m_v3User.username)
                              .arg(m_v3User.securityLevel)
                         : QString("SNMPv1 community=%1").arg(m_community));



    return true;
}

void Boreas3Driver::disconnect()
{
    m_connected = false;
    emit disconnected(m_deviceId);
    qDebug() << "[Boreas3Driver] Отключено";
}

// ============================================================================
// ОПРОС
// ============================================================================

std::shared_ptr<IDeviceData> Boreas3Driver::poll()
{
    // ✅ Проверка состояния перед опросом
    if (!m_connected || m_ip.isEmpty()) {
        qWarning() << "[Boreas3Driver] Устройство не подключено или IP не указан!";
        auto errorData = std::make_shared<TemperaturaData>(m_deviceId);
        errorData->setConnectionError();
        return errorData;
    }

    auto data = std::make_shared<TemperaturaData>(m_deviceId);
    QJsonArray sensors = m_settings.value("sensors").toArray();

    bool anyRequestFailed = false;
    QStringList protocolParts;  // Протокол опроса

    // ✅ НАСТРОЙКИ ОПРОСА
    //    timeout = 2000 мс — достаточно
    //    retries = 3 — даём устройству 3 шанса ответить
    const int SNMP_TIMEOUT = 2000;
    const int SNMP_RETRIES = 3;

    // ✅ Флаг early exit: если хоть один OID не ответил за все попытки —
    //    выходим из цикла, не опрашивая остальные.
    //    Это экономит до 27 секунд при реальной потере связи.
    bool connectionLost = false;

    for (int i = 0; i < 4; ++i) {
        // ✅ Проверка на потерю связи во время опроса
        if (!m_connected) {
            qWarning() << "[Boreas3Driver] Подключение потеряно во время опроса";
            data->errors.addCode(250);
            return data;
        }

        // -------------------------------------------------------------------
        // Определяем тип датчика
        // -------------------------------------------------------------------
        QString sensorType = "Нет";
        if (i < sensors.size()) {
            QJsonObject sensorObj = sensors[i].toObject();
            sensorType = sensorObj.value("type").toString("Нет");
        }

        // ✅ Если тип == "Нет" — пропускаем датчик полностью
        if (sensorType == "Нет") {
            data->temperatures[i] = qQNaN();
            data->alarms[i] = 0;
            continue;
        }

        // -------------------------------------------------------------------
        // ✅ EARLY EXIT: если связь уже потеряна на предыдущем OID —
        //    не опрашиваем остальные, сразу помечаем как NaN
        // -------------------------------------------------------------------
        if (connectionLost) {
            qWarning() << "[Boreas3Driver] Early exit: связь потеряна, пропускаем датчик" << (i + 1);
            data->temperatures[i] = qQNaN();
            data->alarms[i] = 0;
            protocolParts << QString("%1 : SKIP").arg(OID_TEMP[i]);
            protocolParts << QString("%1 : SKIP").arg(OID_ALARM[i]);
            continue;
        }

        // -------------------------------------------------------------------
        // Читаем температуру с N повторными попытками
        // -------------------------------------------------------------------
        QVariant tempResult;
        bool ok = false;
        int retries = SNMP_RETRIES;
        while (retries-- > 0) {
            ok = snmpGet(OID_TEMP[i], tempResult, SNMP_TIMEOUT);
            if (ok) break;
            qWarning() << "[Boreas3Driver] Попытка опроса температуры" << (i + 1)
                       << "неудачна, осталось попыток:" << retries
                       << "причина:" << m_snmp.lastError();
        }

        if (!ok) {
            qWarning() << "[Boreas3Driver] Ошибка опроса температуры" << (i + 1)
                       << "после" << SNMP_RETRIES << "попыток. Причина:" << m_snmp.lastError();
            anyRequestFailed = true;
            data->temperatures[i] = qQNaN();
            protocolParts << QString("%1 : ERROR").arg(OID_TEMP[i]);

            // ✅ EARLY EXIT: помечаем, что связь потеряна
            connectionLost = true;
            continue;
        }

        double rawTemp = tempResult.toDouble() * TEMP_MULTIPLIER;
        data->temperatures[i] = rawTemp;
        qDebug() << "[Boreas3Driver] Датчик" << (i + 1)
                 << "тип:" << sensorType
                 << "сырая температура:" << rawTemp;

        protocolParts << QString("%1 : %2").arg(OID_TEMP[i]).arg(rawTemp, 0, 'f', 2);

        // -------------------------------------------------------------------
        // Читаем статус датчика с N повторными попытками
        // -------------------------------------------------------------------
        QVariant alarmResult;
        bool alarmOk = false;
        int alarmRetries = SNMP_RETRIES;
        while (alarmRetries-- > 0) {
            alarmOk = snmpGet(OID_ALARM[i], alarmResult, SNMP_TIMEOUT);
            if (alarmOk) break;
        }

        if (!alarmOk) {
            qWarning() << "[Boreas3Driver] Ошибка опроса статуса" << (i + 1)
                       << "после" << SNMP_RETRIES << "попыток";
            anyRequestFailed = true;
            protocolParts << QString("%1 : ERROR").arg(OID_ALARM[i]);

            // ✅ EARLY EXIT: помечаем, что связь потеряна
            connectionLost = true;
            continue;
        }

        int status = alarmResult.toInt();
        data->alarms[i] = status;
        protocolParts << QString("%1 : %2").arg(OID_ALARM[i]).arg(status);

        if (status != 1) {
            data->errors.addCode(633 + i);  // Неисправность датчика
            qWarning() << "[Boreas3Driver] Датчик" << (i + 1)
                       << "неисправен (статус:" << status << ")";
        }
    }

    // ✅ Применяем поправки и проверяем пределы
    applySettingsAndCheckLimits(data);

    // ✅ Сохраняем строку протокола в структуру
    data->protocol = protocolParts.join("; ");
    qDebug() << "[Boreas3Driver] Протокол опроса:" << data->protocol;

    // ✅ Общая ошибка "нет связи", если что-то не ответило
    if (anyRequestFailed) {
        data->errors.addCode(250);
    }

    emit pollCompleted(m_deviceId, data);
    return data;
}

// ============================================================================
// ✅ ПРИМЕНЕНИЕ ПОПРАВОК И ПРОВЕРКА ПРЕДЕЛОВ
// ============================================================================
void Boreas3Driver::applySettingsAndCheckLimits(std::shared_ptr<TemperaturaData> &data)
{
    QJsonArray sensors = m_settings.value("sensors").toArray();

    for (int i = 0; i < 4; ++i) {
        // Пропускаем датчики, у которых нет данных
        if (std::isnan(data->temperatures[i])) {
            continue;
        }

        if (i >= sensors.size()) continue;

        QJsonObject sensorObj = sensors[i].toObject();

        QString sensorType = sensorObj.value("type").toString("Нет");
        if (sensorType == "Нет") continue;

        // --- Применяем поправку ---
        double popravka = sensorObj.value("popravka").toDouble(0.0);
        double corrected = data->temperatures[i] + popravka;
        data->temperatures[i] = corrected;

        // --- Проверка верхнего предела ---
        bool topEnabled = sensorObj.value("topPredelEnabled").toBool(false);
        if (topEnabled) {
            double topPredel = sensorObj.value("topPredel").toDouble(0.0);
            if (corrected > topPredel) {
                data->errors.addCode(ALARM_TOP_BASE + i);
                qWarning() << "[Boreas3Driver] Датчик" << (i + 1)
                           << "превысил верхний предел:"
                           << corrected << ">" << topPredel;
            }
        }

        // --- Проверка нижнего предела ---
        bool bottomEnabled = sensorObj.value("bottomPredelEnabled").toBool(false);
        if (bottomEnabled) {
            double bottomPredel = sensorObj.value("bottomPredel").toDouble(0.0);
            if (corrected < bottomPredel) {
                data->errors.addCode(ALARM_BOTTOM_BASE + i);
                qWarning() << "[Boreas3Driver] Датчик" << (i + 1)
                           << "ниже нижнего предела:"
                           << corrected << "<" << bottomPredel;
            }
        }
    }
}

// boreas3driver.cpp
bool Boreas3Driver::snmpGet(const QString &oid, QVariant &result, int timeoutMs)
{
    if (m_useV3) {
        return m_snmp.getV3(m_ip, m_port, m_v3User, oid, result, timeoutMs);
    }
    return m_snmp.get(m_ip, m_port, m_community, oid, result, timeoutMs);
}

// ============================================================================
// КОМАНДЫ
// ============================================================================

bool Boreas3Driver::executeCommand(const ControlCommand &cmd)
{
    Q_UNUSED(cmd);
    qWarning() << "[Boreas3Driver] Устройство не поддерживает команды управления";
    emit commandExecuted(m_deviceId, false, "Команды не поддерживаются");
    return false;
}
