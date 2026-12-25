#ifndef METEOSTATIONWIDGET_H
#define METEOSTATIONWIDGET_H

#include "basedocwidget.h"
#include "devicedata.h"
#include "databuffer.h"
#include <QJsonObject>
#include <memory>

namespace Ui { class MeteostationForm; }

class MeteostationWidget : public BaseDocWidget
{
    Q_OBJECT
public:
    explicit MeteostationWidget(QWidget *parent = nullptr);
    ~MeteostationWidget();

    void loadFromFile(const QString &path) override;
    void saveToFile() override;
    QSize documentFixedSize() const override;
    DocType docType() const override { return DocType::Meteostation; }
    void processDocClientData(const QJsonObject &data) override;

    QJsonObject getDocumentParameters() const override;
    void setDocumentParameters(const QJsonObject &params) override;

protected:
    // ✅ Перехват данных от драйвера
    void processPollResult(int chainId, int deviceIndex,
                           std::shared_ptr<IDeviceData> data) override;
    // ✅ Обновление UI после цикла опроса
    void updateUIFromBuffer() override;
    // ✅ Хук после загрузки файла
    void onFileLoaded() override;

private:
    Ui::MeteostationForm *ui;
    DoubleBuffer<MeteostationData> m_dataBuffer;
};

#endif // METEOSTATIONWIDGET_H
