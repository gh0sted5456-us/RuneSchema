#pragma once
#include <algorithm>
#include <cctype>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace PS::HelpyQuickJump {

struct Entry {
    std::string Id;
    std::string Category;
    std::string Title;
    std::string Subtitle;
    std::string Keywords;
};

inline std::string LowerAscii(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (unsigned char c : text)
        out.push_back(static_cast<char>(std::tolower(c)));
    return out;
}

inline int Score(const Entry& entry, std::string_view rawQuery) {
    const auto query = LowerAscii(rawQuery);
    std::vector<std::string_view> tokens;
    std::size_t pos = 0;
    while (pos < query.size()) {
        while (pos < query.size() && std::isspace(static_cast<unsigned char>(query[pos]))) ++pos;
        const auto start = pos;
        while (pos < query.size() && !std::isspace(static_cast<unsigned char>(query[pos]))) ++pos;
        if (pos > start) tokens.emplace_back(query.data() + start, pos - start);
    }
    if (tokens.empty()) return 1;

    const auto title = LowerAscii(entry.Title);
    const auto category = LowerAscii(entry.Category);
    const auto subtitle = LowerAscii(entry.Subtitle);
    const auto keywords = LowerAscii(entry.Keywords);

    int total = 0;
    for (const auto token : tokens) {
        if (title == token) { total += 100; continue; }
        if (title.starts_with(token)) { total += 75; continue; }
        if (title.find(token) != std::string::npos) { total += 50; continue; }
        if (category.starts_with(token)) { total += 35; continue; }
        if (category.find(token) != std::string::npos) { total += 25; continue; }
        if (keywords.find(token) != std::string::npos) { total += 20; continue; }
        if (subtitle.find(token) != std::string::npos) { total += 10; continue; }
        return 0;
    }
    if (title.starts_with(query)) total += 30;
    return total;
}

inline std::vector<std::size_t> Filter(const std::vector<Entry>& entries, std::string_view query) {
    std::vector<std::pair<int, std::size_t>> scored;
    scored.reserve(entries.size());
    for (std::size_t i = 0; i < entries.size(); ++i) {
        const int score = Score(entries[i], query);
        if (score > 0) scored.emplace_back(score, i);
    }
    std::stable_sort(scored.begin(), scored.end(), [](const auto& a, const auto& b) {
        return a.first > b.first;
    });
    std::vector<std::size_t> indices;
    indices.reserve(scored.size());
    for (const auto& [score, index] : scored) indices.push_back(index);
    return indices;
}

}
