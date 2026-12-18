// Forwarding of all version.dll exports to the real System32 copy.
#include "../proxy_common.hpp"

namespace {

HMODULE real_version() {
    static HMODULE mod = retrocc::backends::proxy::load_system_dll(L"version.dll");
    return mod;
}

template <typename Fn>
Fn real(const char* name) {
    return retrocc::backends::proxy::resolve_export<Fn>(real_version(), name);
}

#define FORWARD(ret, name, params, args)                                   \
    extern "C" ret WINAPI Proxy_##name params {                             \
        using Fn = ret(WINAPI*) params;                                     \
        static const Fn target_fn = real<Fn>(#name);                        \
        if (!target_fn) return ret{};                                       \
        return target_fn args;                                              \
    }

} // namespace

FORWARD(BOOL, GetFileVersionInfoA, (LPCSTR f, DWORD h, DWORD l, LPVOID d), (f, h, l, d))
FORWARD(BOOL, GetFileVersionInfoW, (LPCWSTR f, DWORD h, DWORD l, LPVOID d), (f, h, l, d))
FORWARD(BOOL, GetFileVersionInfoByHandle, (DWORD fl, HANDLE h, LPVOID* d, LPDWORD l), (fl, h, d, l))
FORWARD(BOOL, GetFileVersionInfoExA, (DWORD fl, LPCSTR f, DWORD h, DWORD l, LPVOID d), (fl, f, h, l, d))
FORWARD(BOOL, GetFileVersionInfoExW, (DWORD fl, LPCWSTR f, DWORD h, DWORD l, LPVOID d), (fl, f, h, l, d))
FORWARD(DWORD, GetFileVersionInfoSizeA, (LPCSTR f, LPDWORD h), (f, h))
FORWARD(DWORD, GetFileVersionInfoSizeW, (LPCWSTR f, LPDWORD h), (f, h))
FORWARD(DWORD, GetFileVersionInfoSizeExA, (DWORD fl, LPCSTR f, LPDWORD h), (fl, f, h))
FORWARD(DWORD, GetFileVersionInfoSizeExW, (DWORD fl, LPCWSTR f, LPDWORD h), (fl, f, h))
FORWARD(DWORD, VerFindFileA,
        (DWORD fl, LPCSTR fn, LPCSTR wd, LPCSTR ad, LPSTR cd, PUINT cl, LPSTR dd, PUINT dl),
        (fl, fn, wd, ad, cd, cl, dd, dl))
FORWARD(DWORD, VerFindFileW,
        (DWORD fl, LPCWSTR fn, LPCWSTR wd, LPCWSTR ad, LPWSTR cd, PUINT cl, LPWSTR dd, PUINT dl),
        (fl, fn, wd, ad, cd, cl, dd, dl))
FORWARD(DWORD, VerInstallFileA,
        (DWORD fl, LPCSTR sf, LPCSTR df, LPCSTR sd, LPCSTR dd, LPCSTR cd, LPSTR tf, PUINT tl),
        (fl, sf, df, sd, dd, cd, tf, tl))
FORWARD(DWORD, VerInstallFileW,
        (DWORD fl, LPCWSTR sf, LPCWSTR df, LPCWSTR sd, LPCWSTR dd, LPCWSTR cd, LPWSTR tf, PUINT tl),
        (fl, sf, df, sd, dd, cd, tf, tl))
FORWARD(DWORD, VerLanguageNameA, (DWORD lang, LPSTR buf, DWORD n), (lang, buf, n))
FORWARD(DWORD, VerLanguageNameW, (DWORD lang, LPWSTR buf, DWORD n), (lang, buf, n))
FORWARD(BOOL, VerQueryValueA, (LPCVOID b, LPCSTR s, LPVOID* p, PUINT l), (b, s, p, l))
FORWARD(BOOL, VerQueryValueW, (LPCVOID b, LPCWSTR s, LPVOID* p, PUINT l), (b, s, p, l))
