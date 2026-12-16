#pragma once
// InterpThread: the thread that runs Xell code (generators and async tasks).
//
// macOS gives a secondary thread 512 KB of stack, far too little for the
// interpreter to reach RecursionError, and std::thread cannot ask for more.
// There it is built on pthreads with the same 64 MB the executables give the
// main thread. Elsewhere it is std::thread (Linux follows `ulimit -s`, Windows
// the executable's /STACK reserve).
//
// XELL_PTHREAD_INTERP selects the pthread version on other POSIX systems too,
// so it can be tested there.

#include <thread>

#if defined(__APPLE__) || defined(XELL_PTHREAD_INTERP)
#include <cstddef>
#include <memory>
#include <pthread.h>
#include <system_error>
#include <type_traits>
#include <utility>

namespace xell
{
    class InterpThread
    {
    public:
        static constexpr std::size_t STACK_BYTES = 64u * 1024u * 1024u;

        InterpThread() = default;

        template <class F, class = std::enable_if_t<!std::is_same_v<std::decay_t<F>, InterpThread>>>
        explicit InterpThread(F &&f)
        {
            using Fn = std::decay_t<F>;
            auto fn = std::make_unique<Fn>(std::forward<F>(f));
            pthread_attr_t attr;
            pthread_attr_init(&attr);
            pthread_attr_setstacksize(&attr, STACK_BYTES);
            const int rc = pthread_create(&thread_, &attr, &run<Fn>, fn.get());
            pthread_attr_destroy(&attr);
            if (rc != 0)
                throw std::system_error(rc, std::generic_category(), "cannot start a thread");
            fn.release(); // owned by the thread now
            joinable_ = true;
        }

        InterpThread(InterpThread &&other) noexcept { *this = std::move(other); }

        InterpThread &operator=(InterpThread &&other) noexcept
        {
            if (joinable_)
                std::terminate(); // as std::thread does
            thread_ = other.thread_;
            joinable_ = std::exchange(other.joinable_, false);
            return *this;
        }

        ~InterpThread()
        {
            if (joinable_)
                std::terminate();
        }

        bool joinable() const { return joinable_; }
        bool isCurrent() const { return joinable_ && pthread_equal(thread_, pthread_self()); }

        void join()
        {
            pthread_join(thread_, nullptr);
            joinable_ = false;
        }

        void detach()
        {
            pthread_detach(thread_);
            joinable_ = false;
        }

    private:
        template <class Fn>
        static void *run(void *arg)
        {
            std::unique_ptr<Fn> fn(static_cast<Fn *>(arg));
            (*fn)();
            return nullptr;
        }

        pthread_t thread_{};
        bool joinable_ = false;
    };
}
#else
namespace xell
{
    class InterpThread : public std::thread
    {
    public:
        using std::thread::thread;
        bool isCurrent() const { return get_id() == std::this_thread::get_id(); }
    };
}
#endif
