// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <coroutine>
#include <exception>
#include <functional>
#include <memory>
#include <optional>
#include <tuple>

// Work that waits for answers, written from top to bottom. Who holds a Task can drop it at any moment: everything
// that it waits for is forgotten, and an answer that comes later does nothing.
template<class T>
class Task
{
public:
    struct promise_type {
        std::optional<T> value;
        std::coroutine_handle<> after;
        Task get_return_object() { return Task(std::coroutine_handle<promise_type>::from_promise(*this)); }
        std::suspend_always initial_suspend() noexcept { return {}; }
        struct End {
            bool await_ready() noexcept { return false; }
            std::coroutine_handle<> await_suspend(std::coroutine_handle<promise_type> self) noexcept { return self.promise().after ? self.promise().after : std::noop_coroutine(); }
            void await_resume() noexcept {}
        };
        End final_suspend() noexcept { return {}; }
        void return_value(T what) { value = std::move(what); }
        void unhandled_exception() { std::terminate(); }
    };

    Task() = default;
    Task(Task &&other) noexcept : m_self(std::exchange(other.m_self, {})) {}
    Task &operator=(Task &&other) noexcept
    {
        std::swap(m_self, other.m_self);
        return *this;
    }
    ~Task()
    {
        if (m_self)
            m_self.destroy();
    }
    void start() { m_self.resume(); }
    bool running() const { return m_self && !m_self.done(); }

    bool await_ready() const { return false; }
    std::coroutine_handle<> await_suspend(std::coroutine_handle<> who)
    {
        m_self.promise().after = who;
        return m_self;
    }
    T await_resume() { return std::move(*m_self.promise().value); }

private:
    explicit Task(std::coroutine_handle<promise_type> self) : m_self(self) {}
    std::coroutine_handle<promise_type> m_self;
};

// What a function with a callback answers, always later and never at once: const auto [a, b] = co_await Reply<A, B>([&](auto then) { ask(then); });
template<class... Args>
class Reply
{
public:
    using Then = std::function<void(const Args &...)>;
    explicit Reply(std::function<void(const Then &)> ask) : m_ask(std::move(ask)) {}
    bool await_ready() const { return false; }
    void await_suspend(std::coroutine_handle<> who)
    {
        m_ask([this, who, here = std::weak_ptr<int>(m_here)](const Args &...args) {
            if (here.expired())
                return;
            m_said.emplace(args...);
            who.resume();
        });
    }
    std::tuple<Args...> await_resume() { return std::move(*m_said); }

private:
    std::function<void(const Then &)> m_ask;
    std::optional<std::tuple<Args...>> m_said;
    std::shared_ptr<int> m_here = std::make_shared<int>(0);
};
