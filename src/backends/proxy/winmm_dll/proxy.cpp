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

#define FORWARD(ret, name, params, args)            \
    extern "C" ret WINAPI Proxy_##name params {     \
        using Fn = ret(WINAPI*) params;             \
        static const Fn fn = real<Fn>(#name);       \
        if (!fn) return ret{};                      \
        return fn args;                             \
    }

} // namespace

FORWARD(MMRESULT, timeBeginPeriod, (UINT p), (p))
FORWARD(MMRESULT, timeEndPeriod, (UINT p), (p))
FORWARD(MMRESULT, timeGetDevCaps, (LPTIMECAPS ptc, UINT cbtc), (ptc, cbtc))
FORWARD(MMRESULT, timeGetSystemTime, (LPMMTIME pmmt, UINT cbmmt), (pmmt, cbmmt))
FORWARD(DWORD, timeGetTime, (), ())
FORWARD(MMRESULT, timeKillEvent, (UINT id), (id))
FORWARD(MMRESULT, timeSetEvent, (UINT d, UINT r, LPTIMECALLBACK cb, DWORD_PTR u, UINT f), (d, r, cb, u, f))
FORWARD(MMRESULT, joyGetDevCapsA, (UINT_PTR id, LPJOYCAPSA pjc, UINT cbjc), (id, pjc, cbjc))
FORWARD(MMRESULT, joyGetDevCapsW, (UINT_PTR id, LPJOYCAPSW pjc, UINT cbjc), (id, pjc, cbjc))
FORWARD(UINT, joyGetNumDevs, (), ())
FORWARD(MMRESULT, joyGetPos, (UINT id, LPJOYINFO pji), (id, pji))
FORWARD(MMRESULT, joyGetPosEx, (UINT id, LPJOYINFOEX pji), (id, pji))
FORWARD(BOOL, PlaySoundA, (LPCSTR s, HMODULE m, DWORD f), (s, m, f))
FORWARD(BOOL, PlaySoundW, (LPCWSTR s, HMODULE m, DWORD f), (s, m, f))
FORWARD(UINT, waveOutGetNumDevs, (), ())
FORWARD(MMRESULT, waveOutOpen, (LPHWAVEOUT ph, UINT id, LPCWAVEFORMATEX pwfx, DWORD_PTR cb, DWORD_PTR inst, DWORD f), (ph, id, pwfx, cb, inst, f))
FORWARD(MMRESULT, waveOutClose, (HWAVEOUT h), (h))
FORWARD(MMRESULT, waveOutPrepareHeader, (HWAVEOUT h, LPWAVEHDR p, UINT cb), (h, p, cb))
FORWARD(MMRESULT, waveOutUnprepareHeader, (HWAVEOUT h, LPWAVEHDR p, UINT cb), (h, p, cb))
FORWARD(MMRESULT, waveOutWrite, (HWAVEOUT h, LPWAVEHDR p, UINT cb), (h, p, cb))
FORWARD(MMRESULT, waveOutReset, (HWAVEOUT h), (h))
FORWARD(MMRESULT, waveOutSetVolume, (HWAVEOUT h, DWORD v), (h, v))
FORWARD(MMRESULT, waveOutGetVolume, (HWAVEOUT h, LPDWORD pv), (h, pv))
FORWARD(MCIERROR, mciSendCommandA, (MCIDEVICEID id, UINT msg, DWORD_PTR p1, DWORD_PTR p2), (id, msg, p1, p2))
FORWARD(HMMIO, mmioOpenA, (LPSTR file, LPMMIOINFO info, DWORD flags), (file, info, flags))
FORWARD(MMRESULT, mmioClose, (HMMIO h, UINT flags), (h, flags))
FORWARD(LONG, mmioRead, (HMMIO h, HPSTR buf, LONG len), (h, buf, len))
FORWARD(LONG, mmioSeek, (HMMIO h, LONG off, int origin), (h, off, origin))
FORWARD(MMRESULT, mmioGetInfo, (HMMIO h, LPMMIOINFO info, UINT flags), (h, info, flags))
FORWARD(MMRESULT, mmioDescend, (HMMIO h, LPMMCKINFO ck, const MMCKINFO* parent, UINT flags), (h, ck, parent, flags))
FORWARD(MMRESULT, mmioAscend, (HMMIO h, LPMMCKINFO ck, UINT flags), (h, ck, flags))
FORWARD(MMRESULT, mmioCreateChunk, (HMMIO h, LPMMCKINFO ck, UINT flags), (h, ck, flags))
FORWARD(LONG, mmioWrite, (HMMIO h, LPCSTR buf, LONG len), (h, buf, len))
FORWARD(HMMIO, mmioOpenW, (LPWSTR file, LPMMIOINFO info, DWORD flags), (file, info, flags))
FORWARD(UINT, waveInGetNumDevs, (), ())
FORWARD(MMRESULT, waveInMessage, (HWAVEIN h, UINT msg, DWORD_PTR p1, DWORD_PTR p2), (h, msg, p1, p2))
FORWARD(MMRESULT, waveInGetDevCapsA, (UINT_PTR id, LPWAVEINCAPSA p, UINT cb), (id, p, cb))
FORWARD(MMRESULT, waveInGetDevCapsW, (UINT_PTR id, LPWAVEINCAPSW p, UINT cb), (id, p, cb))
FORWARD(MMRESULT, waveInOpen, (LPHWAVEIN ph, UINT id, LPCWAVEFORMATEX pwfx, DWORD_PTR cb, DWORD_PTR inst, DWORD f), (ph, id, pwfx, cb, inst, f))
FORWARD(MMRESULT, waveInClose, (HWAVEIN h), (h))
FORWARD(MMRESULT, waveInPrepareHeader, (HWAVEIN h, LPWAVEHDR p, UINT cb), (h, p, cb))
FORWARD(MMRESULT, waveInUnprepareHeader, (HWAVEIN h, LPWAVEHDR p, UINT cb), (h, p, cb))
FORWARD(MMRESULT, waveInAddBuffer, (HWAVEIN h, LPWAVEHDR p, UINT cb), (h, p, cb))
FORWARD(MMRESULT, waveInStart, (HWAVEIN h), (h))
FORWARD(MMRESULT, waveInStop, (HWAVEIN h), (h))
FORWARD(MMRESULT, waveInReset, (HWAVEIN h), (h))
FORWARD(MMRESULT, waveOutMessage, (HWAVEOUT h, UINT msg, DWORD_PTR p1, DWORD_PTR p2), (h, msg, p1, p2))
FORWARD(MMRESULT, waveOutGetDevCapsA, (UINT_PTR id, LPWAVEOUTCAPSA p, UINT cb), (id, p, cb))
FORWARD(MMRESULT, waveOutGetDevCapsW, (UINT_PTR id, LPWAVEOUTCAPSW p, UINT cb), (id, p, cb))
FORWARD(MMRESULT, waveOutPause, (HWAVEOUT h), (h))
FORWARD(MMRESULT, waveOutRestart, (HWAVEOUT h), (h))
FORWARD(MMRESULT, waveOutGetPosition, (HWAVEOUT h, LPMMTIME pmmt, UINT cbmmt), (h, pmmt, cbmmt))
FORWARD(MCIERROR, mciSendCommandW, (MCIDEVICEID id, UINT msg, DWORD_PTR p1, DWORD_PTR p2), (id, msg, p1, p2))
FORWARD(MCIERROR, mciSendStringA, (LPCSTR cmd, LPSTR ret, UINT cch, HWND cb), (cmd, ret, cch, cb))
FORWARD(MCIERROR, mciSendStringW, (LPCWSTR cmd, LPWSTR ret, UINT cch, HWND cb), (cmd, ret, cch, cb))
FORWARD(BOOL, mciGetErrorStringA, (MCIERROR err, LPSTR buf, UINT cch), (err, buf, cch))
FORWARD(BOOL, mciGetErrorStringW, (MCIERROR err, LPWSTR buf, UINT cch), (err, buf, cch))
FORWARD(HDRVR, OpenDriver, (LPCWSTR name, LPCWSTR sec, LPARAM lp), (name, sec, lp))
FORWARD(LRESULT, CloseDriver, (HDRVR h, LPARAM p1, LPARAM p2), (h, p1, p2))
FORWARD(HMODULE, GetDriverModuleHandle, (HDRVR h), (h))
FORWARD(UINT, mixerGetNumDevs, (), ())
FORWARD(MMRESULT, mixerGetDevCapsA, (UINT_PTR id, LPMIXERCAPSA p, UINT cb), (id, p, cb))
FORWARD(MMRESULT, mixerGetDevCapsW, (UINT_PTR id, LPMIXERCAPSW p, UINT cb), (id, p, cb))
FORWARD(MMRESULT, mixerOpen, (LPHMIXER ph, UINT id, DWORD_PTR cb, DWORD_PTR inst, DWORD f), (ph, id, cb, inst, f))
FORWARD(MMRESULT, mixerClose, (HMIXER h), (h))
FORWARD(MMRESULT, mixerGetLineInfoA, (HMIXEROBJ h, LPMIXERLINEA p, DWORD f), (h, p, f))
FORWARD(MMRESULT, mixerGetLineInfoW, (HMIXEROBJ h, LPMIXERLINEW p, DWORD f), (h, p, f))
FORWARD(MMRESULT, mixerGetLineControlsA, (HMIXEROBJ h, LPMIXERLINECONTROLSA p, DWORD f), (h, p, f))
FORWARD(MMRESULT, mixerGetLineControlsW, (HMIXEROBJ h, LPMIXERLINECONTROLSW p, DWORD f), (h, p, f))
FORWARD(MMRESULT, mixerGetControlDetailsA, (HMIXEROBJ h, LPMIXERCONTROLDETAILS p, DWORD f), (h, p, f))
FORWARD(MMRESULT, mixerGetControlDetailsW, (HMIXEROBJ h, LPMIXERCONTROLDETAILS p, DWORD f), (h, p, f))
FORWARD(MMRESULT, mixerSetControlDetails, (HMIXEROBJ h, LPMIXERCONTROLDETAILS p, DWORD f), (h, p, f))
