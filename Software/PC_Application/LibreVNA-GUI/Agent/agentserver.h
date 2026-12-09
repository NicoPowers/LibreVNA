#ifndef AGENTSERVER_H
#define AGENTSERVER_H

#include "json.hpp"

#include <QByteArray>
#include <QHash>
#include <QHostAddress>
#include <QObject>
#include <QTcpServer>
#include <QTcpSocket>

class AppWindow;
class AgentAPI;

class AgentServer : public QObject
{
    Q_OBJECT
public:
    explicit AgentServer(AppWindow *window, int port = 19543, const QHostAddress &host = QHostAddress::LocalHost, QObject *parent = nullptr);
    ~AgentServer();

    bool isListening() const;
    int port() const;
    QString host() const;
    int clientCount() const;

private slots:
    void onNewConnection();
    void onReadyRead();
    void onDisconnected();

private:
    void handleLine(QTcpSocket *socket, const QByteArray &line);
    void sendJson(QTcpSocket *socket, const nlohmann::json &obj);

    QTcpServer server;
    QHash<QTcpSocket *, QByteArray> buffers;
    AgentAPI *api;
    int listenPort;
    QHostAddress listenHost;
};

#endif // AGENTSERVER_H
