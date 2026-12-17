#include "settings_dialog_shell.hpp"
#include "settings_widgets.hpp"

#include <QGridLayout>
#include <QIntValidator>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QNetworkProxy>
#include <QTimer>
#include <QSignalBlocker>
#include <QTcpSocket>
#include <QVBoxLayout>

namespace swooframe::ui {

void SettingsDialogShell::bindProxy(SettingsRows* rows) {
    auto* widget = new QWidget();
    widget->setMaximumWidth(470);
    auto* layout = new QVBoxLayout(widget);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(8);
    auto* mode = new QComboBox(widget);
    mode->setFixedWidth(200);
    mode->addItem(QStringLiteral("使用系统代理"), 0);
    mode->addItem(QStringLiteral("不使用代理"), 2);
    mode->addItem(QStringLiteral("Socks5"), 1);
    mode->addItem(QStringLiteral("HTTP"), 3);
    layout->addWidget(mode);
    auto* endpoint = new QWidget(widget);
    auto* fields = new QGridLayout(endpoint);
    fields->setContentsMargins(0, 2, 0, 0);
    fields->setHorizontalSpacing(10);
    fields->setVerticalSpacing(6);
    auto* host = new QLineEdit(endpoint);
    auto* port = new QLineEdit(endpoint);
    auto* user = new QLineEdit(endpoint);
    auto* password = new QLineEdit(endpoint);
    host->setPlaceholderText(QStringLiteral("代理服务器地址，如 127.0.0.1"));
    port->setPlaceholderText(QStringLiteral("端口 (1–65535)"));
    port->setValidator(new QIntValidator(1, 65535, port));
    port->setFixedWidth(120);
    user->setPlaceholderText(QStringLiteral("用户名（可选）"));
    password->setPlaceholderText(QStringLiteral("密码（可选）"));
    password->setEchoMode(QLineEdit::Password);
    fields->addWidget(new QLabel(QStringLiteral("服务器")), 0, 0);
    fields->addWidget(host, 0, 1);
    fields->addWidget(new QLabel(QStringLiteral("端口")), 0, 2);
    fields->addWidget(port, 0, 3);
    fields->addWidget(new QLabel(QStringLiteral("用户名")), 1, 0);
    fields->addWidget(user, 1, 1);
    fields->addWidget(new QLabel(QStringLiteral("密码")), 1, 2);
    fields->addWidget(password, 1, 3);
    fields->setColumnStretch(1, 1);
    auto* verify = new QPushButton(QStringLiteral("验证代理"), endpoint);
    auto* result = new QLabel(endpoint);
    result->setWordWrap(true);
    fields->addWidget(verify, 2, 0, 1, 2, Qt::AlignLeft);
    fields->addWidget(result, 2, 2, 1, 2);
    layout->addWidget(endpoint);

    auto sync = [this, mode, endpoint, host, port, user, password]() {
        const auto proxy = QJsonDocument::fromJson(QByteArray::fromStdString(data_.network_proxy)).object();
        const auto kind = proxy.value("type").toInt();
        const QSignalBlocker blocker(mode);
        mode->setCurrentIndex(qMax(0, mode->findData(kind)));
        endpoint->setVisible((kind & 1) != 0);
        host->setText(proxy.value("host").toString());
        const int value = proxy.value("port").toInt();
        port->setText(value ? QString::number(value) : QString());
        user->setText(proxy.value("username").toString());
        password->setText(proxy.value("password").toString());
    };
    sync();
    const auto save = [this, mode, endpoint, host, port, user, password, result]() {
        const auto kind = mode->currentData().toInt();
        endpoint->setVisible((kind & 1) != 0);
        const QJsonObject proxy{{"type", kind}, {"host", host->text().trimmed()}, {"port", port->text().toInt()},
                                {"username", user->text().trimmed()}, {"password", password->text()}};
        if (kind == 0 && host->text().isEmpty() && port->text().isEmpty() && user->text().isEmpty() && password->text().isEmpty()) {
            data_.network_proxy.clear();
        } else {
            data_.network_proxy = QJsonDocument(proxy).toJson(QJsonDocument::Compact).toStdString();
        }
        result->clear();
        notifyFieldMutated();
    };
    connect(mode, &QComboBox::currentIndexChanged, this, save);
    for (auto* edit : {host, port, user, password}) connect(edit, &QLineEdit::editingFinished, this, save);
    connect(verify, &QPushButton::clicked, this, [verify, result, host, port]() {
        const auto address = host->text().trimmed();
        const auto number = port->text().toUInt();
        if (address.isEmpty() || number == 0 || number > 65535) {
            result->setText(QStringLiteral("请先填写有效的代理服务器地址与端口（1～65535）"));
            return;
        }
        verify->setEnabled(false);
        result->setText(QStringLiteral("正在验证…"));
        auto* socket = new QTcpSocket(verify);
        socket->setProxy(QNetworkProxy::NoProxy);
        const auto finish = [socket, verify, result](const QString& message) {
            if (verify->isEnabled()) return;
            verify->setEnabled(true);
            result->setText(message);
            socket->deleteLater();
        };
        connect(socket, &QTcpSocket::connected, verify, [finish]() { finish(QStringLiteral("已连接代理服务器")); });
        connect(socket, &QTcpSocket::errorOccurred, verify, [socket, finish]() { finish(socket->errorString()); });
        QTimer::singleShot(5000, socket, [finish]() { finish(QStringLiteral("连接代理服务器超时")); });
        socket->connectToHost(address, quint16(number));
    });
    registerBoundWidget("network_proxy", widget, sync);
    rows->addRow(QStringLiteral("网络代理"), widget);
}

}  // namespace swooframe::ui
