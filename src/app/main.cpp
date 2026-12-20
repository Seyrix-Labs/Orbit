#include "filesystem/directory_model.h"

#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QJsonObject>
#include <QCryptographicHash>
#include <QSocketNotifier>
#include <QTextStream>
#include <QPointer>
#include <QTimer>
#include <functional>
#include <algorithm>
#include <QDebug>
#include <cstdio>
#include <malloc.h>
#include <unistd.h>

int main(int argc, char *argv[]) {
    QGuiApplication app(argc, argv);
    QGuiApplication::setApplicationName(QStringLiteral("Orbit"));
    QGuiApplication::setApplicationDisplayName(QStringLiteral("Orbit"));
    QGuiApplication::setOrganizationName(QStringLiteral("Seyrix"));
    QGuiApplication::setApplicationVersion(QStringLiteral(ORBIT_VERSION));
    QQuickStyle::setStyle(QStringLiteral("Basic"));

    DirectoryModel directoryModel;
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("directoryModel"), &directoryModel);
    engine.loadFromModule(QStringLiteral("Orbit"), QStringLiteral("Main"));
    if (engine.rootObjects().isEmpty()) return 1;
    if (app.arguments().contains(QStringLiteral("--validation-probe"))) {
        QElapsedTimer clock;
        clock.start();
        auto heartbeat = std::make_shared<QElapsedTimer>();
        heartbeat->start();
        auto lastBeat = std::make_shared<qint64>(0);
        auto maxDelay = std::make_shared<qint64>(0);
        auto *beatTimer = new QTimer(&app);
        beatTimer->setInterval(1);
        QObject::connect(beatTimer, &QTimer::timeout, &app, [heartbeat, lastBeat, maxDelay] {
            const qint64 now = heartbeat->elapsed();
            if (*lastBeat) *maxDelay = std::max(*maxDelay, now - *lastBeat - 1);
            *lastBeat = now;
        });
        QPointer<QObject> root = engine.rootObjects().first();
        auto firstBatch = std::make_shared<bool>(true);
        auto report = std::make_shared<std::function<void(const char *)>>([&, root, clock, maxDelay](const char *event) {
            QByteArray names;
            QElapsedTimer hashTimer;
            hashTimer.start();
            if ((qstrcmp(event, "state") == 0 && directoryModel.state() == QLatin1String("ready")) ||
                qstrcmp(event, "model-reset") == 0) {
                for (int row = 0; row < directoryModel.rowCount(); ++row) {
                    names += directoryModel.data(directoryModel.index(row), DirectoryModel::NameRole).toString().toUtf8();
                    names += '\0';
                }
            }
            QJsonObject value{{QStringLiteral("event"), QString::fromLatin1(event)},
                              {QStringLiteral("ms"), clock.elapsed()},
                              {QStringLiteral("requestedPath"), directoryModel.requestedPath()},
                              {QStringLiteral("path"), directoryModel.path()},
                              {QStringLiteral("state"), directoryModel.state()},
                              {QStringLiteral("rows"), directoryModel.rowCount()},
                              {QStringLiteral("historySize"), directoryModel.historySize()},
                              {QStringLiteral("historyIndex"), directoryModel.historyIndex()},
                              {QStringLiteral("liveGenerationCount"), DirectoryModel::liveGenerationCount()},
                              {QStringLiteral("liveGenerationMappedBytes"), DirectoryModel::liveGenerationMappedBytes()},
                              {QStringLiteral("displayedRows"), root ? root->property("validationDisplayCount").toInt() : -1},
                              {QStringLiteral("delegates"), root ? root->property("validationDelegateCount").toInt() : -1},
                              {QStringLiteral("nameHash"), names.isEmpty() && directoryModel.rowCount() != 0
                                  ? QString() : QString::fromLatin1(QCryptographicHash::hash(names, QCryptographicHash::Sha256).toHex())},
                              {QStringLiteral("heartbeatMaxDelayMs"), *maxDelay},
                              {QStringLiteral("validationHashMs"), hashTimer.elapsed()},
                              {QStringLiteral("error"), directoryModel.errorString()}};
            const auto allocator = mallinfo2();
            value.insert(QStringLiteral("allocatorAllocatedKiB"), static_cast<qint64>(allocator.uordblks / 1024));
            value.insert(QStringLiteral("allocatorFreeKiB"), static_cast<qint64>(allocator.fordblks / 1024));
            value.insert(QStringLiteral("allocatorArenaKiB"), static_cast<qint64>(allocator.arena / 1024));
            QTextStream out(stderr);
            out << "ORBIT_PROBE " << QJsonDocument(value).toJson(QJsonDocument::Compact) << Qt::endl;
        });
        QObject::connect(&directoryModel, &QAbstractItemModel::rowsInserted, &app, [report, firstBatch] {
            if (*firstBatch) { *firstBatch = false; (*report)("batch"); }
        });
        QObject::connect(&directoryModel, &QAbstractItemModel::modelReset, &app, [report, &app] {
            QTimer::singleShot(0, &app, [report] { (*report)("model-reset"); });
        });
        QObject::connect(&directoryModel, &DirectoryModel::stateChanged, &app, [report] { (*report)("state"); });
        QObject::connect(&directoryModel, &DirectoryModel::stateChanged, &app, [beatTimer, &directoryModel] {
            if (directoryModel.state() != QLatin1String("loading")) beatTimer->stop();
        });
        auto *input = new QSocketNotifier(STDIN_FILENO, QSocketNotifier::Read, &app);
        QObject::connect(input, &QSocketNotifier::activated, &app, [&, input, report, firstBatch] {
            input->setEnabled(false);
            QTextStream in(stdin);
            const QString command = in.readLine();
            if (command == QStringLiteral("BACK")) { *lastBeat = heartbeat->elapsed(); beatTimer->start(); directoryModel.back(); }
            else if (command == QStringLiteral("FORWARD")) { *lastBeat = heartbeat->elapsed(); beatTimer->start(); directoryModel.forward(); }
            else if (command == QStringLiteral("PARENT")) { *lastBeat = heartbeat->elapsed(); beatTimer->start(); directoryModel.parentDirectory(); }
            else if (command.startsWith(QStringLiteral("NAV "))) {
                *firstBatch = true;
                *lastBeat = heartbeat->elapsed();
                beatTimer->start();
                directoryModel.setPath(command.mid(4));
            }
            else if (command.startsWith(QStringLiteral("FILTER "))) directoryModel.setFilter(command.mid(7));
            else if (command.startsWith(QStringLiteral("SORT "))) directoryModel.setSortField(command.mid(5));
            else if (command == QStringLiteral("QUIT")) { app.quit(); return; }
            (*report)("request");
            input->setEnabled(true);
        });
        (*report)("qml-loaded");
    }
    std::fputs("ORBIT_READY\n", stderr);
    std::fflush(stderr);
    if (app.arguments().contains(QStringLiteral("--smoke-test"))) return 0;
    return app.exec();
}
