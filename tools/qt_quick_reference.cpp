#include <QGuiApplication>
#include <QQuickWindow>
#include <cstdio>

int main(int argc, char **argv) {
    QGuiApplication app(argc, argv);
    QQuickWindow window;
    window.resize(960, 640);
    QObject::connect(&window, &QQuickWindow::sceneGraphInitialized, &app, [] {
        std::fputs("ORBIT_READY\n", stderr);
        std::fflush(stderr);
    });
    window.show();
    return app.exec();
}
