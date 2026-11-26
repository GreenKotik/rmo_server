#ifndef REPORTWORKER_H
#define REPORTWORKER_H

#include <QObject>
#include <QString>
#include <QAtomicInt>
#include <QFile>
#include <QTextStream>
#include <QPrinter>
#include <QTextDocument>
#include <QPageLayout>
#include <QPageSize>
#include <QMarginsF>
#include <QDebug>

// ============================================================================
// ✅ ВОркер для генерации отчёта в отдельном потоке
// Принимает готовый HTML и сохраняет его в файл (PDF или HTML).
// ============================================================================
class ReportWorker : public QObject
{
    Q_OBJECT
public:
    explicit ReportWorker(QObject *parent = nullptr) : QObject(parent) {}

    void setTask(const QString &html, const QString &filePath, bool isPdf) {
        m_html = html;
        m_filePath = filePath;
        m_isPdf = isPdf;
        m_cancelled.storeRelease(0);
    }

    void cancel() {
        m_cancelled.storeRelease(1);
    }

    bool isCancelled() const {
        return m_cancelled.loadAcquire() != 0;
    }

public slots:
    void generate() {
        emit progress(10, "Подготовка данных...");

        if (m_isPdf) {
            generatePdf();
        } else {
            generateHtml();
        }
    }

signals:
    void progress(int percent, const QString &phase);
    void finished(bool success, const QString &filePath, const QString &errorMessage);

private:
    void generateHtml() {
        emit progress(30, "Запись HTML-файла...");

        QFile file(m_filePath);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
            emit finished(false, m_filePath,
                "Не удалось открыть файл для записи: " + m_filePath);
            return;
        }

        if (isCancelled()) {
            file.close();
            emit finished(false, m_filePath, "Экспорт отменён пользователем");
            return;
        }

        QTextStream stream(&file);
        stream.setCodec("UTF-8");
        stream << m_html;
        file.close();

        emit progress(100, "Готово");
        emit finished(true, m_filePath, QString());
    }

    void generatePdf() {
        emit progress(20, "Создание PDF-документа...");

        QPrinter printer(QPrinter::HighResolution);
        printer.setOutputFormat(QPrinter::PdfFormat);
        printer.setOutputFileName(m_filePath);
        printer.setPageSize(QPageSize(QPageSize::A4));
        printer.setPageOrientation(QPageLayout::Landscape);
        printer.setPageMargins(QMarginsF(10, 10, 10, 10), QPageLayout::Millimeter);

        // ✅ 96 dpi — чтобы ширина <img> совпала с шириной печатного поля
        printer.setResolution(96);

        if (isCancelled()) {
            emit finished(false, m_filePath, "Экспорт отменён пользователем");
            return;
        }

        emit progress(40, "Рендеринг HTML в PDF...");

        QTextDocument doc;
        doc.setHtml(m_html);
        doc.setPageSize(printer.pageRect(QPrinter::DevicePixel).size());

        if (isCancelled()) {
            emit finished(false, m_filePath, "Экспорт отменён пользователем");
            return;
        }

        emit progress(70, "Печать страниц...");
        doc.print(&printer);

        if (isCancelled()) {
            emit finished(false, m_filePath, "Экспорт отменён пользователем");
            return;
        }

        emit progress(100, "Готово");
        emit finished(true, m_filePath, QString());
    }

private:
    QString m_html;
    QString m_filePath;
    bool m_isPdf = false;
    QAtomicInt m_cancelled;
};

#endif // REPORTWORKER_H
