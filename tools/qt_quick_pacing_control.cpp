#include "frame_stages.h"
#include <QGuiApplication>
#include <QOpenGLFunctions>
#include <QTimer>

int main(int argc, char **argv) {
    QGuiApplication app(argc, argv);
    QQuickWindow window;
    window.resize(960, 640);
    window.setTitle(QStringLiteral("Orbit"));
    auto stages = FrameStages::attach(&window);
    QObject::connect(&window, &QQuickWindow::sceneGraphInitialized, &window, [] {
        if (auto *context = QOpenGLContext::currentContext()) {
            const auto *renderer = context->functions()->glGetString(GL_RENDERER);
            if (renderer) std::fprintf(stderr, "CONTROL_GPU %s\n", reinterpret_cast<const char *>(renderer));
        }
    }, Qt::DirectConnection);
    window.show();
    QTimer::singleShot(3000, &app, [&] {
        std::fprintf(stderr, "CONTROL_SIZE %d %d\n", window.width(), window.height());
        stages->start();
        auto connection = QObject::connect(&window, &QQuickWindow::frameSwapped, &window, [&window] {
            static bool alternate = false;
            alternate = !alternate;
            window.setColor(alternate ? QColor("#202020") : QColor("#212121"));
            window.update();
        }, Qt::QueuedConnection);
        window.update();
        QTimer::singleShot(2000, &app, [&, connection] {
            QObject::disconnect(connection);
            reportStages("pace", stages);
            app.quit();
        });
    });
    return app.exec();
}
