#include "YandexAuth.h"

#include "BackendText.h"
#include "BrowserCookies.h"
#include "WinHttpClient.h"

#include <nlohmann/json.hpp>

#include <bcrypt.h>

#include <array>
#include <cctype>
#include <cwctype>
#include <stdexcept>
#include <system_error>

#pragma comment(lib, "bcrypt.lib")

namespace {

// Same OAuth app and redirect as the VOT extension (src/modules/auth/consts.ts).
constexpr const wchar_t* kClientId = L"1666fbe22f3749c581002a4f97b2592d";
constexpr const char* kClientIdUtf8 = "1666fbe22f3749c581002a4f97b2592d";
constexpr const wchar_t* kAuthorizeUrl = L"https://oauth.yandex.ru/authorize";
constexpr const wchar_t* kTokenUrl = L"https://oauth.yandex.ru/token";
constexpr const char* kRedirectUri = "https://oauth.yandex.ru/verification_code";

std::string Base64Url(const unsigned char* data, size_t size) {
    static constexpr char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string out;
    for (size_t i = 0; i < size; i += 3) {
        const unsigned value = (data[i] << 16) |
            (i + 1 < size ? data[i + 1] << 8 : 0) |
            (i + 2 < size ? data[i + 2] : 0);
        out.push_back(alphabet[(value >> 18) & 63]);
        out.push_back(alphabet[(value >> 12) & 63]);
        if (i + 1 < size) { out.push_back(alphabet[(value >> 6) & 63]); }
        if (i + 2 < size) { out.push_back(alphabet[value & 63]); }
    }
    return out;
}

std::string UrlEncode(const std::string& value) {
    static constexpr char hex[] = "0123456789ABCDEF";
    std::string out;
    for (const unsigned char ch : value) {
        if (std::isalnum(ch) || ch == '-' || ch == '_' || ch == '.' || ch == '~') {
            out.push_back(static_cast<char>(ch));
        } else {
            out.push_back('%');
            out.push_back(hex[ch >> 4]);
            out.push_back(hex[ch & 15]);
        }
    }
    return out;
}

} // namespace

std::string YandexCodeChallenge(const std::string& codeVerifier) {
    std::array<unsigned char, 32> digest = {};
    if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0,
            reinterpret_cast<PUCHAR>(const_cast<char*>(codeVerifier.data())),
            static_cast<ULONG>(codeVerifier.size()), digest.data(), static_cast<ULONG>(digest.size())) != 0) {
        throw std::runtime_error("dialog.yandex_login_failed");
    }
    return Base64Url(digest.data(), digest.size());
}

std::wstring YandexAuthUrl(const std::string& codeChallenge) {
    return std::wstring(kAuthorizeUrl) + L"?response_type=code&client_id=" + kClientId +
        L"&redirect_uri=" + Utf8ToWide(UrlEncode(kRedirectUri)) +
        L"&force_confirm=1&code_challenge_method=S256&code_challenge=" + Utf8ToWide(codeChallenge);
}

YandexAuthLink CreateYandexAuthLink() {
    std::array<unsigned char, 32> random = {};
    if (BCryptGenRandom(nullptr, random.data(), static_cast<ULONG>(random.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
        throw std::runtime_error("dialog.yandex_login_failed");
    }
    YandexAuthLink link;
    link.codeVerifier = Base64Url(random.data(), random.size());
    link.url = YandexAuthUrl(YandexCodeChallenge(link.codeVerifier));
    return link;
}

std::wstring ExtractYandexConfirmationCode(const std::wstring& input) {
    std::wstring text = input;
    const size_t query = text.find(L"code=");
    if (query != std::wstring::npos && (query == 0 || text[query - 1] == L'?' || text[query - 1] == L'&')) {
        text = text.substr(query + 5);
        text = text.substr(0, text.find(L'&'));
    }
    std::wstring code;
    for (const wchar_t ch : text) {
        if (std::iswalnum(ch)) {
            code.push_back(ch);
        } else if (!std::iswspace(ch)) {
            return {};
        }
    }
    return code;
}

void ConnectYandexAccount(const AppPaths& paths, const std::wstring& code, const std::string& codeVerifier, HANDLE cancelEvent) {
    if (code.empty()) {
        throw std::runtime_error("dialog.yandex_code_required");
    }
    const std::string body = "grant_type=authorization_code&code=" + UrlEncode(WideToUtf8(code)) +
        "&client_id=" + kClientIdUtf8 + "&redirect_uri=" + UrlEncode(kRedirectUri) +
        "&code_verifier=" + UrlEncode(codeVerifier);
    std::string token;
    try {
        const auto reply = nlohmann::json::parse(WinHttpClient::PostForm(kTokenUrl, body, cancelEvent, 20000));
        token = reply.value("access_token", "");
    } catch (...) {
        // Yandex answers a wrong or expired code with HTTP 400, which WinHttpClient reports as an exception.
        throw std::runtime_error("dialog.yandex_login_failed");
    }
    if (token.empty()) {
        throw std::runtime_error("dialog.yandex_login_failed");
    }
    std::filesystem::create_directories(YandexTokenPath(paths).parent_path());
    SaveManagedCookies(YandexTokenPath(paths), token);
}

std::filesystem::path YandexTokenPath(const AppPaths& paths) {
    return paths.stuffDir() / L"cookies" / L"yandex.token";
}

bool HasYandexToken(const AppPaths& paths) {
    std::error_code error;
    return std::filesystem::is_regular_file(YandexTokenPath(paths), error);
}

std::wstring LoadYandexToken(const AppPaths& paths) {
    if (!HasYandexToken(paths)) {
        return {};
    }
    try {
        return Utf8ToWide(LoadManagedCookies(YandexTokenPath(paths)));
    } catch (...) {
        return {};
    }
}

void RemoveYandexToken(const AppPaths& paths) {
    std::error_code error;
    std::filesystem::remove(YandexTokenPath(paths), error);
}
