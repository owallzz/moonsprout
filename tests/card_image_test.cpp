// Self-test of port/launcher/card_image (where the Memory Card Image save format keeps its files):
// `ninja -C build-pc card_image_test`, then run it. Exit code 0 = all passed.
#include "launcher/card_image.hpp"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace fs = std::filesystem;

namespace {

int sFailures = 0;
#define CHECK(cond)                                                                                     \
    do {                                                                                                \
        if (!(cond)) {                                                                                  \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                        \
            ++sFailures;                                                                                \
        }                                                                                               \
    } while (0)

void put(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

std::string get(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

} // namespace

int main() {
    const fs::path root = fs::temp_directory_path() / "mppm_card_image_test";
    fs::remove_all(root);
    const fs::path image = fs::path("USA") / "MemoryCardA.USA.raw";

    // Nothing to move: a GCI folder is left alone.
    const fs::path fresh = root / "fresh";
    put(fresh / "USA" / "Card A" / "save.gci", "gci");
    CHECK(mppm::card_image::settle(fresh) == fresh / "USA");
    CHECK(get(fresh / "USA" / "Card A" / "save.gci") == "gci");
    CHECK(!fs::exists(fresh / "backups"));

    // An older version's images move, once.
    const fs::path old = root / "old";
    put(old / "MemoryCardA.USA.raw", "a1");
    put(old / "MemoryCardB.USA.raw", "b1");
    CHECK(mppm::card_image::settle(old) == old / "USA");
    CHECK(get(old / image) == "a1");
    CHECK(get(old / "USA" / "MemoryCardB.USA.raw") == "b1");
    CHECK(!fs::exists(old / "MemoryCardA.USA.raw"));
    CHECK(mppm::card_image::settle(old) == old / "USA");
    CHECK(get(old / image) == "a1");

    // An image put back in the old place wins, and the ones it replaces are all kept.
    put(old / "MemoryCardA.USA.raw", "a2");
    CHECK(mppm::card_image::settle(old) == old / "USA");
    put(old / "MemoryCardA.USA.raw", "a3");
    CHECK(mppm::card_image::settle(old) == old / "USA");
    CHECK(get(old / image) == "a3");
    CHECK(get(old / "backups" / "MemoryCardA.USA.replaced-1.raw") == "a1");
    CHECK(get(old / "backups" / "MemoryCardA.USA.replaced-2.raw") == "a2");

    // USA can't be made: the image stays in use where it is.
    const fs::path stuck = root / "stuck";
    put(stuck / "USA", "a file");
    put(stuck / "MemoryCardA.USA.raw", "a1");
    CHECK(mppm::card_image::settle(stuck) == stuck);
    CHECK(get(stuck / "MemoryCardA.USA.raw") == "a1");

    fs::remove_all(root);
    if (sFailures == 0) {
        std::puts("card_image_test: all passed");
    }
    return sFailures == 0 ? 0 : 1;
}
