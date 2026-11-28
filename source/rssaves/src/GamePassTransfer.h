#pragma once
#include "NativeSaveJson.h"

namespace saves::native {
// Used only by the disposable-slot transfer preview.
class GamePassTransfer {
public:
    GamePassTransfer(std::string source, std::string target, std::string ticket);
    const std::string& Guid() const { return document.guid; }
    std::string MarkedRevival() const;
    bool Observe(std::string_view loaded, const Document& character);
    std::shared_ptr<const std::string> Match(std::string_view outgoing, const Document& character);
    void Submitted() { submitted = true; }
private:
    std::shared_ptr<const std::string> payload;
    Document document;
    std::string targetBytes;
    Document targetDocument{};
    std::string nonce;
    std::string revivalGuid;
    bool targetVerified = false;
    bool blocked = false;
    bool submitted = false;
    bool confirmed = false;
};
}
