#include "agentserver.h"
#include "agentapi.h"

#include <QDebug>
#include <exception>

AgentServer::AgentServer(AppWindow *window, int port, const QHostAddress &host, QObject *parent)
    : QObject(parent)
    , api(new AgentAPI(window, this))
    , listenPort(port)
    , listenHost(host)
{
    connect(&server, &QTcpServer::newConnection, this, &AgentServer::onNewConnection);
    if (server.listen(listenHost, static_cast<quint16>(listenPort))) {
        listenPort = server.serverPort();
        qInfo() << "Agent JSON-RPC server listening on" << listenHost.toString() << "port" << listenPort;
    } else {
        qWarning() << "Failed to start Agent JSON-RPC server on" << listenHost.toString() << "port" << listenPort << ":" << server.errorString();
    }
}

AgentServer::~AgentServer()
{
    for (auto it = buffers.begin(); it != buffers.end(); ++it) {
        if (it.key()) {
            it.key()->disconnect(this);
            it.key()->close();
            it.key()->deleteLater();
        }
    }
    buffers.clear();
    server.close();
}

bool AgentServer::isListening() const
{
    return server.isListening();
}

int AgentServer::port() const
{
    return listenPort;
}

QString AgentServer::host() const
{
    return listenHost.toString();
}

int AgentServer::clientCount() const
{
    return buffers.size();
}

void AgentServer::onNewConnection()
{
    while (server.hasPendingConnections()) {
        auto *socket = server.nextPendingConnection();
        if (!socket) {
            continue;
        }
        buffers.insert(socket, QByteArray());
        connect(socket, &QTcpSocket::readyRead, this, &AgentServer::onReadyRead);
        connect(socket, &QTcpSocket::disconnected, this, &AgentServer::onDisconnected);
    }
}

void AgentServer::onReadyRead()
{
    auto *socket = qobject_cast<QTcpSocket *>(sender());
    if (!socket || !buffers.contains(socket)) {
        return;
    }
    QByteArray &buf = buffers[socket];
    buf.append(socket->readAll());

    int nl = -1;
    while ((nl = buf.indexOf('\n')) != -1) {
        QByteArray line = buf.left(nl).trimmed();
        buf.remove(0, nl + 1);
        if (!line.isEmpty()) {
            handleLine(socket, line);
        }
    }
}

void AgentServer::onDisconnected()
{
    auto *socket = qobject_cast<QTcpSocket *>(sender());
    if (!socket) {
        return;
    }
    buffers.remove(socket);
    socket->deleteLater();
}

void AgentServer::handleLine(QTcpSocket *socket, const QByteArray &line)
{
    nlohmann::json id = nullptr;
    try {
        auto req = nlohmann::json::parse(line.constData(), line.constData() + line.size());
        if (req.contains("id")) {
            id = req["id"];
        }
        if (!req.is_object() || !req.contains("method") || !req["method"].is_string()) {
            sendJson(socket, {
                {"id", id},
                {"ok", false},
                {"error", {{"code", "invalid_request"}, {"message", "Request must be a JSON object with a string 'method' field"}}},
            });
            return;
        }
        std::string method = req["method"].get<std::string>();
        nlohmann::json params = req.contains("params") ? req["params"] : nlohmann::json::object();
        if (!params.is_object() && !params.is_null()) {
            sendJson(socket, {
                {"id", id},
                {"ok", false},
                {"error", {{"code", "invalid_params"}, {"message", "'params' must be a JSON object"}}},
            });
            return;
        }
        if (params.is_null()) {
            params = nlohmann::json::object();
        }
        auto resp = api->dispatch(QString::fromStdString(method), params);
        resp["id"] = id;
        sendJson(socket, resp);
    } catch (const nlohmann::json::parse_error &e) {
        sendJson(socket, {
            {"id", id},
            {"ok", false},
            {"error", {{"code", "parse_error"}, {"message", e.what()}}},
        });
    } catch (const std::exception &e) {
        sendJson(socket, {
            {"id", id},
            {"ok", false},
            {"error", {{"code", "internal_error"}, {"message", e.what()}}},
        });
    }
}

void AgentServer::sendJson(QTcpSocket *socket, const nlohmann::json &obj)
{
    if (!socket || socket->state() != QAbstractSocket::ConnectedState) {
        return;
    }
    std::string payload = obj.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
    payload.push_back('\n');
    socket->write(payload.data(), static_cast<qint64>(payload.size()));
    socket->flush();
}
