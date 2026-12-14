#pragma once

#include "Clipboard.hpp"

namespace gsr {
    class ClipboardWin32 : public Clipboard {
    public:
        ClipboardWin32() = default;
        ~ClipboardWin32() override = default;
        void set_current_file(const std::string &filepath, FileType file_type) override;
    };
}
