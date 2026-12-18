#include "retrocc/subtitle_manager.hpp"

#include <algorithm>
#include <ranges>
#include <string_view>

#include "retrocc/config.hpp"
#include "retrocc/log.hpp"

namespace retrocc {
namespace {

constexpr std::size_t kMaxLines = 5;
constexpr std::size_t kMaxRecentAudio = 120;
constexpr float kFadeInMs = 130.0f;
constexpr float kFadeOutMs = 320.0f;
constexpr auto kCombatTextCooldown = std::chrono::milliseconds(3500);
constexpr auto kVoiceCrcCooldown = std::chrono::milliseconds(2000);

std::chrono::milliseconds line_cooldown_for(std::string_view speaker, int priority) {
    if (speaker == "CC" || priority <= 2) return kCombatTextCooldown;
    if (speaker == "Announcer" || priority == 3) return std::chrono::milliseconds(10000);
    if (priority == 4) return std::chrono::milliseconds(30000); // Looping/ambient NPC speech (barkers, radios, PA)
    if (priority < 8) return std::chrono::milliseconds(6000);
    return std::chrono::milliseconds(0);
}

std::chrono::milliseconds speaker_cooldown_for(std::string_view /*speaker*/, int priority) {
    if (priority == 2) return std::chrono::milliseconds(2500);
    return std::chrono::milliseconds(0);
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
    const float fade_in = std::clamp(age_ms / kFadeInMs, 0.0f, 1.0f);
    const float fade_out = std::clamp(rem_ms / kFadeOutMs, 0.0f, 1.0f);
    const float alpha = std::min(fade_in, fade_out);
    const float slide = 1.0f - (fade_in * fade_in);
    return {alpha, slide};
}

} // namespace

void SubtitleManager::set_fallback_resolver(FallbackResolver resolver) {
    fallback_resolver_ = std::move(resolver);
}

void SubtitleManager::on_audio(const AudioEvent& ev, const Dictionary& dict) {
    if (ev.kind == AudioEvent::Kind::Stop) {
        if (config().clear_on_audio_stop && ev.source_id != 0) {
            const auto fade_end = std::chrono::steady_clock::now() +
                                  std::chrono::milliseconds(static_cast<int>(kFadeOutMs));
            Entry* target = nullptr;
            for (auto& e : entries_) {
                if (e.source_id == ev.source_id && e.expires > fade_end) {
                    if (!target || e.play_seq > target->play_seq) {
                        target = &e;
                    }
                }
            }
            if (target) target->expires = std::min(target->expires, fade_end);
        }
        return;
    }
    if (ev.kind != AudioEvent::Kind::Play) return;
    const float max_dist = config().max_audio_distance;
    if (max_dist > 0.0f && !ev.is_relative && ev.distance >= max_dist) return;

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
        push_line(entry->speaker, std::move(text), entry->priority, entry->ttl, effective->source_id);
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
                                std::chrono::milliseconds ttl, std::uint64_t source_id) {
    const auto& cfg = config();
    if (!cfg.enable_enemies && priority == 2) return;
    if (!cfg.enable_announcer && (speaker == "Announcer" || priority == 3)) return;
    if (!cfg.enable_cc && speaker == "CC") return;

    const auto now = std::chrono::steady_clock::now();
    const auto expires = now + ttl;
    const auto fade_end = now + std::chrono::milliseconds(static_cast<int>(kFadeOutMs));

    std::erase_if(entries_, [now](const Entry& e) { return e.expires <= now; });

    // Keep scripted/story dialogue (priority >= 7) uncluttered by background barks (priority <= 5, except CC).
    if (priority <= 5 && speaker != "CC") {
        const bool has_dialogue = std::ranges::any_of(entries_, [fade_end](const Entry& e) {
            return e.priority >= 7 && e.expires > fade_end;
        });
        if (has_dialogue) return;
    }

    for (auto& e : entries_) {
        if (e.speaker == speaker && e.text == text) {
            if (priority >= 8 || speaker == "Announcer") {
                e.expires = std::max(e.expires, expires);
                if (source_id != 0) e.source_id = source_id;
                e.play_seq = next_play_seq_++;
            }
            return;
        }
    }

    const std::string line_key = speaker + '\0' + text;
    if (!passes_cooldown(line_seen_, line_key, now, line_cooldown_for(speaker, priority))) return;
    if (!passes_cooldown(speaker_seen_, speaker, now, speaker_cooldown_for(speaker, priority))) return;

    if (speaker != "CC") {
        for (auto& e : entries_) {
            if (e.speaker == speaker || (priority >= 7 && e.speaker != "CC" && e.priority <= 5)) {
                e.expires = std::min(e.expires, fade_end);
            }
        }
    }

    if (entries_.size() >= kMaxLines) {
        auto victim = std::ranges::min_element(entries_, [fade_end](const Entry& a, const Entry& b) {
            const bool a_fading = a.expires <= fade_end;
            const bool b_fading = b.expires <= fade_end;
            if (a_fading != b_fading) return a_fading;
            if (a.priority != b.priority) return a.priority < b.priority;
            return a.play_seq < b.play_seq;
        });
        if (victim != entries_.end()) {
            if (victim->priority > priority && victim->expires > fade_end) return;
            entries_.erase(victim);
        }
    }

    entries_.push_back({std::move(speaker), std::move(text), priority, source_id, next_play_seq_++, now, expires});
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
}

void SubtitleManager::active_lines(std::vector<SubtitleLine>& out) const {
    out.clear();
    const auto now = std::chrono::steady_clock::now();
    std::erase_if(entries_, [now](const Entry& e) { return e.expires <= now; });

    out.reserve(entries_.size());
    for (const Entry& e : entries_) {
        const auto [alpha, slide] = compute_anim(now, e.shown_at, e.expires);
        out.push_back({e.speaker, e.text, alpha, slide});
    }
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
