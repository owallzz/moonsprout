#include "card_image.hpp"

#include "p2_data_dir.hpp"

#include <borealis/io.hpp>

#include <cstdio>
#include <string>
#include <system_error>

namespace mppm::card_image {
namespace fs = std::filesystem;

fs::path settle(const fs::path& data) {
    const fs::path to = data / "USA";
    for (const char* slot : {"A", "B"}) {
        const std::string stem = std::string("MemoryCard") + slot + ".USA";
        const fs::path before = data / (stem + ".raw");
        const fs::path after = to / (stem + ".raw");
        std::error_code ec;
        if (!fs::is_regular_file(before, ec)) {
            continue;
        }
        fs::create_directories(to, ec);
        if (!ec && fs::exists(after, ec) && !ec) {
            fs::create_directories(data / "backups", ec);
            fs::path kept;
            for (int n = 1; !ec && (n == 1 || fs::exists(kept, ec)); ++n) {
                kept = data / "backups" / (stem + ".replaced-" + std::to_string(n) + ".raw");
            }
            if (!ec) {
                fs::rename(after, kept, ec);
            }
        }
        if (!ec) {
            fs::rename(before, after, ec);
        }
        if (ec) {
            std::fprintf(stderr, "card: %s.raw stays in the data folder: %s\n", stem.c_str(), ec.message().c_str());
            if (*slot == 'A') { // the slot Pikmin 2 saves to
                return data;
            }
            continue;
        }
        std::fprintf(stderr, "card: moved %s.raw into USA/\n", stem.c_str());
    }
    return to;
}

const fs::path& folder() {
    static const fs::path sFolder = [] {
        const std::string& dir = mppm::data_dir_utf8();
        return settle(dir.empty() ? fs::path(".") : borealis::io::fs_path_from_utf8(dir));
    }();
    return sFolder;
}

} // namespace mppm::card_image
