#include "meteostationdriver.h"
#include "alarmregistry.h"
#include "basedocwidget.h"
#include <QDateTime>
#include <QDebug>
#include <cstring>

MeteostationDriver::MeteostationDriver(int deviceId, QObject *parent)
    : IDeviceDriver(deviceId, parent)
{
    qDebug() << "[MeteostationDriver] Создан для deviceId:" << deviceId;
}

MeteostationDriver::~MeteostationDriver() { disconnect(); }

void MeteostationDriver::setConnectionParams(const EquipmentConnection &conn)
{
    m_interface = conn.connectionInterface;
    m_ip        = conn.ipAddress;
    m_port      = conn.port > 0 ? conn.port : 502;
    m_slaveId   = conn.address.toUInt() > 0 ? conn.address.toUInt() : 1;

    m_comPort  = conn.comPort;
    m_baudRate = conn.baudRate > 0 ? conn.baudRate : 9600;
    m_dataBits = conn.dataBits > 0 ? conn.dataBits : 8;
    m_parity   = conn.parity.isEmpty() ? "None" : conn.parity;
    m_stopBits = conn.stopBits > 0 ? conn.stopBits : 1;
}

bool MeteostationDriver::connect()
{
    const bool isTcp = (m_interface == "TCP/IP" || m_interface == "Modbus TCP");
    const bool isRtu = (m_interface == "Modbus RTU" || m_interface == "RS-485"
                        || m_interface == "RS-232" || m_interface == "RS-422");

    if (isTcp) {
        if (m_ip.isEmpty()) {
            qWarning() << "[MeteostationDriver] TCP: не задан IP";
            m_connected = false;
            return false;
        }
        if (!m_modbus.connectTcp(m_ip, m_port, 2000)) {
            qWarning() << "[MeteostationDriver] TCP connect failed:" << m_modbus.lastError();
            m_connected = false;
            return false;
        }
    } else if (isRtu) {
        if (m_comPort.isEmpty()) {
            qWarning() << "[MeteostationDriver] RTU: не задан COM-порт";
            m_connected = false;
            return false;
        }
        QSerialPort::DataBits db = (m_dataBits == 7) ? QSerialPort::Data7 : QSerialPort::Data8;
        QSerialPort::Parity par = QSerialPort::NoParity;
        if (m_parity == "Even") par = QSerialPort::EvenParity;
        else if (m_parity == "Odd") par = QSerialPort::OddParity;
        QSerialPort::StopBits sb = (m_stopBits == 2) ? QSerialPort::TwoStop : QSerialPort::OneStop;

        if (!m_modbus.connectRtu(m_comPort, m_baudRate, db, par, sb, 2000)) {
            qWarning() << "[MeteostationDriver] RTU connect failed:" << m_modbus.lastError();
            m_connected = false;
            return false;
        }
    } else {
        qWarning() << "[MeteostationDriver] Неизвестный интерфейс:" << m_interface;
        m_connected = false;
        return false;
    }

    m_connected = true;
    emit connected(m_deviceId);
    return true;
}

void MeteostationDriver::disconnect()
{
    m_modbus.disconnect();
    m_connected = false;
    emit disconnected(m_deviceId);
}

// TEPLOLUXE: _TFloat little-endian (младший регистр первый).
// ModbusClient::registersToFloat(high, low) — Big-Endian, поэтому передаём
// high = второй регистр, low = первый.
static float regsToFloatTEPLOLUXE(const QVector<quint16> &regs, int idx)
{
    return ModbusClient::registersToFloat(regs[idx + 1], regs[idx]);
}

std::shared_ptr<IDeviceData> MeteostationDriver::poll()
{
    auto data = std::make_shared<MeteostationData>(m_deviceId);
    data->timestamp = QDateTime::currentDateTime();

    if (!m_connected) {
        data->setConnectionError();
        return data;
    }

    // 1. T1..T4 (адреса 16..23, 8 регистров подряд)
    QVector<quint16> regs;
    if (!m_modbus.readHoldingRegisters(m_slaveId, REG_T1, 8, regs, 1000)) {
        data->errors.addCode(250);
        emit pollCompleted(m_deviceId, data);
        return data;
    }
    data->temperature[0] = regsToFloatTEPLOLUXE(regs, 0);
    data->temperature[1] = regsToFloatTEPLOLUXE(regs, 2);
    data->temperature[2] = regsToFloatTEPLOLUXE(regs, 4);
    data->temperature[3] = regsToFloatTEPLOLUXE(regs, 6);

    // 2. Маска DO (адрес 0)
    QVector<quint16> doReg;
    if (m_modbus.readHoldingRegisters(m_slaveId, REG_DO_MASK, 1, doReg, 1000)) {
        quint16 mask = doReg[0];
        for (int i = 0; i < 5; ++i)
            data->relayState[i] = (mask >> i) & 1;
    }

    // 3. Статус «Кровля» DO1 (адрес 42): биты 6=вода, 7=осадки
    QVector<quint16> statReg;
    if (m_modbus.readHoldingRegisters(m_slaveId, REG_STATUS_ROOF, 1, statReg, 1000)) {
        quint16 st = statReg[0];
        data->water         = (st >> 6) & 1;
        data->precipitation = (st >> 7) & 1;
    }

    // 4. Ошибки ADC (адрес 30)
    QVector<quint16> adcErr;
    if (m_modbus.readHoldingRegisters(m_slaveId, REG_ADC_ERROR, 1, adcErr, 1000))
        data->adcErrorMask = adcErr[0];

    // 5. Батарея (адрес 39, 2 рег.)
    QVector<quint16> batRegs;
    if (m_modbus.readHoldingRegisters(m_slaveId, REG_V_BATTERY, 2, batRegs, 1000))
        data->batteryVoltage = regsToFloatTEPLOLUXE(batRegs, 0);

    // 6. Режим работы (адрес 41)
    QVector<quint16> modeReg;
    if (m_modbus.readHoldingRegisters(m_slaveId, REG_WORK_MODE, 1, modeReg, 1000))
        data->workMode = modeReg[0];

    emit pollCompleted(m_deviceId, data);
    return data;
}

bool MeteostationDriver::executeCommand(const ControlCommand &cmd)
{
    Q_UNUSED(cmd);
    emit commandExecuted(m_deviceId, false, "Команды не реализованы");
    return false;
}
