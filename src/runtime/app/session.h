// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <future>
#include <mutex>

namespace f355 {
// The window thread owns the lifecycle and joins the worker before every
// snapshot. Only the CPU thread sets and consumes the soft-reset request.
class Session {
public:
    void loadGame(const char* index);
    void start();
    bool running() const { return state == Running; }
    bool render();
    void stop();
    void term();
    void requestReset();

private:
    enum State { Uninitialized, Init, Loaded, Running, Error, Terminated };
    State state = Uninitialized;
    bool resetRequested = false;
    std::mutex mutex;
    std::shared_future<void> threadResult;

    void init();
    void dc_reset(bool hard);
    void run();
    bool restartCpu();
    bool checkStatus(bool wait = false);
    void unloadGame();
};
extern Session session;
} // namespace f355
