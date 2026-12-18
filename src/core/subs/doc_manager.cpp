#include "retrocc/doc_manager.hpp"

#include <array>
#include <fstream>
#include <ranges>
#include <string_view>

namespace retrocc {

void DocManager::load(const std::filesystem::path& tsv_path) {
    docs_.clear();
    std::ifstream in(tsv_path, std::ios::binary);
    if (!in) return;

    std::string line;
    bool first = true;
    if (std::getline(in, line)) {
        first = false;
        if (line.starts_with("\xEF\xBB\xBF")) line.erase(0, 3);
    } // header: doc_id \t kind \t title \t text_ru
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::array<std::string_view, 4> col{};
        std::size_t i = 0;
        for (auto part : line | std::views::split('\t')) {
            if (i == 4) break;
            col[i++] = std::string_view(part.begin(), part.end());
        }
        if (i < 4 || col[0].empty() || col[3].empty()) continue;
        docs_.try_emplace(std::string(col[0]), Entry{
                                                   .kind = std::string(col[1]),
                                                   .title = std::string(col[2]),
                                                   .text = std::string(col[3]),
                                               });
    }
}

void DocManager::on_document(const DocumentEvent& ev) {
    if (ev.open) {
        if (docs_.contains(ev.doc_id)) active_id_ = ev.doc_id;
    } else if (active_id_ == ev.doc_id || ev.doc_id.empty()) {
        active_id_.clear();
    }
}

std::optional<DocCard> DocManager::active_card() const {
    if (active_id_.empty()) return std::nullopt;
    const auto it = docs_.find(active_id_);
    if (it == docs_.end()) return std::nullopt;
    return DocCard{it->second.title, it->second.text, 1.0f};
}

} // namespace retrocc
