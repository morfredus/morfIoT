#pragma once
#include <QHash>
#include <QTcpServer>
#include <QTcpSocket>

// Faux serveur HTTP pour le pont Hue et le cloud Tado : une reponse par route.
class FakeHttp : public QTcpServer {
public:
    QHash<QByteArray, QByteArray> routes;   // "METHODE /chemin" -> corps JSON
    QList<QByteArray> seen;                 // "METHODE /chemin corps"

    FakeHttp() {
        connect(this, &QTcpServer::newConnection, this, [this]() {
            QTcpSocket* s = nextPendingConnection();
            connect(s, &QTcpSocket::readyRead, this, [this, s]() {
                const QByteArray buf = s->property("buf").toByteArray() + s->readAll();
                s->setProperty("buf", buf);
                const int end = buf.indexOf("\r\n\r\n");
                const int at = buf.toLower().indexOf("content-length:");
                const int length = at < 0 ? 0 : buf.mid(at + 15, buf.indexOf("\r\n", at) - at - 15)
                                                    .trimmed().toInt();
                if (end < 0 || buf.size() < end + 4 + length)
                    return;
                const QList<QByteArray> line = buf.left(buf.indexOf("\r\n")).split(' ');
                const QByteArray route = line.value(0) + ' ' + line.value(1);
                seen << route + ' ' + buf.mid(end + 4);
                const QByteArray body = routes.value(route, "{}");
                s->write("HTTP/1.1 " + QByteArray(routes.contains(route) ? "200 OK" : "404 No")
                         + "\r\nContent-Type: application/json\r\nContent-Length: "
                         + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                s->disconnectFromHost();
            });
        });
    }
    QString base() const { return "http://127.0.0.1:" + QString::number(serverPort()); }
};
