// Runs the format library (lib/wiiumenu) on a PC with good and damaged files made here: theme packages, BPS patches,
// Yaz0 and SARC archives, sound archives. A damaged file has to be refused with a FormatError, never crash or pass.
// build: g++ -std=c++20 -O1 -fsanitize=address,undefined -I../lib/wiiumenu/include format_test.cpp ../lib/wiiumenu/src/*.cpp -o format_test
// run:   ./format_test
#include "wiiumenu/bfsar.hpp"
#include "wiiumenu/bfstm.hpp"
#include "wiiumenu/bps.hpp"
#include "wiiumenu/json.hpp"
#include "wiiumenu/ps.hpp"
#include "wiiumenu/sarc.hpp"
#include "wiiumenu/yaz0.hpp"
#include <algorithm>
#include <cstdio>
#include <functional>
#include <string>

using namespace wiiumenu;

namespace {
    int gFailed = 0, gRun = 0;

    void Check(const std::string &what, bool ok) {
        gRun++;
        if (!ok) {
            printf("FAIL %s\n", what.c_str());
            gFailed++;
        }
    }

    bool Refused(const std::function<void()> &f) {
        try {
            f();
        } catch (const FormatError &) {
            return true;
        } catch (const std::exception &e) {
            printf("  not a FormatError: %s\n", e.what());
        }
        return false;
    }

    // never anything but a result or a FormatError, whatever is cut off or changed
    void Damage(const std::string &what, const Bytes &good, const std::function<void(const Bytes &)> &read) {
        int other     = 0;
        auto attempt  = [&](const Bytes &b) {
            try {
                read(b);
            } catch (const FormatError &) {
            } catch (const std::out_of_range &) { // a missing block
            } catch (const std::exception &e) {
                if (!other++) {
                    printf("  %s: %s\n", what.c_str(), e.what());
                }
            }
        };
        const size_t step = std::max<size_t>(1, good.size() / 400);
        for (size_t n = 0; n < good.size(); n += step) {
            attempt(Bytes(good.begin(), good.begin() + std::ptrdiff_t(n)));
        }
        for (size_t i = 0; i < std::min<size_t>(good.size(), 0x400); i++) {
            for (const uint8_t v : {0x00, 0x7F, 0xFF}) {
                Bytes b = good;
                b[i]    = v;
                attempt(b);
            }
        }
        Check(what + ": damaged copies are read or refused", other == 0);
    }

    Bytes Text(const std::string &s) {
        return Bytes(s.begin(), s.end());
    }

    Bytes Noise(size_t n, uint32_t seed) {
        Bytes b(n);
        for (auto &c : b) {
            seed = seed * 1664525 + 1013904223;
            c    = uint8_t(seed >> 24);
        }
        return b;
    }

    Bytes Archive(const Bytes &a, const Bytes &b) {
        sarc::Archive s;
        s.files.push_back({"blyt/Main.bflyt", a, 0});
        s.files.push_back({"timg/Picture.bin", b, 0});
        return s.write();
    }

    // a sound archive with one file of 0x20 bytes in FILE and nothing else; `size`: what its entry says
    Bytes SoundArchive(uint32_t size) {
        Bytes info(8 + 64, 0);
        auto put16 = [](Bytes &b, size_t at, uint32_t v) {
            b[at]     = uint8_t(v >> 8);
            b[at + 1] = uint8_t(v);
        };
        auto put32 = [&](Bytes &b, size_t at, uint32_t v) {
            put16(b, at, v >> 16);
            put16(b, at + 2, v & 0xFFFF);
        };
        const uint16_t types[8] = {0x2100, 0x2101, 0x2102, 0x2103, 0x2105, 0x2106, 0x220B, 0x2104};
        for (size_t k = 0; k < 8; k++) {
            const size_t at = info.size();
            put16(info, 8 + 8 * k, types[k]);
            put32(info, 8 + 8 * k + 4, uint32_t(at - 8));
            if (types[k] == 0x2106) { // one file: table, entry, place in FILE
                info.resize(at + 12 + 12 + 12, 0);
                put32(info, at, 1);
                put16(info, at + 4, 0x220A);
                put32(info, at + 8, 12);
                put16(info, at + 12, 0x220C);
                put32(info, at + 16, 12);
                put32(info, at + 24 + 4, 0);
                put32(info, at + 24 + 8, size);
            } else {
                info.resize(at + (types[k] == 0x220B ? 16 : 4), 0);
            }
        }
        Bytes strg(8 + 16 + 4, 0);
        put32(strg, 8 + 4, 16);
        Bytes file(8 + 0x20, 0);
        Bytes out(0x40, 0);
        const char magic[] = "FSAR";
        std::copy(magic, magic + 4, out.begin());
        put16(out, 4, 0xFEFF);
        put16(out, 6, 0x40);
        put16(out, 0x10, 3);
        size_t at = 0x40, i = 0;
        for (const auto &[type, block] : {std::pair<uint16_t, const Bytes &>{0x2000, strg}, {0x2001, info}, {0x2002, file}}) {
            put16(out, 0x14 + 12 * i, type);
            put32(out, 0x18 + 12 * i, uint32_t(at));
            put32(out, 0x1C + 12 * i, uint32_t(block.size()));
            at += block.size();
            i++;
        }
        for (const Bytes *b : {&strg, &info, &file}) {
            out.insert(out.end(), b->begin(), b->end());
        }
        put32(out, 0x0C, uint32_t(out.size()));
        return out;
    }

    void Bps() {
        const Bytes a = Noise(5000, 1);
        Bytes b       = a;
        b.insert(b.begin() + 1000, 50, uint8_t(7));
        b[3000] ^= 1;
        const Bytes p = bps::create(a, b);
        Check("bps: makes the target", bps::apply(p, a) == b);
        Check("bps: another source is refused", Refused([&] { bps::apply(p, b); }));
        Bytes bad = p;
        bad[bad.size() / 2] ^= 0x10;
        Check("bps: a changed patch is refused", Refused([&] { bps::apply(bad, a); }));
        Damage("bps", p, [&](const Bytes &x) { bps::apply(x, a); });
        // a right checksum on a patch that asks for a huge file
        Bytes huge{'B', 'P', 'S', '1', 0x80, 0x00, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0xFF, 0x80};
        huge.resize(huge.size() + 8, 0);
        const uint32_t c = bps::crc32(huge);
        for (int i = 0; i < 4; i++) {
            huge.push_back(uint8_t(c >> (8 * i)));
        }
        Check("bps: a huge target size is refused", Refused([&] { bps::apply(huge, Bytes()); }));
    }

    void Archives() {
        const Bytes raw = Archive(Noise(300, 2), Bytes(4000, 9));
        Check("sarc: same bytes again", sarc::Archive::parse(raw).write() == raw);
        Damage("sarc", raw, [](const Bytes &x) { sarc::Archive::parse(x); });
        // an entry without a name keeps its hash
        sarc::Archive s;
        s.files.push_back({"_unnamed/0badcafe", Noise(64, 3), 0x100});
        s.files.push_back({"a.bin", Noise(64, 4), 0x100});
        const Bytes un           = s.write();
        const sarc::Archive back = sarc::Archive::parse(un);
        Check("sarc: unnamed entry", back.get("_unnamed/0badcafe") && back.get("a.bin") && back.write() == un);

        const Bytes y = yaz0::compress(raw);
        Check("yaz0: same bytes again", yaz0::decompress(y) == raw);
        Damage("yaz0", y, [](const Bytes &x) { yaz0::decompress(x); });
        Bytes big = y;
        std::fill(big.begin() + 4, big.begin() + 8, uint8_t(0xFF));
        Check("yaz0: a huge size is refused", Refused([&] { yaz0::decompress(big); }) && Refused([&] { yaz0::Stream{big}; }));

        Check("json: deep nesting is refused", Refused([] { json::parse(std::string(100000, '[')); }));
    }

    // the package's nodes rebuilt like the plugin does: how many are made, skipped and damaged
    struct Result {
        int made = 0, skipped = 0, damaged = 0;
        Bytes last;
    };
    Result Rebuild(const Bytes &pkg, const Bytes *stock) {
        const ps::Manifest m       = ps::read_manifest(pkg);
        const ps::BlobReader blobs = [&](uint64_t off, uint64_t size) {
            if (m.data_start + off + size > pkg.size()) {
                throw FormatError("cannot read the package");
            }
            return Bytes(pkg.begin() + std::ptrdiff_t(m.data_start + off), pkg.begin() + std::ptrdiff_t(m.data_start + off + size));
        };
        Result r;
        for (const auto &node : m.doc.at("files").array()) {
            std::string why;
            try {
                if (auto out = ps::rebuild(node, blobs, stock, &why)) {
                    r.made++;
                    r.last = *out;
                } else {
                    r.skipped++;
                }
            } catch (const FormatError &) {
                r.damaged++;
            }
        }
        return r;
    }

    Bytes Package(const std::string &manifest) {
        Bytes b = Text("PSPK");
        put_u32(b, ps::kVersion, true);
        put_u32(b, uint32_t(manifest.size()), true);
        b.insert(b.end(), manifest.begin(), manifest.end());
        return b;
    }

    void Packages() {
        const Bytes pic = Noise(3000, 5);
        Bytes changed   = pic;
        changed[1500] ^= 0x55;
        const Bytes layout = Noise(400, 6);
        for (const bool yaz : {false, true}) {
            const std::string kind = yaz ? "ps (Yaz0 archive)" : "ps (archive)";
            auto pack              = [&](const Bytes &x) { return yaz ? yaz0::compress(x, 0x2000) : x; };
            const Bytes stock = pack(Archive(layout, pic)), theme = pack(Archive(layout, changed));
            ps::Report rep;
            const Bytes pkg = ps::create("Test", "", {{"content/Common/Package/Men.pack", theme, {stock}}}, rep);
            const Result ok = Rebuild(pkg, &stock);
            Check(kind + ": makes the theme's file", ok.made == 1 && ps::same_content(ok.last, theme));
            Check(kind + ": no stock file is a skip", Rebuild(pkg, nullptr).skipped == 1);
            Check(kind + ": another stock file is a skip", Rebuild(pkg, &theme).skipped == 1);
            // every byte of the data area matters: damage is an error, never a skip (a skipped file counts as done)
            const size_t data = ps::read_manifest(pkg).data_start;
            bool all          = pkg.size() > data;
            for (size_t i = data; i < pkg.size(); i++) {
                Bytes bad = pkg;
                bad[i] ^= 0x20;
                all = all && Rebuild(bad, &stock).damaged == 1;
            }
            Check(kind + ": a changed byte is an error, not a skip", all);
            Check(kind + ": a package cut short is an error", Rebuild(Bytes(pkg.begin(), pkg.end() - 1), &stock).damaged == 1);
            Damage(kind, pkg, [&](const Bytes &x) { Rebuild(x, &stock); });
        }
        {   // files the theme adds: a whole file, and one inside an archive
            sarc::Archive more = sarc::Archive::parse(Archive(layout, pic));
            more.files.push_back({"timg/New.bin", Noise(900, 7), 0});
            const Bytes stock = Archive(layout, pic), theme = more.write();
            ps::Report rep;
            const Bytes pkg = ps::create("Test", "", {{"content/song.bin", Noise(2000, 8), {}}, {"content/a.pack", theme, {stock}}}, rep);
            const size_t data = ps::read_manifest(pkg).data_start;
            Check("ps (added files): makes both", Rebuild(pkg, &stock).made == 2);
            bool all = pkg.size() > data;
            for (size_t i = data; i < pkg.size(); i++) {
                Bytes bad = pkg;
                bad[i] ^= 0x20;
                all = all && Rebuild(bad, &stock).damaged == 1;
            }
            Check("ps (added files): a changed byte is an error", all);
            // a package from before the checksum: the same one with the field renamed
            std::string old(pkg.begin(), pkg.end());
            for (size_t at; (at = old.find("\"crc\"")) != std::string::npos;) {
                old.replace(at, 5, "\"old\"");
            }
            Check("ps (added files): a package without checksums still works", Rebuild(Text(old), &stock).made == 2);
        }
        for (const char *path : {"../x", "content/../../x", "/content/x", "content//x", "content/..", "titles/a\\\\b", "other/x", "content/c:x"}) {
            const Bytes p = Package(std::string(R"({"files": [{"path": ")") + path + R"(", "op": "add", "data": [0, 0]}]})");
            Check(std::string("ps: path refused: ") + path, Refused([&] { ps::read_manifest(p); }));
        }
        Check("ps: a package with a bad path isn't made", Refused([] {
                  ps::Report rep;
                  ps::create("Test", "", {{"content/a:b.bin", Noise(10, 9), {}}}, rep);
              }));
        Check("ps: a normal path", !Refused([] {
                  ps::read_manifest(Package(R"({"files": [{"path": "content/Common/a..b/x.bin", "op": "add", "data": [0, 0]}]})"));
              }));
        for (const char *range : {"[-1, 4]", "[0, -4]", "[2147483647, 1]", "[0, 4294967296]", "[1]"}) {
            const json::Value node = json::parse(std::string(R"({"data": )") + range + "}");
            Check(std::string("ps: data reference refused: ") + range, Refused([&] { ps::blob_range(node); }));
        }
        Check("ps: region of a title", ps::region_of("titles/00050010/10040200/x/y") == "EUR" && ps::region_of("titles/0005001010040200/xx/y").empty());
    }

    void Sound() {
        const Bytes sar = SoundArchive(0x20);
        const auto a    = bfsar::read(sar);
        Check("bfsar: one file", a.files.size() == 1 && a.files[0].offset && a.files[0].size == 0x20);
        Check("bfsar: a file past the end is refused", Refused([] { bfsar::read(SoundArchive(0x21)); }));
        Check("bfsar: a size that wraps is refused", Refused([] { bfsar::read(SoundArchive(0xFFFFFFF0)); }));
        Check("bfsar: cut off", Refused([&] { bfsar::read(Bytes(sar.begin(), sar.end() - 1)); }));
        Damage("bfsar", sar, [](const Bytes &x) { bfsar::read(x); });

        std::vector<std::int16_t> pcm(14 * 100 + 5);
        for (size_t i = 0; i < pcm.size(); i++) {
            pcm[i] = std::int16_t((i * 400) % 20000);
        }
        const auto ch = bfstm::encode_adpcm(pcm, 0, 0x3800);
        Check("dsp-adpcm: decodes", bfstm::decode_adpcm(ch.data, ch.coefs, pcm.size()).size() == pcm.size());
        Check("dsp-adpcm: too little data is refused", Refused([&] { bfstm::decode_adpcm(ByteView(ch.data).subspan(8), ch.coefs, pcm.size()); }));
        Check("wav: a cut format chunk is refused", Refused([] {
                  bfstm::read_wav(Text(std::string("RIFF\x20\0\0\0WAVEfmt \x10\0\0\0\x01\0", 22)));
              }));
    }
} // namespace

int main() {
    Bps();
    Archives();
    Packages();
    Sound();
    printf("%d checks, %d failed\n", gRun, gFailed);
    return gFailed ? 1 : 0;
}
