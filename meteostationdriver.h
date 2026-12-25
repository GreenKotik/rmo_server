#ifndef METEOSTATIONDRIVER_H
#define METEOSTATIONDRIVER_H

#include "idevicedriver.h"
#include "devicedata.h"
#include "modbusclient.h"
#include <QByteArray>

class MeteostationDriver : public IDeviceDriver
{
    Q_OBJECT
public:
    explicit MeteostationDriver(int deviceId, QObject *parent = nullptr);
    ~MeteostationDriver() override;

    bool connect() override;
    void disconnect() override;
    void setConnectionParams(const EquipmentConnection &conn) override;
    std::shared_ptr<IDeviceData> poll() override;
    bool executeCommand(const ControlCommand &cmd) override;

private:
    ModbusClient m_modbus;

    // --- Сохранённые параметры подключения ---
    QString m_interface;      // "TCP/IP", "Modbus RTU", "RS-485", "RS-232", "RS-422"
    QString m_ip;
    int     m_port = 502;
    quint8  m_slaveId = 1;
    QString m_comPort;
    int     m_baudRate = 9600;
    int     m_dataBits = 8;
    QString m_parity = "None";
    int     m_stopBits = 1;

    bool m_connected = false;

    // --- Адреса TEPLOLUXE 2000 (v1.3) ---
    static constexpr quint16 REG_DO_MASK      = 0;
    static constexpr quint16 REG_DI_MASK      = 1;
    static constexpr quint16 REG_T1           = 16;
    static constexpr quint16 REG_T2           = 18;
    static constexpr quint16 REG_T3           = 20;
    static constexpr quint16 REG_T4           = 22;
    static constexpr quint16 REG_ADC_ERROR    = 30;
    static constexpr quint16 REG_V_BATTERY    = 39;
    static constexpr quint16 REG_WORK_MODE    = 41;
    static constexpr quint16 REG_STATUS_ROOF  = 42;
    static constexpr quint16 COIL_DO1         = 256;
};

#endif // METEOSTATIONDRIVER_H
