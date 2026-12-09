// Tests for engine/datastore: where values are saved, atomic file writes,
// and the Play overlay that never touches the files.
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>

#include "../engine/datastore/local_store.hpp"

using namespace goblocks::datastore;
namespace fs = std::filesystem;

static int failures = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                          \
        }                                                                        \
    } while (0)

static std::string slurp(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

int main() {
    // File names: lower-case letters, digits, '_' and '-' stay; the rest is
    // escaped, capitals and Windows device names included.
    CHECK(LocalStore::escape("player_12-3") == "player_12-3");
    CHECK(LocalStore::escape("Player 1") == "%50layer%201");
    CHECK(LocalStore::escape("a/b..") == "a%2Fb%2E%2E");
    CHECK(LocalStore::escape("con") == "%63on");
    CHECK(LocalStore::escape("com1") == "%63om1");
    CHECK(LocalStore::escape("console") == "console");
    CHECK(LocalStore::folder_for_place("dir/My Place.gbp") == fs::path("dir/My Place.gbdata"));
    CHECK(LocalStore::folder_for_place("dir/My Place.gbpx") == fs::path("dir/My Place.gbdata"));

    // A name of its own: CI runs two runners on one machine, which share the temp folder.
    fs::path root = fs::temp_directory_path() / ("goblocks_test_datastore_" + std::to_string(std::random_device{}()));
    fs::remove_all(root);
    const Address coins{"Players", "global", "Coins"};
    const Address other{"Players", "other", "Coins"};

    // Files: written at once, one readable JSON file per key, no temp file left.
    {
        LocalStore files(root, LocalStore::Writes::ToFiles);
        CHECK(!files.read(coins));
        files.write(coins, "10");
        fs::path f = root / "%50layers" / "global" / "%43oins.json";
        CHECK(files.file_of(coins) == f);
        CHECK(slurp(f) == "10");
        CHECK(!fs::exists(fs::path(f) += ".tmp"));
        files.write(coins, "[1,2]");
        CHECK(slurp(f) == "[1,2]");
        CHECK(files.read(coins) == std::string("[1,2]"));
        CHECK(!files.read(other));  // scopes are separate
        files.remove(coins);
        CHECK(!files.read(coins));
        CHECK(!fs::exists(f));
        files.remove(coins);  // removing a missing key is fine
        files.write(coins, "7");
    }

    // Overlay: reads see the files underneath, writes and removes stay in
    // memory and are gone with the store.
    {
        LocalStore play(root, LocalStore::Writes::ToOverlay);
        CHECK(play.read(coins) == std::string("7"));
        play.write(coins, "8");
        play.write(other, "1");
        CHECK(play.read(coins) == std::string("8"));
        CHECK(slurp(play.file_of(coins)) == "7");
        CHECK(!fs::exists(play.file_of(other)));
        play.remove(coins);
        CHECK(!play.read(coins));
        CHECK(fs::exists(play.file_of(coins)));
    }
    CHECK(LocalStore(root, LocalStore::Writes::ToOverlay).read(coins) == std::string("7"));

    // A place that was never saved has no files: everything stays in memory.
    {
        LocalStore unsaved({}, LocalStore::Writes::ToFiles);
        CHECK(!unsaved.read(coins));
        unsaved.write(coins, "1");
        CHECK(unsaved.read(coins) == std::string("1"));
        CHECK(!fs::exists(unsaved.file_of(coins)));
    }

    fs::remove_all(root);
    if (failures) std::fprintf(stderr, "%d failure(s)\n", failures);
    return failures ? 1 : 0;
}
