#include "meteostationwidget.h"
#include "ui_meteostationform.h"
#include "databasemanager.h"
#include "alarmregistry.h"
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QFileInfo>
#include <QMessageBox>
#include <QDebug>

MeteostationWidget::MeteostationWidget(QWidget *parent)
    : BaseDocWidget(parent), ui(new Ui::MeteostationForm)
{
    ui->setupUi(this);
    setWindowTitle("Метеостанция");

    // Инициализация полей в состояние "Нет данных"
    ui->lblT1->setText("--.-");
    ui->lblT2->setText("--.-");
    ui->lblT3->setText("--.-");
    ui->lblT4->setText("--.-");
    ui->lblBattery->setText("--.-");
    ui->lblWorkMode->setText("--");
    ui->lblAdcError->setText("--");
    ui->lblPrecip->setText("—");
    ui->lblWater->setText("—");

    for (int i = 0; i < 5; ++i) {
        // Предполагается, что в UI есть lblRelay1..lblRelay5
        // Если нет — уберите этот цикл
    }
}

MeteostationWidget::~MeteostationWidget()
{
    delete ui;
}

QSize MeteostationWidget::documentFixedSize() const
{
    return QSize(475, 240);
}

void MeteostationWidget::loadFromFile(const QString &filePath)
{
    loadFromFilePreserveSections(filePath);
}

void MeteostationWidget::saveToFile()
{
    if (m_filePath.isEmpty()) {
        QMessageBox::warning(this, "Ошибка",
            "Путь к файлу не задан. Используйте 'Сохранить как...'");
        return;
    }
    if (saveToFilePreserveSections(m_filePath)) {
        setModified(false);
        setWindowTitle(QFileInfo(m_filePath).completeBaseName() + ".met");
    } else {
        QMessageBox::warning(this, "Ошибка",
            "Не удалось сохранить файл: " + m_filePath);
    }
}

void MeteostationWidget::processDocClientData(const QJsonObject &data)
{
    if (data.value("action").toString() == "MeteostationDataUpdate") {
        const QJsonObject payload = data.value("data").toObject();
        const bool writeToDb = payload.value("write_to_db").toBool(false);

        if (writeToDb && !m_filePath.isEmpty()) {
            const bool ok = DatabaseManager::instance().logDocumentData(
                m_filePath, 5, payload);
            if (!ok) {
                qWarning() << "[MeteostationWidget/CLIENT] ❌ Не удалось записать в БД";
            }
        }
    }
}

QJsonObject MeteostationWidget::getDocumentParameters() const
{
    return QJsonObject();
}

void MeteostationWidget::setDocumentParameters(const QJsonObject &params)
{
    Q_UNUSED(params);
}

// ============================================================================
// Перехват данных от драйвера
// ============================================================================
void MeteostationWidget::processPollResult(int chainId, int deviceIndex,
                                           std::shared_ptr<IDeviceData> data)
{
    BaseDocWidget::processPollResult(chainId, deviceIndex, data);
    if (!data) return;

    if (auto meteodata = std::dynamic_pointer_cast<MeteostationData>(data)) {
        // ✅ Правильный вызов update() с лямбдой
        m_dataBuffer.update([meteodata](MeteostationData &kData) {
            for (int i = 0; i < 4; ++i)
                kData.temperature[i] = meteodata->temperature[i];
            kData.precipitation = meteodata->precipitation;
            kData.water = meteodata->water;
            for (int i = 0; i < 5; ++i)
                kData.relayState[i] = meteodata->relayState[i];
            kData.batteryVoltage = meteodata->batteryVoltage;
            kData.workMode = meteodata->workMode;
            kData.adcErrorMask = meteodata->adcErrorMask;
            kData.errors = meteodata->errors;
            kData.timestamp = meteodata->timestamp;
        });
    }
}

// ============================================================================
// Обновление UI из буфера
// ============================================================================
void MeteostationWidget::updateUIFromBuffer()
{
    MeteostationData currentData = m_dataBuffer.getLatest();
    currentData.timestamp = lastCycleTime();

    // --- Обновление UI ---
    ui->lblT1->setText(QString::number(currentData.temperature[0], 'f', 2));
    ui->lblT2->setText(QString::number(currentData.temperature[1], 'f', 2));
    ui->lblT3->setText(QString::number(currentData.temperature[2], 'f', 2));
    ui->lblT4->setText(QString::number(currentData.temperature[3], 'f', 2));

    ui->lblBattery->setText(QString::number(currentData.batteryVoltage, 'f', 2) + " В");
    ui->lblWorkMode->setText(QString::number(currentData.workMode));
    ui->lblAdcError->setText(QString::number(currentData.adcErrorMask));

    ui->lblPrecip->setText(currentData.precipitation ? "ДА" : "нет");
    ui->lblPrecip->setStyleSheet(currentData.precipitation
        ? "color: #0066cc; font-weight: bold;"
        : "color: gray;");

    ui->lblWater->setText(currentData.water ? "ДА" : "нет");
    ui->lblWater->setStyleSheet(currentData.water
        ? "color: #0066cc; font-weight: bold;"
        : "color: gray;");

    for (int i = 0; i < 5; ++i) {
        QLabel *lbl = findChild<QLabel*>(QString("lblRelay%1").arg(i + 1));
        if (lbl) {
            lbl->setText(currentData.relayState[i] ? "ВКЛ" : "ВЫКЛ");
            lbl->setStyleSheet(currentData.relayState[i]
                ? "color: green; font-weight: bold;"
                : "color: gray;");
        }
    }

    // --- Агрегация ошибок ---
    QString errorsAll = buildErrorsAllString();   // или currentData.errors.toString()
    // ВАЖНО: buildErrorsAllString() собирает по m_deviceErrors (заполняется в BaseDocWidget::processPollResult).
    // currentData.errors.toString() — ошибки только последнего опроса.
    // Для единообразия с Peredatchik/Modulator используем buildErrorsAllString().

    // --- Определяем, пора ли писать в БД ---
    bool writeToDb = shouldWriteToDb(errorsAll);

    // --- Собираем payload один раз ---
    QJsonObject payload = currentData.toJson();
    payload["ErrorsAll"] = errorsAll;
    payload["write_to_db"] = writeToDb;

    // --- Запись в БД ---
    if (writeToDb && !m_filePath.isEmpty()) {
        const bool ok = DatabaseManager::instance().logDocumentData(m_filePath, 5, payload);
        if (!ok) {
            qWarning() << "[MeteostationWidget] ❌ Не удалось записать в БД";
        }
    }

    // --- Рассылка клиентам ---
    QJsonObject networkPayload;
    networkPayload["action"] = "MeteostationDataUpdate";
    networkPayload["data"] = payload;
    broadcastDocUpdate(networkPayload);

    // --- Финализация цикла ---
    finalizePollCycle();
}

void MeteostationWidget::onFileLoaded()
{
    qDebug() << "[MeteostationWidget] onFileLoaded для:" << m_filePath;
}
