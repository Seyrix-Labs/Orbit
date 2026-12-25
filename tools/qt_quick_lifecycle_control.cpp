#include <QGuiApplication>
#include <QQuickWindow>
#include <QQuickItem>
#include <QSGSimpleRectNode>
#include <QSGRendererInterface>
#include <QThread>
#include <QTimer>

#include <atomic>
#include <cstdio>
#include <string>
#include <utility>

class Rectangle final : public QQuickItem {
public:
    explicit Rectangle(QQuickItem *parent) : QQuickItem(parent) { setFlag(ItemHasContents); }

protected:
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override {
        auto *node = old ? static_cast<QSGSimpleRectNode *>(old) : new QSGSimpleRectNode;
        node->setRect(boundingRect());
        node->setColor(Qt::blue);
        return node;
    }
};

class Control final : public QObject {
public:
    Control(QGuiApplication &app, std::string expected, bool draw)
        : app(app), expected(std::move(expected)), draw(draw) {
        app.setQuitOnLastWindowClosed(false);
        QObject::connect(&timer, &QTimer::timeout, this, [this] { resizeWindow(); });
        createWindow();
    }

private:
    void createWindow() {
        if (cycles == 8) {
            const auto thread = renderThread.load();
            const bool separate = thread && thread != guiThread;
            const int api = graphicsApi.load();
            std::printf("cycles=%d resizes=%d frames=%d windows_with_frames=%d graphics_api=%d render_thread=%s\n",
                        cycles, resizes, frames.load(), windowsWithFrames, api,
                        !thread ? "unknown" : separate ? "separate" : "same");
            const bool correctBackend = expected == "software" ? api == QSGRendererInterface::Software && !separate
                                       : api == QSGRendererInterface::Vulkan && separate == (expected == "vulkan");
            app.exit(resizes == 320 && windowsWithFrames == 8 && thread && correctBackend ? 0 : 1);
            return;
        }

        window = new QQuickWindow;
        if (draw) {
            rectangle = new Rectangle(window->contentItem());
            rectangle->setSize(window->size());
        }
        windowFrames = 0;
        window->resize(960, 640);
        QObject::connect(window, &QQuickWindow::sceneGraphInitialized, window, [this, current = window] {
            renderThread = reinterpret_cast<quintptr>(QThread::currentThreadId());
            graphicsApi = current->rendererInterface()->graphicsApi();
        }, Qt::DirectConnection);
        QObject::connect(window, &QQuickWindow::frameSwapped, window, [this] {
            ++frames;
            ++windowFrames;
        }, Qt::DirectConnection);
        window->show();
        resizeCount = 0;
        timer.start(25);
    }

    void resizeWindow() {
        if (resizeCount == 40) {
            timer.stop();
            window->close();
            delete window;
            window = nullptr;
            if (windowFrames.load() >= 2)
                ++windowsWithFrames;
            ++cycles;
            QTimer::singleShot(20, this, [this] { createWindow(); });
            return;
        }
        const QSize size = (resizeCount++ % 2) ? QSize(960, 640) : QSize(800, 520);
        window->resize(size);
        if (rectangle) rectangle->setSize(size);
        ++resizes;
    }

    QGuiApplication &app;
    QQuickWindow *window = nullptr;
    Rectangle *rectangle = nullptr;
    QTimer timer{this};
    quintptr guiThread = reinterpret_cast<quintptr>(QThread::currentThreadId());
    std::atomic<quintptr> renderThread{0};
    std::atomic<int> graphicsApi{0};
    std::atomic_int frames{0};
    std::atomic_int windowFrames{0};
    int cycles = 0;
    int resizeCount = 0;
    int windowsWithFrames = 0;
    int resizes = 0;
    const std::string expected;
    const bool draw;
};

int main(int argc, char **argv) {
    QGuiApplication app(argc, argv);
    if ((argc != 2 && (argc != 3 || std::string(argv[2]) != "draw")) ||
        (std::string(argv[1]) != "software" && std::string(argv[1]) != "vulkan" &&
         std::string(argv[1]) != "vulkan-basic"))
        return 2;
    Control control(app, argv[1], argc == 3);
    return app.exec();
}
