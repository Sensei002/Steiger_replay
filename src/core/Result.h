// ---------------------------------------------------------------------------
// Result<T, E> — lightweight expected-style return type.
//
// We disable C++ exceptions in this project (see /D_HAS_EXCEPTIONS=0) for two
// reasons:
//   * smaller, faster binaries on the target hardware
//   * a deterministic capture/encode hot path that never throws
//
// Subsystems return Result<T, ErrorCode> instead. ErrorCode is a strongly-
// typed enum local to each module so callers can switch on it. There is no
// dynamic allocation, no RTTI, and the success path is always the cheap one.
// ---------------------------------------------------------------------------

#pragma once

#include <cstdint>
#include <new>
#include <type_traits>
#include <utility>

namespace steiger
{

// Empty success placeholder for Result<void, E>.
struct Unit {};

template <typename T, typename E>
class [[nodiscard]] Result
{
public:
    using value_type = T;
    using error_type = E;

    // --- factories ---------------------------------------------------------
    template <typename... Args>
    static Result ok(Args&&... args) noexcept(std::is_nothrow_constructible_v<T, Args...>)
    {
        Result r;
        ::new (&r.storage_.value) T(std::forward<Args>(args)...);
        r.hasValue_ = true;
        return r;
    }

    static Result err(E e) noexcept
    {
        Result r;
        ::new (&r.storage_.error) E(std::move(e));
        r.hasValue_ = false;
        return r;
    }

    // --- copy / move -------------------------------------------------------
    Result(Result&& other) noexcept { moveFrom(std::move(other)); }
    Result& operator=(Result&& other) noexcept
    {
        if (this != &other) { destroy(); moveFrom(std::move(other)); }
        return *this;
    }
    Result(const Result&)            = delete;
    Result& operator=(const Result&) = delete;

    ~Result() { destroy(); }

    // --- queries -----------------------------------------------------------
    [[nodiscard]] bool isOk()  const noexcept { return hasValue_; }
    [[nodiscard]] bool isErr() const noexcept { return !hasValue_; }
    explicit operator bool()   const noexcept { return hasValue_; }

    // --- accessors (UB if wrong side checked) -----------------------------
    T&       value() &       noexcept { return storage_.value; }
    const T& value() const & noexcept { return storage_.value; }
    T        value() &&      noexcept { return std::move(storage_.value); }

    E&       error() &       noexcept { return storage_.error; }
    const E& error() const & noexcept { return storage_.error; }

private:
    Result() noexcept : hasValue_{false} {}

    union Storage
    {
        Storage() {}
        ~Storage() {}
        T value;
        E error;
    } storage_;
    bool hasValue_;

    void destroy() noexcept
    {
        if (hasValue_) storage_.value.~T();
        else           storage_.error.~E();
    }
    void moveFrom(Result&& other) noexcept
    {
        hasValue_ = other.hasValue_;
        if (hasValue_) ::new (&storage_.value) T(std::move(other.storage_.value));
        else           ::new (&storage_.error) E(std::move(other.storage_.error));
    }
};

// Specialization for Result<void, E>.
template <typename E>
class [[nodiscard]] Result<void, E>
{
public:
    static Result ok()             noexcept { return Result{true,  E{}}; }
    static Result err(E e)         noexcept { return Result{false, std::move(e)}; }

    [[nodiscard]] bool isOk()  const noexcept { return hasValue_; }
    [[nodiscard]] bool isErr() const noexcept { return !hasValue_; }
    explicit operator bool()   const noexcept { return hasValue_; }

    const E& error() const noexcept { return error_; }

private:
    Result(bool ok, E e) noexcept : hasValue_{ok}, error_{std::move(e)} {}
    bool hasValue_;
    E    error_;
};

} // namespace steiger
