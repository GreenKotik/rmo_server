#ifndef BASEDIALOG_H
#define BASEDIALOG_H

#include <QDialog>
#include <QDateEdit>
#include <QTableWidget>
#include <QPushButton>
#include <QLabel>
#include <QProgressBar>
#include <QJsonObject>
#include <QVector>
#include <QMap>
#include <QPair>
#include <QDateTime>
#include "measurementsmodel.h"

class QThread;
class DbLoaderWorker;
class ProgressDialog;

namespace Ui {
class DatabaseDialog;
}

// ============================================================================
// ✅ ДИАЛОГ ПРОСМОТРА БАЗЫ ДАННЫХ (без графика и дерева колонок)
// Все колонки отображаются в таблице данных, журнал аварий остаётся без изменений
// ============================================================================
class DatabaseDialog : public QDialog
{
    Q_OBJECT

public:
    explicit DatabaseDialog(const QString &filePath, int docType, QWidget *parent = nullptr);
    ~DatabaseDialog();

protected:
    void showEvent(QShowEvent *event) override;
    void closeEvent(QCloseEvent *event) override;

private slots:
    void onLoadDataClicked();
    void onExportClicked();
    void onTableSelectionChanged();
    void onJournalSelectionChanged();

    // слоты для работы с рабочим потоком
    void onDbLoadProgress(int rowsRead);
    void onDbLoadTotalRows(int totalRows);
    void onDbLoadFinished(const QStringList &columns,
                          const QVector<MeasurementsModel::Row> &rows,
                          int timeColumnIndex,
                          int errorColumnIndex,
                          const QVector<QPair<double, double>> &columnRanges);
    void onDbLoadFailed(const QString &errorMessage);

private:
    void setupUI();
    void setupConnections();
    void loadDataFromDB();
    void populateTableData(const QStringList &columns, const QVector<MeasurementsModel::Row> &rows, int timeColumnIndex);
    void populateJournal(const QVector<MeasurementsModel::Row> &rows, int timeColumnIndex, int errorColumnIndex);
    void syncSelection();

    QString getSafeTableName(const QString &filePath);
    QJsonObject loadDbConfigFromFile();
    void startAsyncLoad();

    // ✅ Вспомогательные методы для прогресса
    bool updateProgressAndProcess(const QString &phase, int value = -1);
    void closeProgressDialog();
    void destroyProgressDialog();

    Ui::DatabaseDialog *ui;

    QString m_filePath;
    int m_docType;

    int m_timeColumnIndex = -1;
    int m_errorColumnIndex = -1;

    bool m_syncingScroll = false;

    // Рабочий поток
    QJsonObject m_dbConfig;
    QThread *m_loaderThread = nullptr;
    DbLoaderWorker *m_loaderWorker = nullptr;
    bool m_loadingActive = false;

    // Диалог прогресса
    ProgressDialog *m_progressDialog = nullptr;

    // Прогресс-бар
    int m_totalRowsToLoad = 0;

    // Подсветка сегодняшней даты в календарях
    void updateCalendarHighlights();

    // ✅ НОВОЕ: Методы экспорта
    bool exportToCsv(const QString &filePath);
    bool exportToExcelHtml(const QString &filePath);

    // ✅ Вспомогательный метод: получить данные для экспорта
    struct ExportData {
        QStringList headers;
        QVector<QStringList> rows;
    };
    ExportData prepareExportData();
};

#endif // BASEDIALOG_H
