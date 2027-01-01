#include "retrocc/subtitle_manager.hpp"

#include <algorithm>
#include <cmath>
#include <ranges>
#include <string_view>

#include "retrocc/config.hpp"
#include "retrocc/log.hpp"
#include "retrocc/util.hpp"

namespace retrocc {
namespace {

constexpr std::size_t kMaxSeparateCcLines = 4;
constexpr std::size_t kMaxVisibleBarks = 2;
constexpr std::size_t kMaxRecentAudio = 120;
constexpr float kFadeOutMs = kSubtitleFadeOutMs;
constexpr auto kCombatTextCooldown = std::chrono::milliseconds(3500);
constexpr auto kVoiceCrcCooldown = std::chrono::milliseconds(2000);
constexpr std::uint32_t kAutoPageMinDurMs = 8000;
constexpr int kAutoPageGapMs = 60;

// Resolution-independent char/line estimate synced with OverlayUI's banner_max_width and font_scale:
// max_wrap_w = H * banner_max_width, font_px ≈ H * 0.0265 * font_scale (H cancels out).
std::size_t est_chars_per_line(const Config& cfg) noexcept {
    const float scale = std::clamp(cfg.font_scale, 0.5f, 3.0f);
    const float width_ratio = std::clamp(cfg.banner_max_width, 0.35f, 2.0f);
    const float chars = (width_ratio * 0.85f) / (0.0265f * scale * 0.60f);
    return static_cast<std::size_t>(std::clamp(std::lround(chars), 20L, 110L));
}

bool is_focus_source(SubtitleLayer layer, int priority) noexcept {
    return is_dialogue_focus_layer(layer) || priority >= 7;
}

bool is_focus_target(std::string_view speaker, SubtitleLayer layer, int priority) noexcept {
    return !is_focus_source(layer, priority) && layer != SubtitleLayer::Sfx && speaker != "CC";
}

std::size_t count_utf8_chars(std::string_view sv) {
    std::size_t n = 0;
    for (unsigned char ch : sv) {
        if ((ch & 0xC0u) != 0x80u) ++n;
    }
    return n;
}

std::string_view trim_ascii_ws(std::string_view sv) {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t')) sv.remove_prefix(1);
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t')) sv.remove_suffix(1);
    return sv;
}

std::vector<std::string> split_sentences_for_paging(std::string_view text) {
    std::vector<std::string> out;
    std::size_t start = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        std::size_t end_pos = 0;
        if ((text[i] == '.' || text[i] == '!' || text[i] == '?') &&
            i + 1 < text.size() && text[i + 1] == ' ') {
            end_pos = i + 1;
        } else if (i + 3 < text.size() &&
                   static_cast<unsigned char>(text[i]) == 0xE2 &&
                   static_cast<unsigned char>(text[i + 1]) == 0x80 &&
                   static_cast<unsigned char>(text[i + 2]) == 0xA6 &&
                   text[i + 3] == ' ') {
            end_pos = i + 3;
        }
        if (end_pos == 0) continue;
        const std::string_view part = trim_ascii_ws(text.substr(start, end_pos - start));
        if (count_utf8_chars(part) >= 12) {
            out.emplace_back(part);
            start = end_pos;
            while (start < text.size() && text[start] == ' ') ++start;
            i = (start > 0) ? (start - 1) : 0;
        }
    }
    if (start < text.size()) {
        const std::string_view tail = trim_ascii_ws(text.substr(start));
        if (!tail.empty()) {
            if (!out.empty() && count_utf8_chars(tail) < 12) {
                out.back().push_back(' ');
                out.back().append(tail);
            } else {
                out.emplace_back(tail);
            }
        }
    }
    return out;
}

std::chrono::milliseconds line_cooldown_for(std::string_view speaker, int priority, SubtitleLayer layer) {
    if (speaker == "CC" || layer == SubtitleLayer::Sfx || is_bark_layer(layer)) return kCombatTextCooldown;
    if (speaker == "Announcer" || priority == 3) return std::chrono::milliseconds(10000);
    if (layer == SubtitleLayer::Ambient || priority == 4) return std::chrono::milliseconds(30000);
    if (priority < 8) return std::chrono::milliseconds(6000);
    return std::chrono::milliseconds(0);
}

std::chrono::milliseconds speaker_cooldown_for(std::string_view /*speaker*/, SubtitleLayer layer) {
    if (is_bark_layer(layer)) return std::chrono::milliseconds(2500);
    return std::chrono::milliseconds(0);
}

std::chrono::milliseconds group_cooldown_for(SubtitleLayer layer) {
    switch (layer) {
    case SubtitleLayer::Effort: return std::chrono::milliseconds(2500);
    case SubtitleLayer::BarkTactical:
    case SubtitleLayer::BarkTaunt:
    case SubtitleLayer::Sfx: return std::chrono::milliseconds(3500);
    case SubtitleLayer::Ambient: return std::chrono::milliseconds(6000);
    case SubtitleLayer::Dialogue:
    case SubtitleLayer::Radio: return std::chrono::milliseconds(2000);
    }
    return std::chrono::milliseconds(3500);
}

template <typename Key>
bool passes_cooldown(std::unordered_map<Key, std::chrono::steady_clock::time_point>& seen,
                     const Key& key,
                     std::chrono::steady_clock::time_point now,
                     std::chrono::milliseconds cooldown) {
    if (cooldown.count() <= 0) return true;
    const auto keep_for = std::max(std::chrono::milliseconds(20000), cooldown);
    std::erase_if(seen, [now, keep_for](const auto& kv) {
        return (now - kv.second) > keep_for;
    });
    if (const auto it = seen.find(key); it != seen.end()) {
        if ((now - it->second) < cooldown) return false;
        it->second = now;
    } else {
        seen.emplace(key, now);
    }
    return true;
}

std::pair<float, float> compute_anim(std::chrono::steady_clock::time_point now,
                                     std::chrono::steady_clock::time_point shown_at,
                                     std::chrono::steady_clock::time_point expires) {
    const float age_ms = std::chrono::duration<float, std::milli>(now - shown_at).count();
    const float rem_ms = std::chrono::duration<float, std::milli>(expires - now).count();
    const auto a = compute_subtitle_anim(age_ms, rem_ms);
    return {a.alpha, a.slide};
}

} // namespace

void SubtitleManager::set_fallback_resolver(FallbackResolver resolver) {
    fallback_resolver_ = std::move(resolver);
}

void SubtitleManager::on_audio(const AudioEvent& ev, const Dictionary& dict) {
    const auto now = std::chrono::steady_clock::now();
    const auto fade_dur = std::chrono::milliseconds(static_cast<int>(kFadeOutMs));

    if (ev.kind == AudioEvent::Kind::Pause) {
        if (ev.source_id != 0) {
            for (auto& e : entries_) {
                if (e.source_id == ev.source_id && !e.paused) {
                    e.paused = true;
                    e.paused_at = now;
                }
            }
            for (auto& tr : cue_tracks_) {
                if (tr.source_id == ev.source_id) {
                    tr.clock.pause(now, ev.playback_ms);
                }
            }
        }
        return;
    }
    if (ev.kind == AudioEvent::Kind::Resume) {
        if (ev.source_id != 0) {
            for (auto& e : entries_) {
                if (e.source_id == ev.source_id && e.paused) {
                    const auto delta = now - e.paused_at;
                    if (delta.count() > 0) {
                        e.shown_at += delta;
                        e.expires += delta;
                        e.speech_end += delta;
                    }
                    e.paused = false;
                }
            }
            for (auto& tr : cue_tracks_) {
                if (tr.source_id == ev.source_id) {
                    tr.clock.resume(now, ev.playback_ms);
                }
            }
        }
        return;
    }
    if (ev.kind == AudioEvent::Kind::Position) {
        if (ev.source_id != 0 && ev.playback_ms >= 0) {
            for (auto& tr : cue_tracks_) {
                if (tr.source_id == ev.source_id) {
                    tr.clock.sync_position(now, ev.playback_ms);
                }
            }
        }
        return;
    }
    if (ev.kind == AudioEvent::Kind::Stop) {
        if (config().clear_on_audio_stop && ev.source_id != 0) {
            const auto fade_end = now + fade_dur;
            Entry* target = nullptr;
            ActiveCueTrack* cue_target = nullptr;
            std::uint64_t best_seq = 0;
            for (auto& e : entries_) {
                if (e.source_id == ev.source_id && (e.paused || e.expires > fade_end) && e.play_seq >= best_seq) {
                    best_seq = e.play_seq;
                    target = &e;
                    cue_target = nullptr;
                }
            }
            for (auto& tr : cue_tracks_) {
                const auto remaining = tr.max_end - tr.clock.elapsed(now);
                if (tr.source_id == ev.source_id && (tr.clock.paused || remaining > fade_dur) && tr.play_seq >= best_seq) {
                    best_seq = tr.play_seq;
                    target = nullptr;
                    cue_target = &tr;
                }
            }
            if (target) {
                target->paused = false;
                target->expires = std::min(target->expires, fade_end);
            } else if (cue_target) {
                cue_target->clock.resume(now);
                const auto elapsed = cue_target->clock.elapsed(now);
                const auto remaining = cue_target->max_end - elapsed;
                if (config().log_unmatched_crc && remaining.count() > 600) {
                    log("cue: stop sfx={} elapsed={}ms remaining={}ms",
                        cue_target->sfx_define, elapsed.count(), remaining.count());
                }
                const auto new_end = elapsed + fade_dur;
                cue_target->max_end = std::min(cue_target->max_end, new_end);
                for (auto& c : cue_target->cues) {
                    c.end = std::min(c.end, cue_target->max_end);
                }
            }
        }
        return;
    }
    if (ev.kind != AudioEvent::Kind::Play) return;
    const float max_dist = config().max_audio_distance;
    const bool beyond_max_dist = (max_dist > 0.0f && !ev.is_relative && ev.distance >= max_dist);

    const AudioEvent* effective = &ev;
    AudioEvent resolved_storage;
    const char* match_kind = "MISS";
    auto entry = dict.find_sound(*effective, &match_kind);
    if (!entry && fallback_resolver_ && ev.resource_name.empty()) {
        if (auto rn = fallback_resolver_(ev); rn && !rn->empty()) {
            resolved_storage = ev;
            resolved_storage.resource_name = std::move(*rn);
            effective = &resolved_storage;
            entry = dict.find_sound(*effective, &match_kind);
        }
    }

    if (beyond_max_dist && (!entry || !is_focus_source(entry->layer, entry->priority))) return;

    if (entry) {
        std::string text = entry->text;
        if (config().enable_directional_cc && entry->speaker == "CC" && !effective->is_relative) {
            if (effective->pan <= -0.35f) text = "◄ " + text;
            else if (effective->pan >= 0.35f) text += " ►";
        }
        recent_audio_.push_front({effective->crc32, effective->sfx_id, effective->audio_fp, true, match_kind,
                                  effective->is_relative, effective->distance, effective->pan, entry->speaker, text,
                                  effective->resource_name});
        if (recent_audio_.size() > kMaxRecentAudio) recent_audio_.pop_back();
        if (entry->priority >= 8) {
            const std::uint32_t key = effective->crc32 ? effective->crc32 : effective->sfx_id;
            if (key != 0) {
                const auto now = std::chrono::steady_clock::now();
                if (!passes_cooldown(crc_seen_, key, now, kVoiceCrcCooldown)) return;
            }
        }
        float distance_alpha = 1.0f;
        if (config().distance_fade && max_dist > 0.0f && !effective->is_relative && !is_focus_source(entry->layer, entry->priority)) {
            const float fade_start = max_dist * 0.5f;
            if (effective->distance > fade_start) {
                const float t = std::clamp((effective->distance - fade_start) / (max_dist - fade_start), 0.0f, 1.0f);
                distance_alpha = 1.0f - (t * 0.65f);
            }
        }
        const bool is_offscreen = !effective->is_relative && entry->speaker != "CC" &&
                                  (distance_alpha < 0.99f || std::abs(effective->pan) >= 0.5f);
        auto enqueue_cue_track = [&](std::vector<SrtPlayer::Cue> cues, const char* log_tag, std::string_view file_label) {
            const auto& cfg = config();
            if (!cfg.enable_enemies && is_bark_layer(entry->layer)) return;
            if (!cfg.enable_announcer && (entry->speaker == "Announcer" || entry->priority == 3)) return;
            if (!cfg.enable_cc && (entry->speaker == "CC" || entry->layer == SubtitleLayer::Sfx)) return;

            const auto now = std::chrono::steady_clock::now();
            const auto fade_dur_local = std::chrono::milliseconds(static_cast<int>(kFadeOutMs));
            const auto fade_end = now + fade_dur_local;
            if (is_focus_target(entry->speaker, entry->layer, entry->priority)) {
                const bool has_dialogue =
                    std::ranges::any_of(entries_, [fade_end](const Entry& e) {
                        return is_focus_source(e.layer, e.priority) && (e.paused || std::min(e.expires, e.speech_end) > fade_end);
                    }) ||
                    std::ranges::any_of(cue_tracks_, [now, fade_dur_local](const ActiveCueTrack& tr) {
                        return is_focus_source(tr.layer, tr.priority) && (tr.clock.paused || (tr.max_end - tr.clock.elapsed(now)) > fade_dur_local);
                    });
                if (has_dialogue) return;
            }
            const std::string line_key = entry->speaker + '\0' + text;
            if (!passes_cooldown(line_seen_, line_key, now, line_cooldown_for(entry->speaker, entry->priority, entry->layer))) return;
            if (!passes_cooldown(speaker_seen_, entry->speaker, now, speaker_cooldown_for(entry->speaker, entry->layer))) return;
            if (!entry->cooldown_group.empty() &&
                !passes_cooldown(group_seen_, entry->cooldown_group, now, group_cooldown_for(entry->layer))) {
                return;
            }

            SrtPlayer::apply_speaker_memory(cues, entry->speaker);
            std::chrono::milliseconds max_e{};
            for (const auto& c : cues) {
                max_e = std::max(max_e, c.end);
            }

            const bool incoming_focus = is_focus_source(entry->layer, entry->priority);
            for (auto& e : entries_) {
                const bool same_source = (effective->source_id != 0 && e.source_id == effective->source_id);
                const bool preempted = (incoming_focus && is_focus_target(e.speaker, e.layer, e.priority));
                if (same_source || preempted) {
                    e.paused = false;
                    e.expires = std::min(e.expires, fade_end);
                }
            }
            std::erase_if(cue_tracks_, [&](const ActiveCueTrack& tr) {
                if (effective->source_id != 0 && tr.source_id == effective->source_id) return true;
                if (effective->crc32 != 0 && tr.crc32 == effective->crc32) return true;
                if (!entry->sfx_define.empty() && tr.sfx_define == entry->sfx_define) return true;
                return false;
            });
            if (incoming_focus) {
                for (auto& tr : cue_tracks_) {
                    if (is_focus_target(tr.default_speaker, tr.layer, tr.priority)) {
                        tr.clock.resume(now);
                        const auto new_end = tr.clock.elapsed(now) + fade_dur_local;
                        tr.max_end = std::min(tr.max_end, new_end);
                        for (auto& c : tr.cues) c.end = std::min(c.end, tr.max_end);
                    }
                }
            }
            if (is_bark_layer(entry->layer)) {
                auto count_active_barks = [&]() {
                    std::size_t n = 0;
                    for (const auto& e : entries_) {
                        if (is_bark_layer(e.layer) && (e.paused || e.expires > fade_end)) ++n;
                    }
                    for (const auto& tr : cue_tracks_) {
                        if (is_bark_layer(tr.layer) && (tr.clock.paused || (tr.max_end - tr.clock.elapsed(now)) > fade_dur_local)) ++n;
                    }
                    return n;
                };
                while (count_active_barks() >= kMaxVisibleBarks) {
                    auto e_vic = entries_.end();
                    auto c_vic = cue_tracks_.end();
                    int vic_prio = INT_MAX;
                    std::uint64_t vic_seq = UINT64_MAX;
                    for (auto it = entries_.begin(); it != entries_.end(); ++it) {
                        if (!is_bark_layer(it->layer) || (!it->paused && it->expires <= fade_end)) continue;
                        if (it->priority < vic_prio || (it->priority == vic_prio && it->play_seq < vic_seq)) {
                            vic_prio = it->priority;
                            vic_seq = it->play_seq;
                            e_vic = it;
                            c_vic = cue_tracks_.end();
                        }
                    }
                    for (auto it = cue_tracks_.begin(); it != cue_tracks_.end(); ++it) {
                        if (!is_bark_layer(it->layer) || (!it->clock.paused && (it->max_end - it->clock.elapsed(now)) <= fade_dur_local)) continue;
                        if (it->priority < vic_prio || (it->priority == vic_prio && it->play_seq < vic_seq)) {
                            vic_prio = it->priority;
                            vic_seq = it->play_seq;
                            e_vic = entries_.end();
                            c_vic = it;
                        }
                    }
                    if (e_vic == entries_.end() && c_vic == cue_tracks_.end()) break;
                    if (vic_prio > entry->priority) return;
                    if (e_vic != entries_.end()) entries_.erase(e_vic);
                    else cue_tracks_.erase(c_vic);
                }
            }
            if (cfg.log_unmatched_crc) {
                log("{}: sfx={} file={} cues={} max_end={}ms wav={}ms",
                    log_tag, entry->sfx_define, file_label,
                    cues.size(), max_e.count(), effective->duration_ms);
            }
            PlaybackClock clk{};
            clk.start(now);
            if (effective->playback_ms >= 0) clk.sync_position(now, effective->playback_ms);
            cue_tracks_.push_back({
                .default_speaker = entry->speaker,
                .priority = entry->priority,
                .layer = entry->layer,
                .source_id = effective->source_id,
                .play_seq = next_play_seq_++,
                .distance_alpha = std::clamp(distance_alpha, 0.1f, 1.0f),
                .offscreen = is_offscreen,
                .crc32 = effective->crc32,
                .sfx_define = entry->sfx_define,
                .clock = clk,
                .max_end = max_e,
                .cues = std::move(cues),
            });
        };

        if (!entry->cues_path.empty()) {
            auto cues = SrtPlayer::load_srt(entry->cues_path, &dict);
            if (!cues.empty()) {
                enqueue_cue_track(std::move(cues), "cue: start", entry->cues_path.filename().string());
                return;
            }
        }

        // Runtime auto-paging fallback for long multi-sentence entries without a sidecar .srt.
        if (entry->speaker != "CC") {
            const auto& cfg = config();
            const int max_lines = cfg.max_wrapped_lines;
            const std::size_t cpl = est_chars_per_line(cfg);
            const std::size_t spk_chars = (cfg.show_speaker && !entry->speaker.empty())
                                              ? (count_utf8_chars(entry->speaker) + 2)
                                              : 0;
            const std::size_t wrap_budget = (max_lines > 0)
                                                ? ((static_cast<std::size_t>(max_lines) * cpl > spk_chars)
                                                       ? (static_cast<std::size_t>(max_lines) * cpl - spk_chars)
                                                       : cpl)
                                                : 0;
            const bool exceeds_wrap = (max_lines > 0 && count_utf8_chars(text) > wrap_budget);
            if (entry->duration_ms > kAutoPageMinDurMs || exceeds_wrap) {
                auto parts = split_sentences_for_paging(text);
                const std::uint32_t span_ms = (entry->duration_ms > 0)
                                                  ? entry->duration_ms
                                                  : static_cast<std::uint32_t>(std::max<std::int64_t>(0, entry->ttl.count()));
                if (parts.size() >= 2 && span_ms >= static_cast<std::uint32_t>(parts.size()) * 250u) {
                    const std::int64_t avail_ms = static_cast<std::int64_t>(span_ms) - kAutoPageGapMs * static_cast<std::int64_t>(parts.size() - 1);
                    std::size_t total_w = 0;
                    for (const auto& p : parts) total_w += std::max<std::size_t>(1, count_utf8_chars(p));
                    std::vector<SrtPlayer::Cue> cues;
                    cues.reserve(parts.size());
                    std::int64_t cursor = 0;
                    for (std::size_t i = 0; i < parts.size(); ++i) {
                        const std::size_t w = std::max<std::size_t>(1, count_utf8_chars(parts[i]));
                        const std::int64_t share = std::max<std::int64_t>(200, (avail_ms * static_cast<std::int64_t>(w)) / static_cast<std::int64_t>(total_w));
                        const std::int64_t end_ms = (i + 1 == parts.size())
                                                        ? static_cast<std::int64_t>(span_ms)
                                                        : std::min<std::int64_t>(span_ms, cursor + share);
                        if (end_ms > cursor) {
                            cues.push_back({
                                .start = std::chrono::milliseconds(cursor),
                                .end = std::chrono::milliseconds(end_ms),
                                .lines = {{entry->speaker, std::move(parts[i])}},
                            });
                        }
                        cursor = std::min<std::int64_t>(span_ms, end_ms + kAutoPageGapMs);
                    }
                    if (!cues.empty()) {
                        enqueue_cue_track(std::move(cues), "cue: auto-page", "auto");
                        return;
                    }
                }
            }
        }
        push_line(entry->speaker, std::move(text), entry->priority, entry->ttl, effective->source_id, distance_alpha,
                  std::chrono::milliseconds(entry->duration_ms), entry->layer, entry->cooldown_group, is_offscreen);
    } else {
        recent_audio_.push_front({effective->crc32, effective->sfx_id, effective->audio_fp, false, "MISS",
                                  effective->is_relative, effective->distance, effective->pan, {},
                                  effective->resource_name, effective->resource_name});
        if (recent_audio_.size() > kMaxRecentAudio) recent_audio_.pop_back();
        if (config().log_unmatched_crc && effective->crc32 != 0 &&
            logged_unmatched_crcs_.insert(effective->crc32).second) {
            log("audio: unmatched crc=0x{:08x} fp=0x{:016x} fmt={}Hz/{}ch/{}bit dur={}ms rel={} dist={:.0f}",
                effective->crc32, effective->audio_fp, effective->sample_rate, effective->channels,
                effective->bits_per_sample, effective->duration_ms, effective->is_relative, effective->distance);
        }
    }
}

void SubtitleManager::on_ui_text(const UiTextEvent& ev, const Dictionary& dict) {
    if (ev.already_localized) {
        push_hud(ev.text);
    } else if (const auto tr = dict.find_ui(ev.text)) {
        push_hud(*tr);
    }
}

void SubtitleManager::push_line(std::string speaker, std::string text, int priority,
                                std::chrono::milliseconds ttl, std::uint64_t source_id,
                                float distance_alpha, std::chrono::milliseconds speech_dur,
                                std::optional<SubtitleLayer> layer, std::string_view cooldown_group,
                                bool offscreen) {
    const auto& cfg = config();
    const SubtitleLayer resolved_layer = layer.value_or(infer_subtitle_layer(speaker, priority));
    if (!cfg.enable_enemies && is_bark_layer(resolved_layer)) return;
    if (!cfg.enable_announcer && (speaker == "Announcer" || priority == 3)) return;
    if (!cfg.enable_cc && (speaker == "CC" || resolved_layer == SubtitleLayer::Sfx)) return;

    const auto now = std::chrono::steady_clock::now();
    const auto expires = now + ttl;
    const auto speech_end = (speech_dur.count() > 0) ? (now + std::min(speech_dur, ttl)) : expires;
    const auto fade_dur = std::chrono::milliseconds(static_cast<int>(kFadeOutMs));
    const auto fade_end = now + fade_dur;

    std::erase_if(entries_, [now](const Entry& e) { return !e.paused && e.expires <= now; });
    std::erase_if(cue_tracks_, [now](const ActiveCueTrack& tr) { return !tr.clock.paused && tr.clock.elapsed(now) >= tr.max_end; });

    // Dialogue/Radio focus: block all non-dialogue non-CC lines (including priority == 6 tactical barks)
    // while real speech of any Dialogue/Radio/priority>=7 entry or cue track is active.
    if (is_focus_target(speaker, resolved_layer, priority)) {
        int blocker_prio = -1;
        std::int64_t blocker_rem_ms = 0;
        if (const auto blocker = std::ranges::find_if(entries_, [fade_end](const Entry& e) {
                return is_focus_source(e.layer, e.priority) && (e.paused || std::min(e.expires, e.speech_end) > fade_end);
            });
            blocker != entries_.end()) {
            blocker_prio = blocker->priority;
            const auto ref = blocker->paused ? blocker->paused_at : now;
            blocker_rem_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                 std::min(blocker->expires, blocker->speech_end) - ref)
                                 .count();
        } else if (const auto cue_b = std::ranges::find_if(cue_tracks_, [now, fade_dur](const ActiveCueTrack& tr) {
                       return is_focus_source(tr.layer, tr.priority) && (tr.clock.paused || (tr.max_end - tr.clock.elapsed(now)) > fade_dur);
                   });
                   cue_b != cue_tracks_.end()) {
            blocker_prio = cue_b->priority;
            blocker_rem_ms = (cue_b->max_end - cue_b->clock.elapsed(now)).count();
        }
        if (blocker_prio >= 0) {
            if (cfg.log_unmatched_crc) {
                log("sub: dropped (focus) spk={} prio={} blocked_by=prio={} rem={}ms text={}",
                    speaker, priority, blocker_prio, blocker_rem_ms, text);
            }
            return;
        }
    }

    for (auto& e : entries_) {
        if (e.speaker == speaker && e.text == text) {
            if (priority >= 8 || speaker == "Announcer") {
                e.paused = false;
                e.expires = std::max(e.expires, expires);
                e.speech_end = std::max(e.speech_end, speech_end);
                if (source_id != 0) e.source_id = source_id;
                e.distance_alpha = std::clamp(distance_alpha, 0.1f, 1.0f);
                e.play_seq = next_play_seq_++;
            }
            return;
        }
    }

    const std::string line_key = speaker + '\0' + text;
    if (!passes_cooldown(line_seen_, line_key, now, line_cooldown_for(speaker, priority, resolved_layer))) return;
    if (!passes_cooldown(speaker_seen_, speaker, now, speaker_cooldown_for(speaker, resolved_layer))) return;
    if (!cooldown_group.empty() &&
        !passes_cooldown(group_seen_, std::string(cooldown_group), now, group_cooldown_for(resolved_layer))) {
        return;
    }

    const bool incoming_focus = is_focus_source(resolved_layer, priority);
    if (speaker != "CC") {
        for (auto& e : entries_) {
            const bool same_source = (source_id != 0 && e.source_id != 0)
                                         ? (e.source_id == source_id)
                                         : (e.speaker == speaker);
            const bool preempted = (incoming_focus && is_focus_target(e.speaker, e.layer, e.priority));
            if (same_source || preempted) {
                e.paused = false;
                e.expires = std::min(e.expires, fade_end);
            }
        }
    }
    if (incoming_focus) {
        for (auto& tr : cue_tracks_) {
            if (is_focus_target(tr.default_speaker, tr.layer, tr.priority)) {
                tr.clock.resume(now);
                const auto new_end = tr.clock.elapsed(now) + fade_dur;
                tr.max_end = std::min(tr.max_end, new_end);
                for (auto& c : tr.cues) c.end = std::min(c.end, tr.max_end);
            }
        }
    }

    // Cap simultaneously visible enemy/combat barks so a volley cannot fill all max_lines slots.
    if (is_bark_layer(resolved_layer)) {
        auto count_active_barks = [&]() {
            std::size_t n = 0;
            for (const auto& e : entries_) {
                if (is_bark_layer(e.layer) && (e.paused || e.expires > fade_end)) ++n;
            }
            for (const auto& tr : cue_tracks_) {
                if (is_bark_layer(tr.layer) && (tr.clock.paused || (tr.max_end - tr.clock.elapsed(now)) > fade_dur)) ++n;
            }
            return n;
        };
        while (count_active_barks() >= kMaxVisibleBarks) {
            auto e_vic = entries_.end();
            auto c_vic = cue_tracks_.end();
            int vic_prio = INT_MAX;
            std::uint64_t vic_seq = UINT64_MAX;
            for (auto it = entries_.begin(); it != entries_.end(); ++it) {
                if (!is_bark_layer(it->layer) || (!it->paused && it->expires <= fade_end)) continue;
                if (it->priority < vic_prio || (it->priority == vic_prio && it->play_seq < vic_seq)) {
                    vic_prio = it->priority;
                    vic_seq = it->play_seq;
                    e_vic = it;
                    c_vic = cue_tracks_.end();
                }
            }
            for (auto it = cue_tracks_.begin(); it != cue_tracks_.end(); ++it) {
                if (!is_bark_layer(it->layer) || (!it->clock.paused && (it->max_end - it->clock.elapsed(now)) <= fade_dur)) continue;
                if (it->priority < vic_prio || (it->priority == vic_prio && it->play_seq < vic_seq)) {
                    vic_prio = it->priority;
                    vic_seq = it->play_seq;
                    e_vic = entries_.end();
                    c_vic = it;
                }
            }
            if (e_vic == entries_.end() && c_vic == cue_tracks_.end()) break;
            if (vic_prio > priority) return;
            if (e_vic != entries_.end()) entries_.erase(e_vic);
            else cue_tracks_.erase(c_vic);
        }
    }

    const bool separate_cc = (cfg.cc_position != "inline");
    const bool incoming_sep_cc = (separate_cc && speaker == "CC");
    const std::size_t line_limit = incoming_sep_cc
                                       ? kMaxSeparateCcLines
                                       : static_cast<std::size_t>(std::clamp(cfg.max_lines, 1, 10));
    auto in_same_bucket = [separate_cc, incoming_sep_cc](const Entry& e) {
        return (separate_cc && e.speaker == "CC") == incoming_sep_cc;
    };
    auto bucket_count = [&]() {
        std::size_t count = 0;
        for (const auto& e : entries_) {
            if (in_same_bucket(e)) ++count;
        }
        return count;
    };

    while (bucket_count() >= line_limit) {
        auto victim = entries_.end();
        for (auto it = entries_.begin(); it != entries_.end(); ++it) {
            if (!in_same_bucket(*it)) continue;
            if (victim == entries_.end()) {
                victim = it;
                continue;
            }
            const bool a_fading = it->expires <= fade_end;
            const bool b_fading = victim->expires <= fade_end;
            if (a_fading != b_fading) {
                if (a_fading) victim = it;
            } else if (it->priority != victim->priority) {
                if (it->priority < victim->priority) victim = it;
            } else if (it->play_seq < victim->play_seq) {
                victim = it;
            }
        }
        if (victim == entries_.end()) break;
        if (victim->priority > priority && victim->expires > fade_end) return;
        entries_.erase(victim);
    }

    entries_.push_back({std::move(speaker), std::move(text), priority, resolved_layer, source_id, next_play_seq_++,
                        std::clamp(distance_alpha, 0.1f, 1.0f), offscreen, now, expires, speech_end});
}

void SubtitleManager::push_hud(std::string text, std::chrono::milliseconds ttl) {
    if (!config().enable_hud_pickups) return;

    const auto now = std::chrono::steady_clock::now();
    std::erase_if(hud_seen_, [now](const auto& kv) {
        return (now - kv.second) > std::chrono::milliseconds(2000);
    });

    // Some game engines re-emit HUD messages every frame while visible (~3.5s).
    // Treat continuous frames (<350ms gap) as the same display event.
    if (const auto it = hud_seen_.find(text); it != hud_seen_.end()) {
        const bool same_display = (now - it->second) <= std::chrono::milliseconds(350);
        it->second = now;
        if (same_display) return;
    } else {
        hud_seen_.emplace(text, now);
    }

    std::erase_if(hud_, [now](const HudEntry& h) { return h.expires <= now; });
    if (std::ranges::any_of(hud_, [&](const HudEntry& h) { return h.text == text; })) return;

    hud_.push_back({std::move(text), now, now + ttl});
    while (hud_.size() > 3) hud_.erase(hud_.begin());
}

void SubtitleManager::clear_gameplay_lines() {
    entries_.clear();
    cue_tracks_.clear();
}

void SubtitleManager::active_lines(std::vector<SubtitleLine>& out) const {
    out.clear();
    const auto now = std::chrono::steady_clock::now();
    std::erase_if(entries_, [now](const Entry& e) { return !e.paused && e.expires <= now; });
    std::erase_if(cue_tracks_, [now](const ActiveCueTrack& tr) {
        return !tr.clock.paused && tr.clock.elapsed(now) >= tr.max_end;
    });

    const auto& cfg = config();
    const bool separate_cc = (cfg.cc_position != "inline");
    const std::size_t max_dialogue = static_cast<std::size_t>(std::clamp(cfg.max_lines, 1, 10));

    struct Candidate {
        std::uint64_t play_seq{0};
        std::size_t sub_idx{0};
        bool is_sep_cc{false};
        SubtitleLine line;
    };

    std::vector<Candidate> cands;
    cands.reserve(entries_.size() + cue_tracks_.size() * 2);

    for (const auto& e : entries_) {
        if (!cfg.enable_enemies && is_bark_layer(e.layer)) continue;
        if (!cfg.enable_announcer && (e.speaker == "Announcer" || e.priority == 3)) continue;
        if (!cfg.enable_cc && (e.speaker == "CC" || e.layer == SubtitleLayer::Sfx)) continue;
        const auto [alpha, slide] = compute_anim(e.paused ? e.paused_at : now, e.shown_at, e.expires);
        cands.push_back({
            .play_seq = e.play_seq,
            .sub_idx = 0,
            .is_sep_cc = (separate_cc && e.speaker == "CC"),
            .line = {e.speaker, e.text, alpha * e.distance_alpha, slide, e.layer, e.offscreen},
        });
    }

    for (const auto& tr : cue_tracks_) {
        const auto elapsed = tr.clock.elapsed(now);
        std::size_t sub_idx = 0;
        for (const auto& cue : tr.cues) {
            if (elapsed >= cue.start && elapsed <= cue.end && cue.end > cue.start) {
                const float age_ms = static_cast<float>((elapsed - cue.start).count());
                const float rem_ms = static_cast<float>((cue.end - elapsed).count());
                const auto anim = compute_subtitle_anim(age_ms, rem_ms);
                for (const auto& ln : cue.lines) {
                    const SubtitleLayer ln_layer = (ln.speaker == "CC") ? SubtitleLayer::Sfx : tr.layer;
                    if (!cfg.enable_enemies && is_bark_layer(ln_layer)) continue;
                    if (!cfg.enable_announcer && (ln.speaker == "Announcer" || tr.priority == 3)) continue;
                    if (!cfg.enable_cc && (ln.speaker == "CC" || ln_layer == SubtitleLayer::Sfx)) continue;
                    cands.push_back({
                        .play_seq = tr.play_seq,
                        .sub_idx = sub_idx++,
                        .is_sep_cc = (separate_cc && ln.speaker == "CC"),
                        .line = {ln.speaker, ln.text, anim.alpha * tr.distance_alpha, anim.slide, ln_layer, tr.offscreen},
                    });
                }
            }
        }
    }

    std::sort(cands.begin(), cands.end(), [](const Candidate& a, const Candidate& b) {
        if (a.play_seq != b.play_seq) return a.play_seq > b.play_seq;
        return a.sub_idx > b.sub_idx;
    });

    std::size_t dialogue_count = 0;
    std::size_t bark_count = 0;
    std::size_t cc_count = 0;
    out.reserve(std::min(cands.size(), max_dialogue + kMaxSeparateCcLines));
    for (auto& c : cands) {
        if (c.is_sep_cc) {
            if (cc_count >= kMaxSeparateCcLines) continue;
            ++cc_count;
        } else {
            if (is_bark_layer(c.line.layer) && bark_count >= kMaxVisibleBarks) continue;
            if (dialogue_count >= max_dialogue) continue;
            ++dialogue_count;
            if (is_bark_layer(c.line.layer)) ++bark_count;
        }
        out.push_back(std::move(c.line));
    }
    std::reverse(out.begin(), out.end());
}

std::vector<SubtitleLine> SubtitleManager::active_lines() const {
    std::vector<SubtitleLine> out;
    active_lines(out);
    return out;
}

void SubtitleManager::active_hud(std::vector<HudLine>& out) const {
    out.clear();
    const auto now = std::chrono::steady_clock::now();
    std::erase_if(hud_, [now](const HudEntry& h) { return h.expires <= now; });

    out.reserve(hud_.size());
    for (const HudEntry& h : hud_) {
        const auto [alpha, slide] = compute_anim(now, h.shown_at, h.expires);
        out.push_back({h.text, alpha, slide});
    }
}

std::vector<HudLine> SubtitleManager::active_hud() const {
    std::vector<HudLine> out;
    active_hud(out);
    return out;
}

} // namespace retrocc
