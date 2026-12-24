// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <windows.h>
#include <objbase.h>

#include <QString>

#include <memory>
#include <utility>

// What Windows hands out and wants back, given back by itself. Only for .cpp files: this header brings windows.h along.
namespace Sys::Win {
    // For the kinds of handles that share one type of C++ but have closing functions of their own.
    template <typename T, auto Close>
    class Owned {
    public:
        Owned() = default;
        explicit Owned(T handle) : m_handle(handle) {}
        Owned(Owned &&other) noexcept : m_handle(other.release()) {}
        Owned &operator=(Owned &&other) noexcept {
            reset(other.release());
            return *this;
        }
        ~Owned() { reset(); }

        [[nodiscard]] T get() const { return m_handle; }
        [[nodiscard]] T release() { return std::exchange(m_handle, T{}); }
        explicit operator bool() const { return usable(m_handle); }

        void reset(T handle = T{}) {
            const T old = std::exchange(m_handle, handle);
            if (usable(old)) Close(old);
        }

        // For functions that return the handle through a pointer.
        [[nodiscard]] T *fill() {
            reset();
            return &m_handle;
        }

    private:
        // Files say "none" with INVALID_HANDLE_VALUE, everything else with zero.
        static bool usable(T handle) { return handle != T{} && reinterpret_cast<LONG_PTR>(handle) != -1; }

        T m_handle{};
    };

    using Handle = Owned<HANDLE, ::CloseHandle>;
    using Service = Owned<SC_HANDLE, ::CloseServiceHandle>;

    struct FreeLocal {
        void operator()(void *memory) const { LocalFree(memory); }
    };

    // Memory of LocalAlloc: texts and security descriptors.
    template <typename T>
    using Local = std::unique_ptr<T, FreeLocal>;

    // What Windows says about an error code, a DWORD or an HRESULT. Empty when it has no words for it.
    inline QString wordsFor(DWORD code) {
        LPWSTR words = nullptr;
        FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, code, 0,
                       reinterpret_cast<LPWSTR>(&words), 0, nullptr);
        const Local<wchar_t> hold(words);
        return words == nullptr ? QString() : QString::fromWCharArray(words).trimmed();
    }

    struct ReleaseCom {
        template <typename T>
        void operator()(T *object) const {
            object->Release();
        }
    };

    // Not WRL's ComPtr: its headers declare a namespace called Windows, which is taken here.
    template <typename T>
    using Com = std::unique_ptr<T, ReleaseCom>;

    // COM for the current thread as long as this lives. A thread that already has it in another mode is served as well.
    class ComThread {
    public:
        ComThread() : m_mine(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) {}
        ~ComThread() {
            if (m_mine) CoUninitialize();
        }
        ComThread(const ComThread &) = delete;
        ComThread &operator=(const ComThread &) = delete;

    private:
        bool m_mine;
    };
}
