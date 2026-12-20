#include <QCoreApplication>
#include <QEventLoop>
#include <QMetaObject>
#include <QMutex>
#include <QMutexLocker>
#include <QObject>
#include <QThreadPool>
#include <QTimer>
#include <QWaitCondition>

#include <atomic>
#include <mutex>
#include <string_view>
#include <thread>

int main(int argc, char **argv) {
    QCoreApplication application(argc, argv);
    if (argc != 2) return 2;
    const std::string_view mode(argv[1]);

    if (mode == "race") {
        int value = 0;
        std::thread first([&] { for (int i = 0; i < 100'000; ++i) ++value; });
        std::thread second([&] { for (int i = 0; i < 100'000; ++i) ++value; });
        first.join();
        second.join();
        return value == 200'000 ? 0 : 1;
    }
    if (mode == "synchronized") {
        int value = 0;
        std::mutex mutex;
        auto increment = [&] {
            for (int i = 0; i < 100'000; ++i) {
                const std::lock_guard lock(mutex);
                ++value;
            }
        };
        std::thread first(increment);
        std::thread second(increment);
        first.join();
        second.join();
        return value == 200'000 ? 0 : 1;
    }
    if (mode == "waitcondition") {
        QMutex mutex;
        QWaitCondition condition;
        bool ready = false;
        std::thread worker([&] {
            QMutexLocker lock(&mutex);
            ready = true;
            condition.wakeOne();
        });
        {
            QMutexLocker lock(&mutex);
            while (!ready) condition.wait(&mutex);
        }
        worker.join();
        return 0;
    }
    if (mode == "threadpool") {
        QThreadPool pool;
        pool.setMaxThreadCount(2);
        std::atomic_int completed = 0;
        for (int i = 0; i < 16; ++i) pool.start([&] { ++completed; });
        pool.waitForDone();
        return completed == 16 ? 0 : 1;
    }
    if (mode == "queued") {
        QObject receiver;
        QEventLoop loop;
        bool delivered = false;
        std::thread worker([&] {
            QMetaObject::invokeMethod(&receiver, [&] {
                delivered = true;
                loop.quit();
            }, Qt::QueuedConnection);
        });
        QTimer::singleShot(5000, &loop, &QEventLoop::quit);
        loop.exec();
        worker.join();
        return delivered ? 0 : 1;
    }
    return 2;
}
