#include "shareddocdataregistry.h"
#include <QReadLocker>
#include <QWriteLocker>

SharedDocDataRegistry& SharedDocDataRegistry::instance()
{
    static SharedDocDataRegistry inst;
    return inst;
}

void SharedDocDataRegistry::publish(const QString &docPath,
                                    const QString &docType,
                                    const QJsonObject &payload)
{
    if (docPath.isEmpty()) return;

    QWriteLocker locker(&m_lock);
    Entry e;
    e.docType = docType;
    e.timestamp = QDateTime::currentDateTime();
    e.payload = payload;
    m_entries.insert(docPath, e);
}

void SharedDocDataRegistry::unpublish(const QString &docPath)
{
    if (docPath.isEmpty()) return;

    QWriteLocker locker(&m_lock);
    m_entries.remove(docPath);
}

QJsonObject SharedDocDataRegistry::data(const QString &docPath) const
{
    QReadLocker locker(&m_lock);
    auto it = m_entries.constFind(docPath);
    if (it == m_entries.constEnd()) return QJsonObject();
    return it->payload;
}

SharedDocDataRegistry::Entry SharedDocDataRegistry::entry(const QString &docPath) const
{
    QReadLocker locker(&m_lock);
    return m_entries.value(docPath);
}

QMap<QString, SharedDocDataRegistry::Entry> SharedDocDataRegistry::all() const
{
    QReadLocker locker(&m_lock);
    return m_entries;
}

QList<QString> SharedDocDataRegistry::pathsByType(const QString &docType) const
{
    QReadLocker locker(&m_lock);
    QList<QString> result;
    for (auto it = m_entries.constBegin(); it != m_entries.constEnd(); ++it) {
        if (it->docType == docType) result.append(it.key());
    }
    return result;
}

bool SharedDocDataRegistry::contains(const QString &docPath) const
{
    QReadLocker locker(&m_lock);
    return m_entries.contains(docPath);
}
