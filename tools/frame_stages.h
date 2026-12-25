#pragma once

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQuickWindow>
#include <QOpenGLContext>
#include <array>
#include <chrono>
#include <cstdio>
#include <memory>
#include <mutex>
#include <vector>

// Direct connections observe Qt's render thread. These are CPU wall times.
struct FrameStages {
    using Clock = std::chrono::steady_clock;
    std::mutex mutex;
    bool active = false;
    Clock::time_point syncStart, renderStart, lastSwap;
    std::vector<double> sync, render, swaps, gpu;
    using Gen = void (*)(GLsizei, GLuint *);
    using Delete = void (*)(GLsizei, const GLuint *);
    using Begin = void (*)(GLenum, GLuint);
    using End = void (*)(GLenum);
    using Available = void (*)(GLuint, GLenum, GLuint *);
    using Result = void (*)(GLuint, GLenum, quint64 *);
    Gen gen = nullptr;
    Delete del = nullptr;
    Begin begin = nullptr;
    End end = nullptr;
    Available available = nullptr;
    Result result = nullptr;
    struct Query {
        GLuint id = 0;
        unsigned session = 0;
        bool pending = false;
    };
    std::array<Query, 8> queries;
    void initializeQueries() {
        auto *context = QOpenGLContext::currentContext();
        if (!context || gen) return;
        const bool ext = context->isOpenGLES();
        if (ext && !context->hasExtension("GL_EXT_disjoint_timer_query")) return;
        if (!ext && !context->hasExtension("GL_ARB_timer_query")) return;
        auto proc = [context, ext](const char *base, const char *extension) {
            return context->getProcAddress(ext ? extension : base);
        };
        gen = reinterpret_cast<Gen>(proc("glGenQueries", "glGenQueriesEXT"));
        del = reinterpret_cast<Delete>(proc("glDeleteQueries", "glDeleteQueriesEXT"));
        begin = reinterpret_cast<Begin>(proc("glBeginQuery", "glBeginQueryEXT"));
        end = reinterpret_cast<End>(proc("glEndQuery", "glEndQueryEXT"));
        available = reinterpret_cast<Available>(proc("glGetQueryObjectuiv", "glGetQueryObjectuivEXT"));
        result = reinterpret_cast<Result>(proc("glGetQueryObjectui64v", "glGetQueryObjectui64vEXT"));
        if (!(gen && del && begin && end && available && result)) { gen = nullptr; return; }
        for (auto &query : queries) gen(1, &query.id);
    }
    unsigned session = 0;
    int current = -1;

    static double elapsed(Clock::time_point start) {
        return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    }
    void start() {
        std::lock_guard lock(mutex);
        sync.clear(); render.clear(); swaps.clear(); gpu.clear(); lastSwap = {};
        ++session;
        active = true;
    }
    QJsonObject finish() {
        std::lock_guard lock(mutex);
        active = false;
        auto array = [](const std::vector<double> &values) {
            QJsonArray result;
            for (double value : values) result.append(value);
            return result;
        };
        return {{"syncMs", array(sync)}, {"renderCpuMs", array(render)}, {"swapMs", array(swaps)}, {"gpuMs", array(gpu)}};
    }
    static std::shared_ptr<FrameStages> attach(QQuickWindow *window) {
        auto stages = std::make_shared<FrameStages>();
        QObject::connect(window, &QQuickWindow::beforeSynchronizing, window, [stages] {
            stages->syncStart = Clock::now();
        }, Qt::DirectConnection);
        QObject::connect(window, &QQuickWindow::afterSynchronizing, window, [stages] {
            std::lock_guard lock(stages->mutex);
            if (stages->active) stages->sync.push_back(elapsed(stages->syncStart));
        }, Qt::DirectConnection);
        QObject::connect(window, &QQuickWindow::beforeRendering, window, [stages] {
            std::lock_guard lock(stages->mutex);
            stages->renderStart = Clock::now();
            if (!stages->active) return;
            stages->initializeQueries();
            if (!stages->gen) return;
            for (int i = 0; i < int(stages->queries.size()); ++i) {
                auto &query = stages->queries[size_t(i)];
                if (!query.id) continue;
                if (query.pending) {
                    GLuint ready = 0;
                    stages->available(query.id, 0x8867 /* GL_QUERY_RESULT_AVAILABLE */, &ready);
                    if (ready) {
                        quint64 ns = 0;
                        stages->result(query.id, 0x8866 /* GL_QUERY_RESULT */, &ns);
                        if (query.session == stages->session) stages->gpu.push_back(double(ns) / 1e6);
                        query.pending = false;
                    }
                }
                if (stages->current != -1 || query.pending) continue;
                query.session = stages->session;
                stages->begin(0x88BF /* GL_TIME_ELAPSED */, query.id);
                stages->current = i;
            }
        }, Qt::DirectConnection);
        QObject::connect(window, &QQuickWindow::afterRendering, window, [stages] {
            std::lock_guard lock(stages->mutex);
            if (stages->active) stages->render.push_back(elapsed(stages->renderStart));
        }, Qt::DirectConnection);
        QObject::connect(window, &QQuickWindow::frameSwapped, window, [stages] {
            std::lock_guard lock(stages->mutex);
            if (stages->current != -1 && QOpenGLContext::currentContext()) {
                auto &query = stages->queries[size_t(stages->current)];
                stages->end(0x88BF /* GL_TIME_ELAPSED */);
                query.pending = true;
                stages->current = -1;
            }
            if (!stages->active) return;
            auto now = Clock::now();
            if (stages->lastSwap != Clock::time_point{})
                stages->swaps.push_back(std::chrono::duration<double, std::milli>(now - stages->lastSwap).count());
            stages->lastSwap = now;
        }, Qt::DirectConnection);
        QObject::connect(window, &QQuickWindow::sceneGraphInvalidated, window, [stages] {
            std::lock_guard lock(stages->mutex);
            for (auto &query : stages->queries) {
                if (query.id && stages->del && QOpenGLContext::currentContext()) stages->del(1, &query.id);
                query = {};
            }
            stages->gen = nullptr;
            stages->current = -1;
        }, Qt::DirectConnection);
        return stages;
    }
};

inline void reportStages(const char *operation, const std::shared_ptr<FrameStages> &stages) {
    auto data = stages->finish();
    data.insert("operation", QString::fromLatin1(operation));
    const auto json = QJsonDocument(data).toJson(QJsonDocument::Compact);
    std::fprintf(stderr, "ORBIT_STAGES %s\n", json.constData());
    std::fflush(stderr);
}
