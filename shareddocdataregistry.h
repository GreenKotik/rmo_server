#ifndef SHAREDDOCDATAREGISTRY_H
#define SHAREDDOCDATAREGISTRY_H

#include <QObject>
#include <QReadWriteLock>
#include <QMap>
#include <QJsonObject>
#include <QDateTime>
#include <QString>
#include <QList>

// ============================================================================
// ✅ ОБЩИЙ РЕЕСТР ОПУБЛИКОВАННЫХ ДАННЫХ ДОКУМЕНТОВ
//
// Любой документ публикует QJsonObject под своим filePath.
// Другие документы читают потокобезопасно (QReadWriteLock).
// Singleton, по образцу AlarmRegistry/DatabaseManager.
// ============================================================================
class SharedDocDataRegistry : public QObject
{
    Q_OBJECT
public:
    static SharedDocDataRegistry& instance();

    void publish(const QString &docPath,
                 const QString &docType,
                 const QJsonObject &payload);
    void unpublish(const QString &docPath);

    QJsonObject data(const QString &docPath) const;

    struct Entry {
        QString docType;
        QDateTime timestamp;
        QJsonObject payload;
    };
    Entry entry(const QString &docPath) const;
    QMap<QString, Entry> all() const;
    QList<QString> pathsByType(const QString &docType) const;
    bool contains(const QString &docPath) const;

private:
    SharedDocDataRegistry() = default;
    ~SharedDocDataRegistry() = default;
    SharedDocDataRegistry(const SharedDocDataRegistry&) = delete;
    SharedDocDataRegistry& operator=(const SharedDocDataRegistry&) = delete;

    mutable QReadWriteLock m_lock;
    QMap<QString, Entry> m_entries;
};

#endif // SHAREDDOCDATAREGISTRY_H
