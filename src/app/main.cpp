#include "filesystem/directory_model.h"

#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QDebug>
#include <cstdio>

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
    std::fputs("ORBIT_READY\n", stderr);
    std::fflush(stderr);
    if (app.arguments().contains(QStringLiteral("--smoke-test"))) return 0;
    return app.exec();
}
