#pragma once

#include <memory>

namespace islwe {

// A value with a place of its own in memory, so that the object that holds it stays small: a World has to fit on a
// stack, and there many times in a long function. It is copied with its holder. After a move only a new value may come.
template <class T> class Apart {
public:
    Apart() : value_(std::make_unique<T>()) {}
    Apart(const Apart& other) : value_(std::make_unique<T>(*other)) {}
    Apart(Apart&& other) noexcept = default;
    Apart& operator=(const Apart& other) {
        if (this != &other) value_ = std::make_unique<T>(*other);
        return *this;
    }
    Apart& operator=(Apart&& other) noexcept = default;
    ~Apart() = default;

    [[nodiscard]] T& operator*() noexcept { return *value_; }
    [[nodiscard]] const T& operator*() const noexcept { return *value_; }
    [[nodiscard]] T* operator->() noexcept { return value_.get(); }
    [[nodiscard]] const T* operator->() const noexcept { return value_.get(); }

private:
    std::unique_ptr<T> value_;
};

} // namespace islwe
