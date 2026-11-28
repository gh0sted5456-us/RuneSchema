#include "GamePassTransfer.h"
#include <bit>
#include <charconv>

namespace saves::native {
namespace {
bool IsNumber(std::string_view token) {
    return token.front() == '-' || (token.front() >= '0' && token.front() <= '9');
}

std::string_view TakeToken(std::string_view& json) {
    // SQLite has already validated and compacted this JSON.
    size_t length = 1;
    if (json.front() == '"') {
        while (json[length] != '"') {
            if (json[length] == '\\') ++length;
            ++length;
        }
        ++length;
    } else if (IsNumber(json)) {
        length = json.find_first_not_of("0123456789.eE+-");
        if (length == json.npos) length = json.size();
    }
    const auto token = json.substr(0, length);
    json.remove_prefix(length);
    return token;
}

bool SameRevivalPayload(std::string_view source, std::string_view candidate) {
    while (!source.empty() && !candidate.empty()) {
        const auto left = TakeToken(source);
        const auto right = TakeToken(candidate);
        if (left == right) continue;
        if (!IsNumber(left) || !IsNumber(right) ||
            left.find_first_of(".eE") == left.npos || right.find_first_of(".eE") == right.npos)
            return false;
        // Unreal can print the same binary double with a different decimal spelling.
        double a = 0, b = 0;
        const auto one = std::from_chars(left.data(), left.data() + left.size(), a);
        const auto two = std::from_chars(right.data(), right.data() + right.size(), b);
        if (one.ec != std::errc{} || two.ec != std::errc{} ||
            one.ptr != left.data() + left.size() || two.ptr != right.data() + right.size() ||
            std::bit_cast<uint64_t>(a) != std::bit_cast<uint64_t>(b))
            return false;
    }
    return source.empty() && candidate.empty();
}

std::string TransferQuery(const char* sql, std::string_view source, std::string_view other,
                          std::string_view ticket) {
    sqlite3* raw = nullptr;
    const int opened = sqlite3_open(":memory:", &raw);
    const std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(raw, sqlite3_close);
    Require(opened == SQLITE_OK, "cannot validate the portable transfer");
    sqlite3_stmt* statement = nullptr;
    const int prepared = sqlite3_prepare_v2(db.get(), sql, -1, &statement, nullptr);
    const std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> query(statement, sqlite3_finalize);
    const auto bind = [statement](int slot, std::string_view value) {
        return sqlite3_bind_text(statement, slot, value.empty() ? "" : value.data(),
                                 static_cast<int>(value.size()), SQLITE_STATIC) == SQLITE_OK;
    };
    Require(prepared == SQLITE_OK && bind(1, source) &&
            (sqlite3_bind_parameter_count(statement) < 2 || bind(2, other)) &&
            (sqlite3_bind_parameter_count(statement) < 3 || bind(3, ticket)),
            "cannot prepare the portable transfer");
    const auto result = sqlite3_step(statement);
    if (result == SQLITE_DONE) return {};
    Require(result == SQLITE_ROW, "cannot compare portable transfer payloads");
    const auto* value = reinterpret_cast<const char*>(sqlite3_column_text(statement, 0));
    return value ? std::string(value, sqlite3_column_bytes(statement, 0)) : std::string{};
}
}

GamePassTransfer::GamePassTransfer(std::string source, std::string target, std::string ticket)
    : payload(std::make_shared<const std::string>(std::move(source))),
      targetBytes(std::move(target)), nonce(std::move(ticket)) {
    Require(payload->size() <= maxDocument, "portable character document is too large");
    document = Inspect(*payload);
    Require(targetBytes.empty() != nonce.empty(), "choose a single portable transfer mode");
    if (!targetBytes.empty()) {
        Require(targetBytes.size() <= maxDocument, "destination character document is too large");
        targetDocument = Inspect(targetBytes);
        Require(document.guid == targetDocument.guid, "the Steam and Xbox character GUIDs differ");
        Require(document.generation > targetDocument.generation, "the Steam copy is not newer than the Xbox slot");
    } else {
        Require(nonce.size() == 32 && nonce.find_first_not_of("0123456789abcdef") == nonce.npos,
                "invalid revival request ticket");
        Require(payload->find("J4SSavesTransferTicket") == payload->npos, "the source is already an import draft");
    }
}

std::string GamePassTransfer::MarkedRevival() const {
    Require(!nonce.empty(), "a slot update does not create an import draft");
    auto marked = TransferQuery(R"SQL(
        SELECT json_set(?1,'$.J4SSavesTransferTicket',?3) WHERE json_type(?1,'$.J4SSavesTransferTicket') IS NULL
    )SQL", *payload, {}, nonce);
    Require(!marked.empty() && marked.size() <= maxDocument, "marked revival is outside the character size limit");
    return marked;
}

bool GamePassTransfer::Observe(std::string_view loaded, const Document& character) {
    if (character.guid != document.guid) return false;
    if (submitted && loaded == *payload) {
        const bool first = !confirmed;
        confirmed = true;
        return first;
    }
    if (!submitted) {
        if (!targetBytes.empty() && loaded == targetBytes) targetVerified = true;
        else if (targetBytes.empty() || character.generation >= targetDocument.generation) blocked = true;
    }
    return false;
}

std::shared_ptr<const std::string> GamePassTransfer::Match(std::string_view outgoing,
                                                          const Document& character) {
    if (blocked) return {};
    if (!nonce.empty()) {
        if (character.guid == document.guid || (!revivalGuid.empty() && character.guid != revivalGuid) ||
            character.generation != document.generation || outgoing.find(nonce) == outgoing.npos) return {};
        const auto candidate = TransferQuery(R"SQL(
            SELECT json_remove(?2,'$.meta_data.char_guid','$.meta_data.char_name','$.J4SSavesTransferTicket')
            WHERE json_extract(?2,'$.J4SSavesTransferTicket') = ?3
              AND (SELECT count(*) FROM json_each(?2) WHERE key='J4SSavesTransferTicket') = 1
        )SQL", *payload, outgoing, nonce);
        if (candidate.empty()) return {};
        const auto source = TransferQuery(
            "SELECT json_remove(?1,'$.meta_data.char_guid','$.meta_data.char_name')", *payload, {}, {});
        if (source != candidate && !SameRevivalPayload(source, candidate)) return {};
        revivalGuid = character.guid;
    } else {
        if (!targetVerified || character.guid != document.guid ||
            character.generation <= targetDocument.generation) return {};
        const auto sameSlot = TransferQuery(R"SQL(
            SELECT 'yes' WHERE json_type(?1,'$.meta_data.char_name') = 'text'
                AND json_extract(?1,'$.meta_data.char_name') <> ''
                AND json_extract(?1,'$.meta_data.char_name') = json_extract(?2,'$.meta_data.char_name')
        )SQL", targetBytes, outgoing, {});
        if (sameSlot.empty()) return {};
        if (!submitted && character.generation > document.generation) {
            blocked = true;
            return {};
        }
    }
    return payload;
}
}
