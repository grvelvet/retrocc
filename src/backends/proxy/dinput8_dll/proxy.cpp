// Forwarding of dinput8.dll exports to the real System32 copy.
#include "../proxy_common.hpp"
#include <unknwn.h>

namespace {

HMODULE real_dinput8() {
    static HMODULE mod = retrocc::backends::proxy::load_system_dll(L"dinput8.dll");
    return mod;
}

template <typename Fn>
Fn real(const char* name) {
    return retrocc::backends::proxy::resolve_export<Fn>(real_dinput8(), name);
}

#define FORWARD(name, params, args, fallback)           \
    extern "C" HRESULT WINAPI Proxy_##name params {     \
        using Fn = HRESULT(WINAPI*) params;             \
        static const Fn fn = real<Fn>(#name);           \
        return fn ? fn args : (fallback);               \
    }

} // namespace

FORWARD(DirectInput8Create, (HINSTANCE inst, DWORD ver, REFIID riid, LPVOID* out, LPUNKNOWN outer), (inst, ver, riid, out, outer), E_FAIL)
FORWARD(DllCanUnloadNow, (), (), S_FALSE)
FORWARD(DllGetClassObject, (REFCLSID clsid, REFIID riid, LPVOID* out), (clsid, riid, out), CLASS_E_CLASSNOTAVAILABLE)
FORWARD(DllRegisterServer, (), (), E_FAIL)
FORWARD(DllUnregisterServer, (), (), E_FAIL)
