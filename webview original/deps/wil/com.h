#pragma once

#include <memory>
#include <objbase.h>
#include <wrl/client.h>

namespace wil {

template <typename T>
using com_ptr = Microsoft::WRL::ComPtr<T>;

class unique_cotaskmem_string {
public:
  unique_cotaskmem_string() = default;

  unique_cotaskmem_string(const unique_cotaskmem_string&) = delete;
  unique_cotaskmem_string& operator=(const unique_cotaskmem_string&) = delete;

  unique_cotaskmem_string(unique_cotaskmem_string&& other) noexcept
    : value_(other.release()) {}

  unique_cotaskmem_string& operator=(unique_cotaskmem_string&& other) noexcept {
    if (this != std::addressof(other)) {
      reset(other.release());
    }

    return *this;
  }

  ~unique_cotaskmem_string() {
    reset();
  }

  wchar_t* get() const noexcept {
    return value_;
  }

  wchar_t* release() noexcept {
    wchar_t* released = value_;
    value_ = nullptr;
    return released;
  }

  void reset(wchar_t* next = nullptr) noexcept {
    if (value_ != nullptr) {
      CoTaskMemFree(value_);
    }

    value_ = next;
  }

  wchar_t** put() noexcept {
    reset();
    return &value_;
  }

  wchar_t** operator&() noexcept {
    return put();
  }

  explicit operator bool() const noexcept {
    return value_ != nullptr;
  }

private:
  wchar_t* value_ = nullptr;
};

} // namespace wil
