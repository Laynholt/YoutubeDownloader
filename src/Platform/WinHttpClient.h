#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>

#include <filesystem>
#include <functional>
#include <string>

using HttpProgressCallback = std::function<void(std::uint64_t downloaded, std::uint64_t total)>;

class WinHttpClient {
public:
    static std::string GetString(const std::wstring& url, HANDLE cancelEvent = nullptr, int timeoutMs = 30000);
    // POSTs an application/x-www-form-urlencoded body; redirects are not followed.
    static std::string PostForm(const std::wstring& url, const std::string& formBody, HANDLE cancelEvent = nullptr, int timeoutMs = 30000);
    static void DownloadFile(
        const std::wstring& url,
        const std::filesystem::path& target,
        const HttpProgressCallback& onProgress = {},
        HANDLE cancelEvent = nullptr,
        int timeoutMs = 30000
    );
};
