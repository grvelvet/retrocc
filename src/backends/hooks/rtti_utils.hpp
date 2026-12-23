#pragma once

#include <windows.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

namespace retrocc::backends {

inline const void* memmem_bytes(const std::uint8_t* hay, std::size_t hay_len,
                                const void* needle, std::size_t needle_len) noexcept {
    if (!hay || !needle || needle_len == 0 || hay_len < needle_len) return nullptr;
    const auto* nb = static_cast<const std::uint8_t*>(needle);
    for (std::size_t i = 0; i <= hay_len - needle_len; ++i) {
        if (hay[i] == nb[0] && std::memcmp(hay + i, nb, needle_len) == 0) {
            return hay + i;
        }
    }
    return nullptr;
}

inline bool is_readable_range(const void* ptr, std::size_t size) noexcept {
    const auto addr = reinterpret_cast<std::uintptr_t>(ptr);
    if (!ptr || addr < 0x10000 || size == 0) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(ptr, &mbi, sizeof(mbi)) == 0 || mbi.State != MEM_COMMIT) return false;
    constexpr DWORD kReadMask = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY |
                                PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    if ((mbi.Protect & kReadMask) == 0 || (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) return false;
    const auto end = reinterpret_cast<std::uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
    return addr <= end && (end - addr) >= size;
}

inline bool read_ptr_safe(std::uintptr_t base, std::size_t offset, std::uintptr_t& out) noexcept {
    if (base < 0x10000) return false;
    const auto* p = reinterpret_cast<const void*>(base + offset);
    if (!is_readable_range(p, sizeof(std::uintptr_t))) return false;
    std::memcpy(&out, p, sizeof(out));
    return true;
}

inline bool is_readable_cstr(const char* p, std::string& out, std::size_t max_chars = 96) {
    if (!p || reinterpret_cast<std::uintptr_t>(p) < 0x10000) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(p, &mbi, sizeof(mbi)) == 0 || mbi.State != MEM_COMMIT) return false;
    constexpr DWORD kReadMask = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY |
                                PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    if ((mbi.Protect & kReadMask) == 0 || (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) return false;

    const auto region_end = reinterpret_cast<const char*>(mbi.BaseAddress) + mbi.RegionSize;
    const std::size_t max_len = std::min<std::size_t>(max_chars, static_cast<std::size_t>(region_end - p));
    for (std::size_t i = 0; i < max_len; ++i) {
        const unsigned char c = static_cast<unsigned char>(p[i]);
        if (c == 0) {
            if (i == 0) return false;
            out.assign(p, i);
            return true;
        }
        if (c < 0x20 || c >= 0x7F) return false;
    }
    return false;
}

inline void* find_pattern_in_exec(const void* pat, std::size_t pat_len, HMODULE mod = nullptr) noexcept {
    if (!mod) mod = GetModuleHandleW(nullptr);
    if (!mod || !pat || pat_len == 0) return nullptr;
    const auto* base = reinterpret_cast<const std::uint8_t*>(mod);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return nullptr;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return nullptr;

    const auto* secs = IMAGE_FIRST_SECTION(nt);
    for (std::uint16_t i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        const auto& s = secs[i];
        if ((s.Characteristics & IMAGE_SCN_MEM_EXECUTE) == 0) continue;
        if (const auto* hit = memmem_bytes(base + s.VirtualAddress, s.Misc.VirtualSize, pat, pat_len)) {
            return const_cast<void*>(hit);
        }
    }
    return nullptr;
}

#ifdef _WIN64
// Locate an MSVC x64 class vtable by its mangled TypeDescriptor name (e.g. ".?AVMyClass@@").
inline void** find_rtti_vtable_x64(std::string_view mangled_name, HMODULE mod = nullptr) noexcept {
    if (!mod) mod = GetModuleHandleW(nullptr);
    if (!mod) return nullptr;
    const auto* base = reinterpret_cast<const std::uint8_t*>(mod);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return nullptr;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return nullptr;

    const auto* secs = IMAGE_FIRST_SECTION(nt);
    const std::uint16_t num_secs = nt->FileHeader.NumberOfSections;

    auto is_ro_data = [](const IMAGE_SECTION_HEADER& s) noexcept {
        return (s.Characteristics & IMAGE_SCN_MEM_READ) != 0 &&
               (s.Characteristics & IMAGE_SCN_MEM_EXECUTE) == 0;
    };

    std::uint32_t td_rva = 0;
    for (std::uint16_t i = 0; i < num_secs && td_rva == 0; ++i) {
        if (!is_ro_data(secs[i])) continue;
        if (const auto* hit = static_cast<const std::uint8_t*>(
                memmem_bytes(base + secs[i].VirtualAddress, secs[i].Misc.VirtualSize,
                             mangled_name.data(), mangled_name.size() + 1))) {
            const auto off = static_cast<std::size_t>(hit - base);
            if (off >= 0x10) td_rva = static_cast<std::uint32_t>(off - 0x10);
        }
    }
    if (td_rva == 0) return nullptr;

    for (std::uint16_t i = 0; i < num_secs; ++i) {
        if (!is_ro_data(secs[i])) continue;
        const std::uint8_t* start = base + secs[i].VirtualAddress;
        const std::size_t size = secs[i].Misc.VirtualSize;
        for (std::size_t off = 0; off + 0x18 <= size; off += 4) {
            std::uint32_t sig = 0, ref = 0;
            std::memcpy(&sig, start + off, 4);
            std::memcpy(&ref, start + off + 0x0C, 4);
            if (sig != 1 || ref != td_rva) continue;

            const std::uint64_t col_va = reinterpret_cast<std::uintptr_t>(start + off);
            for (std::uint16_t j = 0; j < num_secs; ++j) {
                if (!is_ro_data(secs[j])) continue;
                if (const auto* vt_col = static_cast<const std::uint8_t*>(
                        memmem_bytes(base + secs[j].VirtualAddress, secs[j].Misc.VirtualSize,
                                     &col_va, sizeof(col_va)))) {
                    return reinterpret_cast<void**>(const_cast<std::uint8_t*>(vt_col + sizeof(col_va)));
                }
            }
        }
    }
    return nullptr;
}
#endif

} // namespace retrocc::backends
