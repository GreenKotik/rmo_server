//#include "measurementsmodel.h"
#include "databasedialog.h"
#include "ui_databasedialog.h"
#include "databasemanager.h"
#include "dbloaderworker.h"
#include "progressdialog.h"
#include "columnheaders.h"
#include "highlightrowdelegate.h"
#include <QThread>
#include <QJsonObject>
#include <QSqlQuery>
#include <QSqlRecord>
#include <QSqlError>
#include <QDateTime>
#include <QFileInfo>
#include <QDebug>
#include <QApplication>
#include <QHeaderView>
#include <QMessageBox>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QSplitter>
#include <QGroupBox>
#include <QJsonDocument>
#include <QFile>
#include <QCalendarWidget>
#include <QTextCharFormat>
#include <QFileDialog>
#include <QTextStream>
#include <QFileInfo>

DatabaseDialog::DatabaseDialog(const QString &filePath, int docType, QWidget *parent)
    : QDialog(parent)
    , ui(new Ui::DatabaseDialog)
    , m_filePath(filePath)
    , m_docType(docType)
{
    ui->setupUi(this);
    m_dbConfig = loadDbConfigFromFile();

    setWindowTitle("База данных: " + QFileInfo(filePath).fileName());

    // По умолчанию — последние двое суток (вчера + сегодня)
    ui->dateStart->setDate(QDate::currentDate().addDays(-1));
    ui->dateEnd->setDate(QDate::currentDate());

    // Настройка UI
    setupConnections();

    // ✅ Подсветка «сегодня» в обоих календарях
    updateCalendarHighlights();

    // Автоматическая загрузка при открытии
    loadDataFromDB();
}

DatabaseDialog::~DatabaseDialog()
{
    // ✅ Останавливаем рабочий поток
    if (m_loaderThread && m_loaderThread->isRunning()) {
        if (m_loaderWorker) {
            m_loaderWorker->cancel();
        }
        m_loaderThread->quit();
        m_loaderThread->wait(3000);
    }

    // ✅ Гарантированно удаляем диалог прогресса
    destroyProgressDialog();

    delete ui;
}

void DatabaseDialog::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);

    if (ui->centerSplitter) {
        const int total = ui->centerSplitter->height();
        QList<int> sizes;
        sizes << qRound(total * 0.25);  // журнал аварий
        sizes << qRound(total * 0.75);  // таблица данных
        ui->centerSplitter->setSizes(sizes);
    }
}

// ============================================================================
// НАСТРОЙКА UI
// ============================================================================
void DatabaseDialog::setupUI()
{
    // Настройки отображения для таблицы данных
    ui->tableData->setSelectionBehavior(QAbstractItemView::SelectRows);
    ui->tableData->setSelectionMode(QAbstractItemView::SingleSelection);
    ui->tableData->setAlternatingRowColors(true);
    ui->tableData->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    ui->tableData->horizontalHeader()->setStretchLastSection(true);
    ui->tableData->setWordWrap(false);

    // Настройки отображения для журнала
    ui->tableJournal->setSelectionBehavior(QAbstractItemView::SelectRows);
    ui->tableJournal->setSelectionMode(QAbstractItemView::SingleSelection);
    ui->tableJournal->setAlternatingRowColors(true);
    ui->tableJournal->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    ui->tableJournal->horizontalHeader()->setStretchLastSection(true);
    ui->tableJournal->setWordWrap(false);

    // ========================================================================
    // ✅ СТИЛИЗАЦИЯ — ИДЕНТИЧНА DataViewDialog
    // ========================================================================
    const QString tableQss = R"(
/* === Ячейки === */
QTableView {
    background-color: #FFFFFF;
    gridline-color: #E0E0E0;
    selection-background-color: transparent;
    selection-color: black;
}

QTableView::item {
    padding: 0px;
    margin: 0px;
    border: none;
}

/* === Горизонтальный заголовок (синий как в DataViewDialog) === */
QHeaderView::section:horizontal {
    background-color: #005A9E;
    color: #FFFFFF;
    padding: 4px 8px;
    border: none;
    border-right: 1px solid #004A8E;
    border-bottom: 1px solid #004A8E;
    font-weight: bold;
    font-size: 14px;
}

QHeaderView::section:horizontal:last {
    border-right: none;
}

QHeaderView::section:horizontal:hover {
    background-color: #0070C0;
}

/* === Вертикальный заголовок === */
QHeaderView::section:vertical {
    background-color: #F0F0F0;
    border: none;
}

/* === Угловая кнопка === */
QTableView QTableCornerButton::section {
    background-color: #005A9E;
    border: none;
}
)";

    ui->tableData->setStyleSheet(tableQss);
    ui->tableJournal->setStyleSheet(tableQss);

    // ========================================================================
    // ✅ Перенос слов в заголовках таблиц (как в DataViewDialog)
    // ========================================================================
    auto setupHeaderWrap = [](QTableWidget *table) {
        QHeaderView *h = table->horizontalHeader();
        h->setDefaultAlignment(Qt::AlignCenter | (Qt::Alignment)Qt::TextWordWrap);
        h->setMinimumHeight(42);
        h->setMaximumHeight(42);
    };

    setupHeaderWrap(ui->tableData);
    setupHeaderWrap(ui->tableJournal);

    // ========================================================================
    // ✅ Высота строк
    // ========================================================================
    const int rowHeight = 22;
    ui->tableData->verticalHeader()->setVisible(false);
    ui->tableData->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    ui->tableData->verticalHeader()->setMinimumSectionSize(rowHeight);
    ui->tableData->verticalHeader()->setDefaultSectionSize(rowHeight);

    ui->tableJournal->verticalHeader()->setVisible(false);
    ui->tableJournal->verticalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    ui->tableJournal->verticalHeader()->setMinimumSectionSize(rowHeight);
    ui->tableJournal->verticalHeader()->setDefaultSectionSize(rowHeight);

    // ========================================================================
    // ✅ Делегат подсветки текущей строки (как в DataViewDialog)
    // ========================================================================
    auto *rowHighlighter = new HighlightRowDelegate(ui->tableData);
    rowHighlighter->setSpecialColumnName("Дата и время");
    rowHighlighter->setSpecialColumnColor(QColor("#E8F0F8"));  // голубовато-серый
    ui->tableData->setItemDelegate(rowHighlighter);

    // ========================================================================
    // ✅ Единый шрифт
    // ========================================================================
    QFont tableFont = ui->tableData->font();
    tableFont.setPointSize(8);
    ui->tableData->setFont(tableFont);
    ui->tableJournal->setFont(tableFont);
}

// ============================================================================
// ПОДКЛЮЧЕНИЕ СИГНАЛОВ
// ============================================================================
void DatabaseDialog::setupConnections()
{
    connect(ui->btnLoad, &QPushButton::clicked,
            this, &DatabaseDialog::onLoadDataClicked);

    connect(ui->btnExport, &QPushButton::clicked,
            this, &DatabaseDialog::onExportClicked);

    connect(ui->dateStart, &QDateEdit::dateChanged,
            this, &DatabaseDialog::onLoadDataClicked);

    connect(ui->dateEnd, &QDateEdit::dateChanged,
            this, &DatabaseDialog::onLoadDataClicked);

    // Синхронизация выделения: журнал → таблица данных
    connect(ui->tableJournal->selectionModel(),
            &QItemSelectionModel::currentRowChanged,
            this, &DatabaseDialog::onJournalSelectionChanged);

    // Синхронизация: таблица данных → журнал
    connect(ui->tableData->selectionModel(),
            &QItemSelectionModel::currentChanged,
            this, &DatabaseDialog::onTableSelectionChanged);
}

// ============================================================================
// ЗАГРУЗКА ДАННЫХ
// ============================================================================
void DatabaseDialog::loadDataFromDB()
{
    startAsyncLoad();
}

void DatabaseDialog::startAsyncLoad()
{
    // ✅ Если предыдущая загрузка ещё идёт — отменяем её
    if (m_loadingActive) {
        qDebug() << "[DatabaseDialog] Отмена предыдущей загрузки";
        if (m_loaderWorker) {
            m_loaderWorker->cancel();
        }
        if (m_loaderThread && m_loaderThread->isRunning()) {
            m_loaderThread->quit();
            m_loaderThread->wait(2000);
        }
        m_loaderWorker = nullptr;
        m_loaderThread = nullptr;
        m_loadingActive = false;
    }

    // ✅ Блокируем кнопки
    ui->btnLoad->setEnabled(false);
    ui->btnExport->setEnabled(false);
    ui->statusLabel->setText("Загрузка...");

    m_loadingActive = true;
    m_totalRowsToLoad = 0;

    // ✅ Создаём (или переиспользуем) диалог прогресса
    if (!m_progressDialog) {
        m_progressDialog = new ProgressDialog(nullptr);
        if (QWidget *top = window()) {
            QRect g = top->geometry();
            m_progressDialog->move(
                g.center() - QPoint(m_progressDialog->width()  / 2,
                                    m_progressDialog->height() / 2));
        }
    }

    m_progressDialog->resetCancelled();
    m_progressDialog->setTitle("Загрузка данных из БД");
    m_progressDialog->setPhase("Подключение к базе данных...");
    m_progressDialog->setRange(0, 0);
    m_progressDialog->setFormat("Подготовка...");
    m_progressDialog->show();

    // Конфиг БД для воркера
    QJsonObject dbConfig;
    dbConfig["host"]     = m_dbConfig.value("host");
    dbConfig["port"]     = m_dbConfig.value("port");
    dbConfig["dbName"]   = m_dbConfig.value("dbName");
    dbConfig["user"]     = m_dbConfig.value("user");
    dbConfig["password"] = m_dbConfig.value("password");

    // Куда загружать
    const QString safeTableName = getSafeTableName(m_filePath);
    const QTime tStart = QTime(0, 0, 0);
    const QTime tEnd   = QTime(23, 59, 59);
    const QDateTime startDt(ui->dateStart->date(), tStart);
    const QDateTime endDt(ui->dateEnd->date(), tEnd);

    // Создаём поток и воркер
    m_loaderThread = new QThread(this);
    m_loaderWorker = new DbLoaderWorker(dbConfig);
    m_loaderWorker->moveToThread(m_loaderThread);

    connect(m_loaderThread, &QThread::started,
            m_loaderWorker, &DbLoaderWorker::load);

    connect(m_loaderWorker, &DbLoaderWorker::totalRowsKnown,
            this, &DatabaseDialog::onDbLoadTotalRows);

    connect(m_loaderWorker, &DbLoaderWorker::progress,
            this, &DatabaseDialog::onDbLoadProgress);

    connect(m_loaderWorker, &DbLoaderWorker::finished,
            this, &DatabaseDialog::onDbLoadFinished);

    connect(m_loaderWorker, &DbLoaderWorker::failed,
            this, &DatabaseDialog::onDbLoadFailed);

    connect(m_loaderThread, &QThread::finished,
            m_loaderWorker, &QObject::deleteLater);

    connect(m_loaderThread, &QThread::finished,
            m_loaderThread, &QObject::deleteLater);

    connect(m_loaderThread, &QThread::finished,
            this, [this]() {
                m_loaderThread = nullptr;
                m_loaderWorker = nullptr;
            });

    m_loaderWorker->setLoadParams(safeTableName, startDt, endDt);
    m_loaderThread->start();
}

// ============================================================================
// СЛОТЫ ПРОГРЕССА
// ============================================================================
void DatabaseDialog::onDbLoadProgress(int rowsRead)
{
    if (!m_progressDialog) return;

    m_progressDialog->setPhase(
        QString("Чтение строк из БД: %1").arg(rowsRead));

    if (m_totalRowsToLoad > 0) {
        m_progressDialog->setValue(rowsRead);
    }

    ui->statusLabel->setText(
        QString("Загрузка... %1 из %2")
            .arg(rowsRead)
            .arg(m_totalRowsToLoad));

    QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);

    if (m_progressDialog->wasCancelled() && m_loaderWorker) {
        m_loaderWorker->cancel();
    }
}

void DatabaseDialog::onDbLoadTotalRows(int totalRows)
{
    m_totalRowsToLoad = totalRows;
    qDebug() << "[DatabaseDialog] Общее количество строк:" << totalRows;

    if (!m_progressDialog) return;

    if (totalRows == 0) {
        m_progressDialog->setRange(0, 1);
        m_progressDialog->setValue(1);
        m_progressDialog->setFormat("Нет данных");
        m_progressDialog->setPhase("За выбранный диапазон записей не найдено");
        ui->statusLabel->setText("Нет данных за выбранный диапазон");
        return;
    }

    m_progressDialog->setRange(0, totalRows);
    m_progressDialog->setValue(0);
    m_progressDialog->setFormat("%v из %m (%p%)");
    m_progressDialog->setPhase(
        QString("Найдено строк: %1. Начинаем чтение...").arg(totalRows));

    ui->statusLabel->setText(QString("Загрузка... 0 из %1").arg(totalRows));
}

void DatabaseDialog::onDbLoadFinished(const QStringList &columns,
                                      const QVector<MeasurementsModel::Row> &rows,
                                      int timeColumnIndex,
                                      int errorColumnIndex,
                                      const QVector<QPair<double, double>> &columnRanges)
{
    Q_UNUSED(columnRanges);

    qDebug() << "[DatabaseDialog] Загрузка завершена, строк:" << rows.size();

    // ========================================================================
    // ШАГ 0: Стоп рабочего потока
    // ========================================================================
    if (m_loaderThread && m_loaderThread->isRunning()) {
        m_loaderThread->quit();
        m_loaderThread->wait(2000);
    }

    const bool userCancelled = (m_progressDialog && m_progressDialog->wasCancelled());

    // ========================================================================
    // Случай "нет данных" или отмена
    // ========================================================================
    if (userCancelled) {
        ui->tableData->clear();
        ui->tableData->setRowCount(0);
        ui->tableData->setColumnCount(0);
        ui->tableJournal->clear();
        ui->tableJournal->setRowCount(0);

        closeProgressDialog();

        ui->btnLoad->setEnabled(true);
        ui->btnExport->setEnabled(true);
        ui->statusLabel->setText("Загрузка отменена пользователем");

        m_loadingActive = false;
        m_totalRowsToLoad = 0;
        return;
    }

    if (columns.isEmpty() || timeColumnIndex < 0 || errorColumnIndex < 0) {
        ui->tableData->clear();
        ui->tableData->setRowCount(0);
        ui->tableData->setColumnCount(0);
        ui->tableJournal->clear();
        ui->tableJournal->setRowCount(0);

        closeProgressDialog();

        ui->btnLoad->setEnabled(true);
        ui->btnExport->setEnabled(true);
        ui->statusLabel->setText("Нет данных за выбранный диапазон");

        m_loadingActive = false;
        m_totalRowsToLoad = 0;

        QMessageBox::information(this, "Нет данных",
                                 "За выбранный диапазон дат записей не найдено.");
        return;
    }

    // ========================================================================
    // Заполняем таблицу данных
    // ========================================================================
    populateTableData(columns, rows, timeColumnIndex);

    // ========================================================================
    // Заполняем журнал аварий
    // ========================================================================
    populateJournal(rows, timeColumnIndex, errorColumnIndex);

    // ========================================================================
    // Финализация
    // ========================================================================
    closeProgressDialog();

    ui->btnLoad->setEnabled(true);
    ui->btnExport->setEnabled(true);

    int journalRows = ui->tableJournal->rowCount();
    ui->statusLabel->setText(
        QString("Загружено: %1 записей; аварийных: %2")
            .arg(rows.size())
            .arg(journalRows));

    m_loadingActive = false;
    m_totalRowsToLoad = 0;
}

void DatabaseDialog::onDbLoadFailed(const QString &errorMessage)
{
    qWarning() << "[DatabaseDialog] Ошибка загрузки:" << errorMessage;

    if (m_loaderThread && m_loaderThread->isRunning()) {
        m_loaderThread->quit();
        m_loaderThread->wait(2000);
    }

    const bool wasCancelled = (m_progressDialog && m_progressDialog->wasCancelled())
                              || errorMessage.contains("отменена", Qt::CaseInsensitive);

    closeProgressDialog();

    ui->btnLoad->setEnabled(true);
    ui->btnExport->setEnabled(true);

    m_loadingActive = false;
    m_totalRowsToLoad = 0;

    if (wasCancelled) {
        ui->statusLabel->setText("Загрузка отменена пользователем");
        return;
    }

    ui->statusLabel->setText("Ошибка: " + errorMessage);
    QMessageBox::warning(this, "Ошибка загрузки", errorMessage);
}

// ============================================================================
// ЗАПОЛНЕНИЕ ТАБЛИЦЫ ДАННЫХ
// ============================================================================
void DatabaseDialog::populateTableData(const QStringList &columns,
                                       const QVector<MeasurementsModel::Row> &rows,
                                       int timeColumnIndex)
{
    m_timeColumnIndex = timeColumnIndex;

    // ========================================================================
    // ✅ 1. Определяем, какие столбцы пропустить (id, write_to_db)
    // ========================================================================
    QVector<int> visibleSourceCols;   // индексы в исходном массиве columns
    QStringList displayHeaders;        // отображаемые имена

    for (int srcCol = 0; srcCol < columns.size(); ++srcCol) {
        const QString &dbName = columns[srcCol];

        // ✅ Пропускаем технические столбцы
        if (dbName.compare("id", Qt::CaseInsensitive) == 0) continue;
        if (dbName.compare("write_to_db", Qt::CaseInsensitive) == 0) continue;

        visibleSourceCols.append(srcCol);

        // ✅ Преобразуем имя через ColumnHeaders::displayName()
        QString displayName = ColumnHeaders::displayName(dbName);
        if (displayName.isEmpty()) displayName = dbName;
        displayHeaders.append(displayName);
    }

    // ========================================================================
    // ✅ 2. Заполняем таблицу
    // ========================================================================
    ui->tableData->clear();
    ui->tableData->setColumnCount(visibleSourceCols.size());
    ui->tableData->setHorizontalHeaderLabels(displayHeaders);
    ui->tableData->setRowCount(rows.size());

    for (int row = 0; row < rows.size(); ++row) {
        const MeasurementsModel::Row &rowData = rows[row];

        for (int proxyCol = 0; proxyCol < visibleSourceCols.size(); ++proxyCol) {
            const int srcCol = visibleSourceCols[proxyCol];
            if (srcCol >= rowData.values.size()) continue;

            QString text;
            if (srcCol == timeColumnIndex) {
                // ✅ Форматируем дату (первый столбец)
                if (rowData.timestamp.isValid()) {
                    text = rowData.timestamp.toString("dd.MM.yyyy hh:mm:ss");
                } else {
                    text = rowData.values[srcCol].toString();
                }
            } else if (rowData.values[srcCol].type() == QVariant::Double) {
                text = QString::number(rowData.values[srcCol].toDouble(), 'f', 3);
            } else {
                text = rowData.values[srcCol].toString();
            }

            QTableWidgetItem *item = new QTableWidgetItem(text);
            ui->tableData->setItem(row, proxyCol, item);
        }
    }

    // ========================================================================
    // ✅ 3. Ширины столбцов через ColumnHeaders::width()
    // ========================================================================
    for (int proxyCol = 0; proxyCol < visibleSourceCols.size(); ++proxyCol) {
        const int srcCol = visibleSourceCols[proxyCol];
        const QString &dbName = columns[srcCol];
        const int w = ColumnHeaders::width(dbName);
        if (w > 0) {
            ui->tableData->setColumnWidth(proxyCol, w);
        }
    }
    // Автоматически подстраиваем ширину для столбцов без явной ширины
    ui->tableData->resizeColumnsToContents();

}

// ============================================================================
// ЗАПОЛНЕНИЕ ЖУРНАЛА АВАРИЙ
// ============================================================================
void DatabaseDialog::populateJournal(const QVector<MeasurementsModel::Row> &rows,
                                     int timeColumnIndex,
                                     int errorColumnIndex)
{
    m_errorColumnIndex = errorColumnIndex;

    ui->tableJournal->clear();
    ui->tableJournal->setColumnCount(2);

    // ✅ Заголовки идентичны DataViewDialog
    ui->tableJournal->setHorizontalHeaderLabels({
        ColumnHeaders::displayName("Дата_и_время"),   // → "Дата и время"
        ColumnHeaders::displayName("ErrorsAll")       // → "ErrorsAll"
    });

    int journalRow = 0;
    for (int row = 0; row < rows.size(); ++row) {
        const MeasurementsModel::Row &rowData = rows[row];

        if (errorColumnIndex >= 0 && errorColumnIndex < rowData.values.size()) {
            QString errors = rowData.values[errorColumnIndex].toString();
            if (!errors.isEmpty() && errors != "0;") {
                ui->tableJournal->insertRow(journalRow);

                // ✅ Время
                QString timeStr = rowData.timestamp.isValid()
                    ? rowData.timestamp.toString("dd.MM.yyyy hh:mm:ss")
                    : rowData.values[timeColumnIndex].toString();
                QTableWidgetItem *timeItem = new QTableWidgetItem(timeStr);
                ui->tableJournal->setItem(journalRow, 0, timeItem);

                // ✅ Описание аварии
                QTableWidgetItem *errorItem = new QTableWidgetItem(errors);
                ui->tableJournal->setItem(journalRow, 1, errorItem);

                journalRow++;
            }
        }
    }

    // ========================================================================
    // ✅ Ширины столбцов (как в DataViewDialog)
    // ========================================================================
    const int wTime = ColumnHeaders::width("Дата_и_время");
    if (wTime > 0) ui->tableJournal->setColumnWidth(0, wTime);

    // Последний столбец растягиваем
    if (ui->tableJournal->horizontalHeader()->count() > 0) {
        const int last = ui->tableJournal->horizontalHeader()->count() - 1;
        ui->tableJournal->horizontalHeader()->setSectionResizeMode(
            last, QHeaderView::Stretch);
    }
}

// ============================================================================
// СИНХРОНИЗАЦИЯ ВЫДЕЛЕНИЯ
// ============================================================================
void DatabaseDialog::onTableSelectionChanged()
{
    if (m_syncingScroll) return;
    m_syncingScroll = true;

    QList<QTableWidgetSelectionRange> ranges = ui->tableData->selectedRanges();
    if (!ranges.isEmpty()) {
        int row = ranges.first().topRow();
        if (row >= 0 && row < ui->tableData->rowCount()) {
            // Получаем время из выбранной строки
            QTableWidgetItem *timeItem = ui->tableData->item(row, m_timeColumnIndex);
            if (timeItem) {
                QString timeStr = timeItem->text();
                // Ищем соответствующую строку в журнале
                for (int j = 0; j < ui->tableJournal->rowCount(); ++j) {
                    QTableWidgetItem *journalTimeItem = ui->tableJournal->item(j, 0);
                    if (journalTimeItem && journalTimeItem->text() == timeStr) {
                        ui->tableJournal->selectRow(j);
                        ui->tableJournal->scrollToItem(journalTimeItem, QAbstractItemView::PositionAtTop);
                        break;
                    }
                }
            }
        }
    }

    m_syncingScroll = false;
}

void DatabaseDialog::onJournalSelectionChanged()
{
    if (m_syncingScroll) return;
    m_syncingScroll = true;

    QList<QTableWidgetSelectionRange> ranges = ui->tableJournal->selectedRanges();
    if (!ranges.isEmpty()) {
        int row = ranges.first().topRow();
        if (row >= 0 && row < ui->tableJournal->rowCount()) {
            // Получаем время из выбранной строки журнала
            QTableWidgetItem *timeItem = ui->tableJournal->item(row, 0);
            if (timeItem) {
                QString timeStr = timeItem->text();
                // Ищем соответствующую строку в таблице данных
                for (int i = 0; i < ui->tableData->rowCount(); ++i) {
                    QTableWidgetItem *dataTimeItem = ui->tableData->item(i, m_timeColumnIndex);
                    if (dataTimeItem && dataTimeItem->text() == timeStr) {
                        ui->tableData->selectRow(i);
                        ui->tableData->scrollToItem(dataTimeItem, QAbstractItemView::PositionAtTop);
                        break;
                    }
                }
            }
        }
    }

    m_syncingScroll = false;
}

void DatabaseDialog::syncSelection()
{
    // Этот метод можно использовать для дополнительной синхронизации
}

// ============================================================================
// ОБРАБОТЧИКИ КНОПОК
// ============================================================================
void DatabaseDialog::onLoadDataClicked()
{
    ui->statusLabel->setText("Загрузка...");
    loadDataFromDB();
}

void DatabaseDialog::onExportClicked()
{
    if (ui->tableData->rowCount() == 0) {
        QMessageBox::information(this, "Экспорт", "Нет данных для экспорта.");
        return;
    }

    // ✅ Диалог сохранения с выбором формата
    QString filter = "CSV файлы (*.csv);;Excel файлы (*.xls);;Все файлы (*.*)";
    QString filePath = QFileDialog::getSaveFileName(
        this,
        "Экспорт данных",
        QCoreApplication::applicationDirPath() + "/export_" +
            QDate::currentDate().toString("yyyyMMdd") + ".csv",
        filter
    );

    if (filePath.isEmpty()) return;

    bool success = false;
    if (filePath.endsWith(".csv", Qt::CaseInsensitive)) {
        success = exportToCsv(filePath);
    } else if (filePath.endsWith(".xls", Qt::CaseInsensitive) ||
               filePath.endsWith(".xlsx", Qt::CaseInsensitive)) {
        success = exportToExcelHtml(filePath);
    } else {
        // По умолчанию — CSV
        if (!filePath.contains(".")) filePath += ".csv";
        success = exportToCsv(filePath);
    }

    if (success) {
        ui->statusLabel->setText("Экспорт завершён: " + QFileInfo(filePath).fileName());
        QMessageBox::information(this, "Экспорт",
            QString("Данные успешно экспортированы в:\n%1").arg(filePath));
    } else {
        ui->statusLabel->setText("Ошибка экспорта");
        QMessageBox::warning(this, "Ошибка экспорта",
            "Не удалось экспортировать данные.");
    }
}

// ============================================================================
// УТИЛИТЫ
// ============================================================================
QString DatabaseDialog::getSafeTableName(const QString &filePath)
{
    QString name = QFileInfo(filePath).fileName();
    name.replace(".", "_")
        .replace(" ", "_")
        .replace("-", "_")
        .replace("(", "_")
        .replace(")", "_")
        .replace("'", "_")
        .replace("\"", "_")
        .replace(",", "_")
        .replace(";", "_");
    name = name.toLower();
    return name;
}

QJsonObject DatabaseDialog::loadDbConfigFromFile()
{
    QJsonObject result;

    QString configPath = QCoreApplication::applicationDirPath() + "/rmo_config.json";
    QFile file(configPath);

    if (file.exists() && file.open(QIODevice::ReadOnly)) {
        QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
        QJsonObject root = doc.object();
        QJsonObject dbConfig = root.value("database").toObject();

        result["host"]     = dbConfig.value("host").toString("localhost");
        result["port"]     = dbConfig.value("port").toInt(5432);
        result["dbName"]   = dbConfig.value("dbName").toString("rmo_db");
        result["user"]     = dbConfig.value("user").toString("postgres");

        QString encPass = dbConfig.value("password").toString();
        result["password"] = encPass.isEmpty() ? "" : CryptoHelper::decrypt(encPass);
    }

    return result;
}

bool DatabaseDialog::updateProgressAndProcess(const QString &phase, int value)
{
    if (!m_loadingActive) return false;

    if (!m_progressDialog) return true;

    m_progressDialog->setPhase(phase);

    if (value >= 0) {
        m_progressDialog->setValue(value);
    }

    QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);

    if (m_progressDialog && m_progressDialog->isVisible()) {
        QApplication::processEvents(QEventLoop::AllEvents, 10);
    }

    if (!m_loadingActive) return false;
    if (m_progressDialog && m_progressDialog->wasCancelled()) return false;

    return true;
}

void DatabaseDialog::closeProgressDialog()
{
    if (m_progressDialog) {
        m_progressDialog->hide();
    }
}

void DatabaseDialog::destroyProgressDialog()
{
    if (m_progressDialog) {
        m_progressDialog->hide();
        delete m_progressDialog;
        m_progressDialog = nullptr;
    }
}

void DatabaseDialog::updateCalendarHighlights()
{
    const QDate today = QDate::currentDate();

    QTextCharFormat fmt;
    fmt.setBackground(QColor("#FFEB3B"));
    fmt.setForeground(Qt::black);
    fmt.setFontWeight(QFont::Bold);

    auto applyToDateEdit = [&](QDateEdit *edit) {
        if (!edit) return;

        QCalendarWidget *cal = edit->calendarWidget();
        if (!cal) return;

        cal->setDateTextFormat(QDate(), QTextCharFormat());
        cal->setDateTextFormat(today, fmt);
    };

    applyToDateEdit(ui->dateStart);
    applyToDateEdit(ui->dateEnd);
}

void DatabaseDialog::closeEvent(QCloseEvent *event)
{
    m_loadingActive = false;

    if (m_loaderThread && m_loaderThread->isRunning()) {
        if (m_loaderWorker) m_loaderWorker->cancel();
        m_loaderThread->quit();
        m_loaderThread->wait(2000);
    }

    closeProgressDialog();

    QDialog::closeEvent(event);
}

DatabaseDialog::ExportData DatabaseDialog::prepareExportData()
{
    ExportData data;

    if (ui->tableData->rowCount() == 0) return data;

    // ✅ Собираем заголовки из таблицы данных
    const int colCount = ui->tableData->columnCount();
    for (int col = 0; col < colCount; ++col) {
        QTableWidgetItem *headerItem = ui->tableData->horizontalHeaderItem(col);
        if (headerItem) {
            data.headers.append(headerItem->text());
        } else {
            data.headers.append(QString("Колонка %1").arg(col + 1));
        }
    }

    // ✅ Собираем все строки из таблицы данных
    const int rowCount = ui->tableData->rowCount();
    data.rows.reserve(rowCount);

    for (int row = 0; row < rowCount; ++row) {
        QStringList rowData;
        rowData.reserve(colCount);

        for (int col = 0; col < colCount; ++col) {
            QTableWidgetItem *item = ui->tableData->item(row, col);
            if (item) {
                rowData.append(item->text());
            } else {
                rowData.append(QString());
            }
        }

        data.rows.append(rowData);
    }

    return data;
}

bool DatabaseDialog::exportToCsv(const QString &filePath)
{
    ExportData data = prepareExportData();
    if (data.headers.isEmpty() || data.rows.isEmpty()) return false;

    QFile file(filePath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        qWarning() << "[DatabaseDialog] Не удалось открыть файл для записи:" << filePath;
        return false;
    }

    QTextStream stream(&file);

    // ✅ UTF-8 с BOM — чтобы Excel корректно открывал кириллицу
    stream.setCodec("UTF-8");
    stream << "\xEF\xBB\xBF";  // BOM (Byte Order Mark)

    // ✅ Заголовки
    stream << data.headers.join(";") << "\n";

    // ✅ Данные
    for (const QStringList &row : data.rows) {
        QStringList escapedRow;
        for (const QString &cell : row) {
            // ✅ Экранирование: если в ячейке есть ";" или кавычки — заключаем в кавычки
            QString escaped = cell;
            if (escaped.contains(";") || escaped.contains("\"") || escaped.contains("\n")) {
                escaped.replace("\"", "\"\"");  // Двойные кавычки
                escaped = "\"" + escaped + "\"";
            }
            escapedRow.append(escaped);
        }
        stream << escapedRow.join(";") << "\n";
    }

    file.close();

    qDebug() << "[DatabaseDialog] Экспорт в CSV завершён:" << filePath
             << "строк:" << data.rows.size();
    return true;
}

bool DatabaseDialog::exportToExcelHtml(const QString &filePath)
{
    ExportData data = prepareExportData();
    if (data.headers.isEmpty() || data.rows.isEmpty()) return false;

    QFile file(filePath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        qWarning() << "[DatabaseDialog] Не удалось открыть файл для записи:" << filePath;
        return false;
    }

    QTextStream stream(&file);
    stream.setCodec("UTF-8");

    // ✅ HTML-таблица с мета-тегом для Excel
    stream << "<html xmlns:o=\"urn:schemas-microsoft-com:office:office\"\n"
           << "      xmlns:x=\"urn:schemas-microsoft-com:office:excel\"\n"
           << "      xmlns=\"http://www.w3.org/TR/REC-html40\">\n";
    stream << "<head>\n";
    stream << "  <meta charset=\"UTF-8\">\n";
    stream << "  <meta http-equiv=\"Content-Type\" content=\"text/html; charset=UTF-8\">\n";
    stream << "  <!--[if gte mso 9]>\n";
    stream << "  <xml>\n";
    stream << "    <x:ExcelWorkbook>\n";
    stream << "      <x:ExcelWorksheets>\n";
    stream << "        <x:ExcelWorksheet>\n";
    stream << "          <x:Name>Данные</x:Name>\n";
    stream << "          <x:WorksheetOptions>\n";
    stream << "            <x:DisplayGridlines/>\n";
    stream << "          </x:WorksheetOptions>\n";
    stream << "        </x:ExcelWorksheet>\n";
    stream << "      </x:ExcelWorksheets>\n";
    stream << "    </x:ExcelWorkbook>\n";
    stream << "  </xml>\n";
    stream << "  <![endif]-->\n";
    stream << "  <style>\n";
    stream << "    table { border-collapse: collapse; font-family: Arial, sans-serif; }\n";
    stream << "    th { background-color: #005A9E; color: white; font-weight: bold; "
           << "padding: 6px; border: 1px solid #004A8E; }\n";
    stream << "    td { padding: 4px; border: 1px solid #D0D0D0; }\n";
    stream << "    tr:nth-child(even) { background-color: #F8F8F8; }\n";
    stream << "  </style>\n";
    stream << "</head>\n";
    stream << "<body>\n";

    // ✅ Таблица
    stream << "<table>\n";

    // Заголовки
    stream << "  <thead>\n";
    stream << "    <tr>\n";
    for (const QString &header : data.headers) {
        stream << "      <th>" << header.toHtmlEscaped() << "</th>\n";
    }
    stream << "    </tr>\n";
    stream << "  </thead>\n";

    // Данные
    stream << "  <tbody>\n";
    for (const QStringList &row : data.rows) {
        stream << "    <tr>\n";
        for (const QString &cell : row) {
            stream << "      <td>" << cell.toHtmlEscaped() << "</td>\n";
        }
        stream << "    </tr>\n";
    }
    stream << "  </tbody>\n";

    stream << "</table>\n";
    stream << "</body>\n";
    stream << "</html>\n";

    file.close();

    qDebug() << "[DatabaseDialog] Экспорт в Excel (HTML) завершён:" << filePath
             << "строк:" << data.rows.size();
    return true;
}

