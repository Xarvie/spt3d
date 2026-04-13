#pragma once
#include <functional>

namespace spt3d {

class LoadingBarrier {
public:
    LoadingBarrier() = default;

    void expect(int count) {
        m_expected = count;
        m_arrived  = 0;
        m_done     = false;
    }

    void onReady(std::function<void()> cb) {
        m_callback = std::move(cb);
    }

    void arrive() {
        if (m_done) return;
        ++m_arrived;
        if (m_arrived >= m_expected) {
            m_done = true;
            if (m_callback) m_callback();
        }
    }

    bool isDone()   const { return m_done; }
    int  arrived()  const { return m_arrived; }
    int  expected() const { return m_expected; }

    void reset() {
        m_expected = 0;
        m_arrived  = 0;
        m_done     = false;
        m_callback = nullptr;
    }

private:
    int m_expected = 0;
    int m_arrived  = 0;
    bool m_done    = false;
    std::function<void()> m_callback;
};

} // namespace spt3d
