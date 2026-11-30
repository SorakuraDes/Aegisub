#pragma once

#include <string>

// Private to the Qt commit bridge. Match the original forward declaration
// so AssFile::Commit can carry the reference without a wx ABI dependency.
// Never include this alongside the real wxString definition.
class wxString final {
    std::string const& utf8_;

public:
    explicit wxString(std::string const& utf8) : utf8_(utf8) {}
    std::string const& utf8() const { return utf8_; }
};
