#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>

#include "AppPaths.h"

#include <filesystem>
#include <string>

// Yandex sign-in for VOT lively voices. It uses the OAuth app of the VOT browser extension,
// the only client the Yandex translation API accepts tokens from for lively voices.
struct YandexAuthLink {
    std::wstring url;
    std::string codeVerifier;
};

YandexAuthLink CreateYandexAuthLink();
std::wstring YandexAuthUrl(const std::string& codeChallenge);
std::string YandexCodeChallenge(const std::string& codeVerifier);
// Accepts the confirmation code itself or the whole verification page address.
std::wstring ExtractYandexConfirmationCode(const std::wstring& input);
// Exchanges the confirmation code for an OAuth token and saves it encrypted. Throws on failure.
void ConnectYandexAccount(const AppPaths& paths, const std::wstring& code, const std::string& codeVerifier, HANDLE cancelEvent);

std::filesystem::path YandexTokenPath(const AppPaths& paths);
bool HasYandexToken(const AppPaths& paths);
// Returns an empty string when there is no saved token or it cannot be decrypted.
std::wstring LoadYandexToken(const AppPaths& paths);
void RemoveYandexToken(const AppPaths& paths);
