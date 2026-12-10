#pragma once
#include <functional>
#include <vector>
#include <memory>

namespace HuntEngine {
template <typename... Args>
class Signal
{
public:
    using Callback = std::function<bool(Args...)>;

    // Connect any callable (lambda, free function, etc.)
    void Connect(Callback callback)
    {
        m_Callbacks.push_back(std::move(callback));
    }

    // Connect a shared_ptr + member function – no boilerplate for the user!
    template <typename T, typename... MemberArgs>
    void Connect(std::shared_ptr<T> obj, void (T::*member)(Args...))
    {
        std::weak_ptr<T> weak = obj;
        Connect([weak, member](Args... args) -> bool {
            if (auto shared = weak.lock()) {
                (shared.get()->*member)(args...);
                return true;
            }
            return false;
        });
    }

    void Emit(Args... args) const
    {
        for (auto it = m_Callbacks.begin(); it != m_Callbacks.end(); ) {
            if (*it && (*it)(args...)) {
                ++it;
            } else {
                it = m_Callbacks.erase(it);
            }
        }
    }

private:
    mutable std::vector<Callback> m_Callbacks;
};

template <size_t MaxListeners, typename... Args>
class FastSignal
{
public:
    using Callback = void(*)(Args...);

    bool Connect(Callback callback)
    {
        if (m_Count < MaxListeners)
        {
            m_Callbacks[m_Count++] = callback;
            return true;
        }
        return false;
    }

    void Emit(Args... args) const
    {
        for (size_t i = 0; i < m_Count; ++i)
        {
            m_Callbacks[i](args...);
        }
    }

private:
    std::array<Callback, MaxListeners> m_Callbacks{};
    size_t m_Count = 0;
};
} // namespace HuntEngine