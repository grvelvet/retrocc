# Zero-C++ game profile template (copy games/_template/ -> games/<my_game>/).
#
# retrocc_add_game_dll(<target_name>
#     PROXY   <version|winmm|dinput8>
#             # System DLL to impersonate (check with: python tools/dict_tool.py probe <game.exe>).
#     HOOKS   <openal|dsound|miles|xaudio2|waveout|media ...>
#             # Optional space-separated audio/media sensors to compile into the DLL.
#             # Runtime subset can be narrowed via [Profile] hooks = ... in profile.ini.
#     SOURCES <game_profile.cpp ...>
#             # Optional: omit SOURCES for Zero-C++ (auto-links src/backends/proxy/generic_profile.cpp).
#             # Add SOURCES only if you need custom memory hooks, FallbackResolver, or C++ OverlayHooks.
# )
retrocc_add_game_dll(retrocc_template
    PROXY   version
    HOOKS   openal media
)
