// Runs the theme install code (src/package.cpp, src/bpspatch.cpp) on a PC, with stubs/ in place of the console's headers.
// "fs:/vol/..." is an ordinary folder here, so run it in an empty folder: it makes "fs:" and "themes" there.
// Every case where something goes wrong must leave the theme folder and the package as they were.
// build, from the project folder (the sources are copied out of src, or they'd find the real utils/ headers first):
//        mkdir run && cp src/package.* src/bpspatch.* run
//        g++ -std=c++20 -O1 -fsanitize=address,undefined -Itests/stubs -Irun -Ilib/wiiumenu/include tests/install_test.cpp
//            run/package.cpp run/bpspatch.cpp lib/wiiumenu/src/*.cpp -o install_test
#include "bpspatch.h"
#include "package.h"
#include "wiiumenu/bps.hpp"
#include "wiiumenu/ps.hpp"
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace fs = std::filesystem;
using wiiumenu::Bytes;

namespace {
    int gFailed = 0;
    void Check(const char *what, bool ok) {
        printf("%s %s\n", ok ? "ok  " : "FAIL", what);
        gFailed += !ok;
    }
    void Put(const fs::path &p, const Bytes &b) {
        fs::create_directories(p.parent_path());
        std::ofstream(p, std::ios::binary).write(reinterpret_cast<const char *>(b.data()), std::streamsize(b.size()));
    }
    Bytes Get(const fs::path &p) {
        std::ifstream f(p, std::ios::binary);
        return Bytes(std::istreambuf_iterator<char>(f), {});
    }
    Bytes Text(const std::string &s) {
        return Bytes(s.begin(), s.end());
    }
    void Age(const fs::path &p, int hours) {
        fs::last_write_time(p, fs::file_time_type::clock::now() - std::chrono::hours(hours));
    }

    const std::string kThemes = "themes";
    const fs::path T          = "themes/T";
    std::string gWhy;
    Bytes gStock(5000, 1), gTheme;

    // a theme folder as a user could have it, with `package` in it
    void Fresh(const Bytes &package) {
        fs::remove_all(kThemes);
        Put(T / "T.ps", package);
        Put(T / "content/Common/old.bin", Text("old"));
        Put(T / "Music-Volume.txt", Text("10 9")); // FAT keeps the capitals and ignores them
        Put(T / "Content/Common/b.bin.bps", wiiumenu::bps::create(gStock, gTheme));
        Put(T / "._T.ps", Text("mac"));
    }
    bool Install(const char *package = "T.ps") {
        gWhy.clear();
        return !PreparePackage(kThemes, "T", (T / package).string(), nullptr, &gWhy).empty();
    }
    // what PrepareTheme does: the newest package that works
    bool Start() {
        for (const auto &p : FindPackages(kThemes, "T")) {
            if (Install(fs::path(p).filename().c_str())) {
                return true;
            }
        }
        return false;
    }
    bool Intact() {
        return fs::exists(T / "T.ps") && Get(T / "content/Common/old.bin") == Text("old") && fs::exists(T / "Music-Volume.txt") &&
               fs::exists(T / "Content/Common/b.bin.bps") && !fs::exists("themes/T.building") && !fs::exists("themes/T.replaced");
    }
    void Fails(const char *what, const Bytes &package) {
        Fresh(package);
        Check(what, !Install() && Intact() && !gWhy.empty());
        printf("     %s\n", gWhy.c_str());
    }
} // namespace

int main() {
    if (fs::exists("themes") || fs::exists("fs:")) {
        fs::remove_all("fs:");
        fs::remove_all("themes");
    }
    for (size_t i = 0; i < gStock.size(); i += 7) {
        gStock[i] = uint8_t(i);
    }
    gTheme = gStock;
    gTheme[2000] ^= 9;
    Put("fs:/vol/content/Common/a.bin", gStock);
    Put("fs:/vol/content/Common/b.bin", gStock);
    auto make = [](const std::string &code, const std::string &added, const Bytes &stock) {
        wiiumenu::ps::Report r;
        std::vector<wiiumenu::ps::Entry> e{{"content/Common/a.bin", gTheme, {stock}}};
        if (!added.empty()) {
            e.push_back({"content/Common/new.bin", Text(added), {}});
        }
        return wiiumenu::ps::create("T", code, e, r);
    };
    const Bytes good  = make("page1_hide_right_arrow\n", "version 2", gStock);
    const size_t data = wiiumenu::ps::read_manifest(good).data_start;

    Fresh(good);
    Check("a good package installs", Install());
    Check("the theme's files are made", Get(T / "content/Common/a.bin") == gTheme && Get(T / "content/Common/new.bin") == Text("version 2") && fs::exists(T / "code.txt"));
    Check("the old theme and the package are gone", !fs::exists(T / "content/Common/old.bin") && !fs::exists(T / "T.ps") && !fs::exists("themes/T.replaced") && !fs::exists("themes/T.building"));
    Check("the volume and the patch are kept", Get(T / "Music-Volume.txt") == Text("10 9") && fs::exists(T / "content/Common/b.bin.bps") && !fs::exists(T / "._T.ps"));
    Check("the kept patch applies", ApplyBpsPatches(T.string(), nullptr, &gWhy) && Get(T / "content/Common/b.bin") == gTheme);

    Bytes bad = good;
    bad[data + 8] ^= 4;
    Fails("a damaged patch: nothing lost", bad);
    bad = good;
    bad[bad.size() - 2] ^= 1;
    Fails("a damaged added file: nothing lost", bad);
    Fails("a package cut short: nothing lost", Bytes(good.begin(), good.end() - 3));
    Fails("a package cut in its manifest: nothing lost", Bytes(good.begin(), good.begin() + 40));
    Put("fs:/vol/content/Common/a.bin", Text("another Menu"));
    Fails("a package for another Menu: nothing lost", make("", "", gStock));
    Fails("the same with a code.txt in it: nothing lost", make("page1_hide_right_arrow\n", "", gStock));
    fs::remove("fs:/vol/content/Common/a.bin");
    fs::create_directories("fs:/vol/content/Common/a.bin/x"); // there, but can't be read as a file
    Fails("a stock file that can't be read: nothing lost", good);
    fs::remove_all("fs:/vol/content/Common/a.bin");
    Put("fs:/vol/content/Common/a.bin", gStock);
    Fresh(good);
    fs::permissions(T / "Content", fs::perms::none);
    const bool installed = Install();
    fs::permissions(T / "Content", fs::perms::owner_all);
    Check("a folder that can't be read: nothing lost", !installed && Intact());

    // several packages in the folder
    Fresh(make("", "version 1", gStock));
    Put(T / "T (1).ps", good);
    Age(T / "T.ps", 48);
    Check("the newest package is installed", Start() && Get(T / "content/Common/new.bin") == Text("version 2"));
    Check("the older one is set aside", Get(T / "T.ps.old") == make("", "version 1", gStock) && FindPackages(kThemes, "T").empty());
    Put(T / "T.ps", make("", "version 3", gStock));
    Check("the next update keeps it", Start() && fs::exists(T / "T.ps.old") && Get(T / "content/Common/new.bin") == Text("version 3"));
    Fresh(good);
    Put(T / "T 2.ps", bad);
    Age(T / "T.ps", 48);
    Check("a damaged newer one doesn't block a good one", Start() && Get(T / "content/Common/new.bin") == Text("version 2") && Get(T / "T 2.ps") == bad);

    // two patches for the same file
    fs::remove_all(kThemes);
    Put("fs:/vol/content/Common/Package/Men.pack", gStock);
    Bytes other = gStock;
    other[10] ^= 1;
    Put(T / "content/Common/Package/Men.pack.bps", wiiumenu::bps::create(gStock, gTheme));
    Put(T / "men.bps", wiiumenu::bps::create(gStock, other));
    Check("content's patch wins over a loose one", ApplyBpsPatches(T.string(), nullptr, &gWhy) && !HasBpsPatches(T.string()) && Get(T / "content/Common/Package/Men.pack") == gTheme && fs::exists(T / "men.bps.old"));

    // the console was turned off while the folders were swapped
    Fresh(good);
    fs::rename(T, "themes/T.replaced");
    RecoverInterruptedPackages(kThemes);
    Check("a theme that was moved aside comes back", Intact());
    fs::rename(T, "themes/T.replaced");
    Put("themes/T.building/x", Text("x"));
    RecoverInterruptedPackages(kThemes);
    Check("the same with a half built one next to it", Intact());

    fs::remove_all("fs:");
    fs::remove_all(kThemes);
    printf("%d failed\n", gFailed);
    return gFailed ? 1 : 0;
}
