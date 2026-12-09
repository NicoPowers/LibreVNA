#ifndef AGENTLOG_H
#define AGENTLOG_H

#include "json.hpp"

#include <QMutex>
#include <QString>
#include <QtGlobal>
#include <cstdint>
#include <deque>

class AgentLogBuffer
{
public:
    struct Entry {
        uint64_t seq;
        QString timestamp;
        QString source;
        QString level;
        QString message;
    };

    static AgentLogBuffer &instance();

    void installQtHandler();
    void append(const QString &source, const QString &level, const QString &message);
    nlohmann::json query(const QString &source = "all",
                         uint64_t sinceSeq = 0,
                         int limit = 200,
                         const QString &level = QString(),
                         const QString &contains = QString()) const;
    void clear(const QString &source = "all");
    void setMaxEntries(size_t maxEntries);

private:
    AgentLogBuffer() = default;
    static void qtMessageHandler(QtMsgType type, const QMessageLogContext &context, const QString &msg);

    mutable QMutex mutex;
    std::deque<Entry> entries;
    uint64_t nextSeq = 1;
    size_t maxEntries = 10000;
    QtMessageHandler prevHandler = nullptr;
    bool handlerInstalled = false;
};

#endif // AGENTLOG_H
