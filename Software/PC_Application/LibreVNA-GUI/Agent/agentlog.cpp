#include "agentlog.h"

#include <QDateTime>
#include <QMutexLocker>

AgentLogBuffer &AgentLogBuffer::instance()
{
    static AgentLogBuffer buf;
    return buf;
}

void AgentLogBuffer::installQtHandler()
{
    QMutexLocker locker(&mutex);
    if (!handlerInstalled) {
        handlerInstalled = true;
        prevHandler = qInstallMessageHandler(&AgentLogBuffer::qtMessageHandler);
    }
}

void AgentLogBuffer::qtMessageHandler(QtMsgType type, const QMessageLogContext &context, const QString &msg)
{
    QString level;
    switch (type) {
    case QtDebugMsg:
        level = "debug";
        break;
    case QtInfoMsg:
        level = "info";
        break;
    case QtWarningMsg:
        level = "warning";
        break;
    case QtCriticalMsg:
        level = "critical";
        break;
    case QtFatalMsg:
        level = "fatal";
        break;
    }

    auto &buf = AgentLogBuffer::instance();
    buf.append("app", level, msg);

    QtMessageHandler prev = nullptr;
    {
        QMutexLocker locker(&buf.mutex);
        prev = buf.prevHandler;
    }
    if (prev) {
        prev(type, context, msg);
    }
}

void AgentLogBuffer::append(const QString &source, const QString &level, const QString &message)
{
    QMutexLocker locker(&mutex);
    Entry e;
    e.seq = nextSeq++;
    e.timestamp = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    e.source = source;
    e.level = level;
    e.message = message;
    entries.push_back(std::move(e));
    while (entries.size() > maxEntries) {
        entries.pop_front();
    }
}

nlohmann::json AgentLogBuffer::query(const QString &source,
                                     uint64_t sinceSeq,
                                     int limit,
                                     const QString &level,
                                     const QString &contains) const
{
    QMutexLocker locker(&mutex);
    nlohmann::json matched = nlohmann::json::array();

    const QString srcLower = source.toLower();
    const QString lvlLower = level.toLower();
    const bool filterSource = !srcLower.isEmpty() && srcLower != "all";
    const bool filterLevel = !lvlLower.isEmpty() && lvlLower != "all";
    const bool filterContains = !contains.isEmpty();

    std::vector<const Entry *> filtered;
    filtered.reserve(entries.size());
    for (const auto &e : entries) {
        if (e.seq <= sinceSeq) {
            continue;
        }
        if (filterSource && e.source.compare(srcLower, Qt::CaseInsensitive) != 0) {
            continue;
        }
        if (filterLevel && e.level.compare(lvlLower, Qt::CaseInsensitive) != 0) {
            continue;
        }
        if (filterContains && !e.message.contains(contains, Qt::CaseInsensitive)) {
            continue;
        }
        filtered.push_back(&e);
    }

    size_t startIdx = 0;
    if (limit > 0 && filtered.size() > static_cast<size_t>(limit)) {
        startIdx = filtered.size() - static_cast<size_t>(limit);
    }

    for (size_t i = startIdx; i < filtered.size(); ++i) {
        const auto *e = filtered[i];
        matched.push_back({
            {"seq", e->seq},
            {"ts", e->timestamp.toStdString()},
            {"source", e->source.toStdString()},
            {"level", e->level.toStdString()},
            {"message", e->message.toStdString()},
        });
    }

    uint64_t latestSeq = entries.empty() ? (nextSeq > 1 ? nextSeq - 1 : 0) : entries.back().seq;
    return {
        {"entries", std::move(matched)},
        {"count", filtered.size() - startIdx},
        {"matched_total", filtered.size()},
        {"latest_seq", latestSeq},
        {"buffered", entries.size()},
    };
}

void AgentLogBuffer::clear(const QString &source)
{
    QMutexLocker locker(&mutex);
    const QString srcLower = source.toLower();
    if (srcLower.isEmpty() || srcLower == "all") {
        entries.clear();
        return;
    }
    std::deque<Entry> remaining;
    for (auto &e : entries) {
        if (e.source.compare(srcLower, Qt::CaseInsensitive) != 0) {
            remaining.push_back(std::move(e));
        }
    }
    entries.swap(remaining);
}

void AgentLogBuffer::setMaxEntries(size_t max)
{
    QMutexLocker locker(&mutex);
    maxEntries = max > 0 ? max : 1;
    while (entries.size() > maxEntries) {
        entries.pop_front();
    }
}
