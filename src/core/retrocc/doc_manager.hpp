#pragma once
#include <filesystem>
#include <optional>
#include <string>
#include <unordered_map>

#include "retrocc/types.hpp"

namespace retrocc {

// Supports docs.tsv (card / patch entries) for in-world documents and notes.
class DocManager {
public:
    struct Entry {
        std::string kind; // "card" or "patch"
        std::string title;
        std::string text;
    };

    void load(const std::filesystem::path& tsv_path);
    void on_document(const DocumentEvent& ev);
    std::optional<DocCard> active_card() const;
    std::size_t count() const noexcept { return docs_.size(); }

private:
    std::unordered_map<std::string, Entry> docs_;
    std::string active_id_;
};

} // namespace retrocc
