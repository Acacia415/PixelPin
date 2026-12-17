#pragma once

#include <cstdio>
#include <stdexcept>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

namespace swooframe::core::recorder {

using Microsoft::WRL::ComPtr;

inline void requireHr(HRESULT result, const char* message) {
    if (FAILED(result)) {
        char code[16]{};
        std::snprintf(code, sizeof(code), " (0x%08lx)", static_cast<unsigned long>(result));
        throw std::runtime_error(std::string(message) + code);
    }
}

class ComApartment {
public:
    ComApartment() { requireHr(CoInitializeEx(nullptr, COINIT_MULTITHREADED), "Could not initialize COM"); }
    ~ComApartment() { CoUninitialize(); }
    ComApartment(const ComApartment&) = delete;
    ComApartment& operator=(const ComApartment&) = delete;
};

class MediaFoundation {
public:
    MediaFoundation() { requireHr(MFStartup(MF_VERSION), "Could not initialize Media Foundation"); }
    ~MediaFoundation() { MFShutdown(); }
    MediaFoundation(const MediaFoundation&) = delete;
    MediaFoundation& operator=(const MediaFoundation&) = delete;
};

class MediaBufferLock {
public:
    explicit MediaBufferLock(IMFMediaBuffer& buffer) : buffer_(buffer) {
        requireHr(buffer_.Lock(&data, nullptr, &size), "Could not lock media buffer");
    }
    ~MediaBufferLock() { buffer_.Unlock(); }
    MediaBufferLock(const MediaBufferLock&) = delete;
    MediaBufferLock& operator=(const MediaBufferLock&) = delete;

    BYTE* data = nullptr;
    DWORD size = 0;

private:
    IMFMediaBuffer& buffer_;
};

}  // namespace swooframe::core::recorder
