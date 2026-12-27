// Forwarding of common winmm.dll exports to the real System32 copy.
#include "../proxy_common.hpp"
#include <mmsystem.h>

namespace {

HMODULE real_winmm() {
    static HMODULE mod = retrocc::backends::proxy::load_system_dll(L"winmm.dll");
    return mod;
}

template <typename Fn>
Fn real(const char* name) {
    return retrocc::backends::proxy::resolve_export<Fn>(real_winmm(), name);
}

#define FORWARD_FALLBACK(ret, name, params, args, fallback) \
    extern "C" ret WINAPI Proxy_##name params {             \
        using Fn = ret(WINAPI*) params;                     \
        static const Fn fn = real<Fn>(#name);               \
        if (!fn) return (fallback);                         \
        return fn args;                                     \
    }

#define FORWARD(ret, name, params, args) FORWARD_FALLBACK(ret, name, params, args, ret{})
#define FORWARD_MM(name, params, args) FORWARD_FALLBACK(MMRESULT, name, params, args, MMSYSERR_ERROR)

} // namespace

FORWARD_MM(timeBeginPeriod, (UINT p), (p))
FORWARD_MM(timeEndPeriod, (UINT p), (p))
FORWARD_MM(timeGetDevCaps, (LPTIMECAPS ptc, UINT cbtc), (ptc, cbtc))
FORWARD_MM(timeGetSystemTime, (LPMMTIME pmmt, UINT cbmmt), (pmmt, cbmmt))
FORWARD(DWORD, timeGetTime, (), ())
FORWARD_MM(timeKillEvent, (UINT id), (id))
FORWARD_MM(timeSetEvent, (UINT d, UINT r, LPTIMECALLBACK cb, DWORD_PTR u, UINT f), (d, r, cb, u, f))
FORWARD_MM(joyGetDevCapsA, (UINT_PTR id, LPJOYCAPSA pjc, UINT cbjc), (id, pjc, cbjc))
FORWARD_MM(joyGetDevCapsW, (UINT_PTR id, LPJOYCAPSW pjc, UINT cbjc), (id, pjc, cbjc))
FORWARD(UINT, joyGetNumDevs, (), ())
FORWARD_MM(joyGetPos, (UINT id, LPJOYINFO pji), (id, pji))
FORWARD_MM(joyGetPosEx, (UINT id, LPJOYINFOEX pji), (id, pji))
FORWARD(BOOL, PlaySoundA, (LPCSTR s, HMODULE m, DWORD f), (s, m, f))
FORWARD(BOOL, PlaySoundW, (LPCWSTR s, HMODULE m, DWORD f), (s, m, f))
FORWARD(UINT, waveOutGetNumDevs, (), ())
FORWARD_MM(waveOutOpen, (LPHWAVEOUT ph, UINT id, LPCWAVEFORMATEX pwfx, DWORD_PTR cb, DWORD_PTR inst, DWORD f), (ph, id, pwfx, cb, inst, f))
FORWARD_MM(waveOutClose, (HWAVEOUT h), (h))
FORWARD_MM(waveOutPrepareHeader, (HWAVEOUT h, LPWAVEHDR p, UINT cb), (h, p, cb))
FORWARD_MM(waveOutUnprepareHeader, (HWAVEOUT h, LPWAVEHDR p, UINT cb), (h, p, cb))
FORWARD_MM(waveOutWrite, (HWAVEOUT h, LPWAVEHDR p, UINT cb), (h, p, cb))
FORWARD_MM(waveOutReset, (HWAVEOUT h), (h))
FORWARD_MM(waveOutSetVolume, (HWAVEOUT h, DWORD v), (h, v))
FORWARD_MM(waveOutGetVolume, (HWAVEOUT h, LPDWORD pv), (h, pv))
FORWARD(MCIERROR, mciSendCommandA, (MCIDEVICEID id, UINT msg, DWORD_PTR p1, DWORD_PTR p2), (id, msg, p1, p2))
FORWARD(HMMIO, mmioOpenA, (LPSTR file, LPMMIOINFO info, DWORD flags), (file, info, flags))
FORWARD_MM(mmioClose, (HMMIO h, UINT flags), (h, flags))
FORWARD(LONG, mmioRead, (HMMIO h, HPSTR buf, LONG len), (h, buf, len))
FORWARD(LONG, mmioSeek, (HMMIO h, LONG off, int origin), (h, off, origin))
FORWARD_MM(mmioGetInfo, (HMMIO h, LPMMIOINFO info, UINT flags), (h, info, flags))
FORWARD_MM(mmioDescend, (HMMIO h, LPMMCKINFO ck, const MMCKINFO* parent, UINT flags), (h, ck, parent, flags))
FORWARD_MM(mmioAscend, (HMMIO h, LPMMCKINFO ck, UINT flags), (h, ck, flags))
FORWARD_MM(mmioCreateChunk, (HMMIO h, LPMMCKINFO ck, UINT flags), (h, ck, flags))
FORWARD(LONG, mmioWrite, (HMMIO h, LPCSTR buf, LONG len), (h, buf, len))
FORWARD(HMMIO, mmioOpenW, (LPWSTR file, LPMMIOINFO info, DWORD flags), (file, info, flags))
FORWARD(UINT, waveInGetNumDevs, (), ())
FORWARD_MM(waveInMessage, (HWAVEIN h, UINT msg, DWORD_PTR p1, DWORD_PTR p2), (h, msg, p1, p2))
FORWARD_MM(waveInGetDevCapsA, (UINT_PTR id, LPWAVEINCAPSA p, UINT cb), (id, p, cb))
FORWARD_MM(waveInGetDevCapsW, (UINT_PTR id, LPWAVEINCAPSW p, UINT cb), (id, p, cb))
FORWARD_MM(waveInOpen, (LPHWAVEIN ph, UINT id, LPCWAVEFORMATEX pwfx, DWORD_PTR cb, DWORD_PTR inst, DWORD f), (ph, id, pwfx, cb, inst, f))
FORWARD_MM(waveInClose, (HWAVEIN h), (h))
FORWARD_MM(waveInPrepareHeader, (HWAVEIN h, LPWAVEHDR p, UINT cb), (h, p, cb))
FORWARD_MM(waveInUnprepareHeader, (HWAVEIN h, LPWAVEHDR p, UINT cb), (h, p, cb))
FORWARD_MM(waveInAddBuffer, (HWAVEIN h, LPWAVEHDR p, UINT cb), (h, p, cb))
FORWARD_MM(waveInStart, (HWAVEIN h), (h))
FORWARD_MM(waveInStop, (HWAVEIN h), (h))
FORWARD_MM(waveInReset, (HWAVEIN h), (h))
FORWARD_MM(waveOutMessage, (HWAVEOUT h, UINT msg, DWORD_PTR p1, DWORD_PTR p2), (h, msg, p1, p2))
FORWARD_MM(waveOutGetDevCapsA, (UINT_PTR id, LPWAVEOUTCAPSA p, UINT cb), (id, p, cb))
FORWARD_MM(waveOutGetDevCapsW, (UINT_PTR id, LPWAVEOUTCAPSW p, UINT cb), (id, p, cb))
FORWARD_MM(waveOutPause, (HWAVEOUT h), (h))
FORWARD_MM(waveOutRestart, (HWAVEOUT h), (h))
FORWARD_MM(waveOutGetPosition, (HWAVEOUT h, LPMMTIME pmmt, UINT cbmmt), (h, pmmt, cbmmt))
FORWARD(MCIERROR, mciSendCommandW, (MCIDEVICEID id, UINT msg, DWORD_PTR p1, DWORD_PTR p2), (id, msg, p1, p2))
FORWARD(MCIERROR, mciSendStringA, (LPCSTR cmd, LPSTR ret, UINT cch, HWND cb), (cmd, ret, cch, cb))
FORWARD(MCIERROR, mciSendStringW, (LPCWSTR cmd, LPWSTR ret, UINT cch, HWND cb), (cmd, ret, cch, cb))
FORWARD(BOOL, mciGetErrorStringA, (MCIERROR err, LPSTR buf, UINT cch), (err, buf, cch))
FORWARD(BOOL, mciGetErrorStringW, (MCIERROR err, LPWSTR buf, UINT cch), (err, buf, cch))
FORWARD(HDRVR, OpenDriver, (LPCWSTR name, LPCWSTR sec, LPARAM lp), (name, sec, lp))
FORWARD(LRESULT, CloseDriver, (HDRVR h, LPARAM p1, LPARAM p2), (h, p1, p2))
FORWARD(HMODULE, GetDriverModuleHandle, (HDRVR h), (h))
FORWARD(UINT, mixerGetNumDevs, (), ())
FORWARD_MM(mixerGetDevCapsA, (UINT_PTR id, LPMIXERCAPSA p, UINT cb), (id, p, cb))
FORWARD_MM(mixerGetDevCapsW, (UINT_PTR id, LPMIXERCAPSW p, UINT cb), (id, p, cb))
FORWARD_MM(mixerOpen, (LPHMIXER ph, UINT id, DWORD_PTR cb, DWORD_PTR inst, DWORD f), (ph, id, cb, inst, f))
FORWARD_MM(mixerClose, (HMIXER h), (h))
FORWARD_MM(mixerGetLineInfoA, (HMIXEROBJ h, LPMIXERLINEA p, DWORD f), (h, p, f))
FORWARD_MM(mixerGetLineInfoW, (HMIXEROBJ h, LPMIXERLINEW p, DWORD f), (h, p, f))
FORWARD_MM(mixerGetLineControlsA, (HMIXEROBJ h, LPMIXERLINECONTROLSA p, DWORD f), (h, p, f))
FORWARD_MM(mixerGetLineControlsW, (HMIXEROBJ h, LPMIXERLINECONTROLSW p, DWORD f), (h, p, f))
FORWARD_MM(mixerGetControlDetailsA, (HMIXEROBJ h, LPMIXERCONTROLDETAILS p, DWORD f), (h, p, f))
FORWARD_MM(mixerGetControlDetailsW, (HMIXEROBJ h, LPMIXERCONTROLDETAILS p, DWORD f), (h, p, f))
FORWARD_MM(mixerSetControlDetails, (HMIXEROBJ h, LPMIXERCONTROLDETAILS p, DWORD f), (h, p, f))
