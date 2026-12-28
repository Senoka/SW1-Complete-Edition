// Samurai Warriors saves from PCSX2 and from real memory cards (card_import.hpp). Sources are only ever read.
//
// The layouts were written down from public descriptions: the card's file system from Ross Ridge's "PlayStation 2 Memory Card File System", the packed saves from
// what mymc and mymc+ read. The code is this project's.
#include "ps2/card_import.hpp"

#include "ps2/os.hpp"
#include "ps2/system.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>
#endif

namespace ps2::iop::sio2 {
void page_ecc(const std::uint8_t *data, std::uint8_t *spare);
}

namespace ps2::card_import {
namespace fs = std::filesystem;
namespace {

using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;

constexpr std::string_view kOriginal = "BASLUS-20878", kLegends = "BASLUS-21080";
constexpr std::size_t kOriginalBytes = 182272, kLegendsBytes = 116736;
constexpr u32 kEnd = 0xFFFFFFFFu, kFree = 0x7FFFFFFFu, kInUse = 0x80000000u;
constexpr u16 kIsFolder = 0x20, kIsThere = 0x8000;

u16 get16(const u8 *p) { return static_cast<u16>(p[0] | p[1] << 8); }
u32 get32(const u8 *p) { return static_cast<u32>(get16(p)) | static_cast<u32>(get16(p + 2)) << 16; }
void put16(u8 *p, u32 v) { p[0] = static_cast<u8>(v), p[1] = static_cast<u8>(v >> 8); }
void put32(u8 *p, u32 v) { put16(p, v), put16(p + 2, v >> 16); }
std::string text_at(const u8 *p, std::size_t most) { return {reinterpret_cast<const char *>(p), static_cast<std::size_t>(std::find(p, p + most, u8{0}) - p)}; }
bool starts(const std::string &s, std::string_view with) { return s.compare(0, with.size(), with) == 0; }
std::string lower(std::string s) {
    for (char &c : s) c = c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
    return s;
}

// ---- time
void card_time(std::time_t t, u8 out[8]) {
    t += 9 * 3600;
    std::tm d{};
#ifdef _WIN32
    if (gmtime_s(&d, &t)) return;
#else
    if (!gmtime_r(&t, &d)) return;
#endif
    out[0] = 0, out[1] = static_cast<u8>(d.tm_sec), out[2] = static_cast<u8>(d.tm_min), out[3] = static_cast<u8>(d.tm_hour), out[4] = static_cast<u8>(d.tm_mday), out[5] = static_cast<u8>(d.tm_mon + 1);
    put16(out + 6, static_cast<u32>(d.tm_year + 1900));
}
std::time_t time_of(const fs::path &p) {
    std::error_code error;
    const auto t = fs::last_write_time(p, error);
    if (error) return std::time(nullptr);
    return std::time(nullptr) + std::chrono::duration_cast<std::chrono::seconds>(t - fs::file_time_type::clock::now()).count();
}
std::time_t time_from(const u8 t[8]) {
    std::tm d{};
    d.tm_sec = t[1], d.tm_min = t[2], d.tm_hour = t[3], d.tm_mday = t[4], d.tm_mon = t[5] - 1, d.tm_year = get16(t + 6) - 1900;
    if (d.tm_year < 100 || d.tm_mon < 0 || d.tm_mon > 11 || !d.tm_mday || d.tm_mday > 31) return 0;
#ifdef _WIN32
    const std::time_t at = _mkgmtime(&d);
#else
    const std::time_t at = timegm(&d);
#endif
    return at < 0 ? 0 : at - 9 * 3600;
}
std::string date_text(std::time_t t) {
    if (!t) return "";
    std::tm d{};
#ifdef _WIN32
    if (localtime_s(&d, &t)) return "";
#else
    localtime_r(&t, &d);
#endif
    static const char *const kMonths[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    char b[32];
    std::snprintf(b, sizeof b, "%d %s %d", d.tm_mday, kMonths[d.tm_mon], d.tm_year + 1900);
    return b;
}

// ---- a card as one file: 512 bytes a page, two pages a cluster; with 16 bytes more a page when its check bytes are in it
constexpr std::string_view kCardMagic = "Sony PS2 Memory Card Format ";

class CardReader {
public:
    explicit CardReader(const Bytes &b) : b_(b) {}
    bool open() {
        if (b_.size() < 512 || std::memcmp(b_.data(), kCardMagic.data(), kCardMagic.size()) != 0) return false;
        page_ = get16(&b_[40]), pages_ = get16(&b_[42]);
        clusters_ = get32(&b_[48]), first_ = get32(&b_[52]), root_ = get32(&b_[60]);
        if (page_ != 512 || !pages_ || pages_ > 16 || !clusters_ || clusters_ > 1u << 22) return false;
        const std::size_t all = static_cast<std::size_t>(clusters_) * pages_;
        stride_ = b_.size() >= all * 528 ? 528 : 512;
        if (b_.size() < all * 512) stride_ = b_.size() % 528 == 0 && b_.size() % 512 ? 528 : 512;  // (cut short: what there is)
        return true;
    }
    std::vector<Save> saves() const {
        std::vector<Save> out;
        const Bytes root = chain(root_, 1u << 20);
        const std::size_t count = root.size() < 512 ? 0 : std::min<std::size_t>(get32(&root[4]), root.size() / 512);
        for (std::size_t i = 2; i < count; ++i) {
            const u8 *e = &root[i * 512];
            const std::string name = text_at(e + 64, 32);
            if (!(get16(e) & kIsThere) || !(get16(e) & kIsFolder) || game_of(name) == Game::none) continue;
            Save s;
            s.folder = name, s.mode = get16(e);
            std::memcpy(s.made, e + 8, 8), std::memcpy(s.changed, e + 24, 8);
            const Bytes inside = chain(get32(e + 16), 1u << 16);
            const std::size_t files = std::min<std::size_t>(get32(e + 4), inside.size() / 512);
            for (std::size_t k = 2; k < files; ++k) {
                const u8 *f = &inside[k * 512];
                if (!(get16(f) & kIsThere) || get16(f) & kIsFolder) continue;
                File file;
                file.name = text_at(f + 64, 32), file.mode = get16(f);
                std::memcpy(file.made, f + 8, 8), std::memcpy(file.changed, f + 24, 8);
                const u32 bytes = get32(f + 4);
                if (bytes > 8u << 20) continue;
                if (bytes) file.data = chain(get32(f + 16), bytes);
                if (file.data.size() < bytes) continue;  // (cut short, or its chain is broken)
                file.data.resize(bytes);
                s.files.push_back(std::move(file));
            }
            out.push_back(std::move(s));
        }
        return out;
    }

private:
    Bytes cluster(u32 n) const {
        Bytes out(static_cast<std::size_t>(pages_) * 512, 0xFF);
        for (u32 i = 0; i < pages_; ++i) {
            const std::size_t at = (static_cast<std::size_t>(n) * pages_ + i) * stride_;
            if (at + 512 <= b_.size()) std::memcpy(&out[i * 512], &b_[at], 512);
        }
        return out;
    }
    u32 next(u32 n) const {
        const u32 per = pages_ * 128;  // numbers in a cluster
        const u32 list = n / per / per;
        if (list >= 32) return kEnd;
        const u32 lists = get32(&b_[80 + 4 * list]);
        if (!lists || lists >= clusters_) return kEnd;
        const u32 table = get32(&cluster(lists)[4 * (n / per % per)]);
        return table >= clusters_ ? kEnd : get32(&cluster(table)[4 * (n % per)]);
    }
    Bytes chain(u32 n, std::size_t most) const {
        Bytes out;
        std::vector<bool> been(clusters_);
        while (n < clusters_ && out.size() < most) {
            if (been[n]) return {};  // it runs in a circle: a damaged card
            been[n] = true;
            const Bytes c = cluster(n + first_);
            out.insert(out.end(), c.begin(), c.end());
            const u32 then = next(n);
            if (then == kEnd || !(then & kInUse)) break;
            n = then & kFree;
        }
        return out;
    }
    const Bytes &b_;
    u32 page_ = 0, pages_ = 0, clusters_ = 0, first_ = 0, root_ = 0;
    std::size_t stride_ = 512;
};

// ---- the game's own card: 8 MB with the check bytes, as the game's card driver keeps it
class CardWriter {
public:
    explicit CardWriter(Bytes &b) : b_(b) {}
    bool ready() {
        if (b_.size() != kPages * 528) return false;
        const u8 *s = b_.data();
        if (std::memcmp(s, kCardMagic.data(), kCardMagic.size()) != 0) {
            if (!std::all_of(b_.begin(), b_.begin() + 512, [](u8 v) { return v == 0xFF; })) return false;  // something else is on it: not ours to format
            format();
        }
        first_ = get32(s + 52), last_ = get32(s + 56), root_ = get32(s + 60), lists_ = get32(s + 80);
        if (get16(s + 40) != 512 || get16(s + 42) != 2 || get32(s + 48) != kPages / 2 || first_ >= 200 || last_ > kPages / 2 - first_ || lists_ >= kPages / 2 || root_ >= last_) return false;
        // the first folder: itself in front, and a chain as long as it says
        const Entry top = entry(root_, 0);
        const u32 n = get32(top.data() + 4);
        if ((get16(top.data()) & (kIsThere | kIsFolder)) != (kIsThere | kIsFolder) || text_at(top.data() + 64, 32) != "." || n < 2 || n > 1000) return false;
        u32 at = root_;
        for (u32 k = 1; k < (n + 1) / 2; ++k) {
            const u32 then = next(at);
            if (then == kEnd || !(then & kInUse) || (then & kFree) >= last_) return false;
            at = then & kFree;
        }
        return next(at) == kEnd;
    }
    std::vector<std::string> folders() {
        std::vector<std::string> out;
        for (u32 i = 2, n = count(); i < n; ++i)
            if (Entry e = entry(root_, i); get16(e.data()) & kIsThere) out.push_back(text_at(e.data() + 64, 32));
        return out;
    }
    void remove(const std::string &folder) {
        for (u32 i = 2, n = count(); i < n; ++i) {
            Entry e = entry(root_, i);
            if (!(get16(e.data()) & kIsThere) || text_at(e.data() + 64, 32) != folder) continue;
            const u32 inside = get32(e.data() + 16);
            for (u32 k = 2, files = std::min<u32>(get32(e.data() + 4), 1000); k < files; ++k) {
                Entry f = entry(inside, k);
                if (get16(f.data()) & kIsThere && get32(f.data() + 4)) free_chain(get32(f.data() + 16));
                put16(f.data(), get16(f.data()) & ~u32{kIsThere});
                put_entry(inside, k, f);
            }
            free_chain(inside);
            put16(e.data(), get16(e.data()) & ~u32{kIsThere});
            put_entry(root_, i, e);
        }
    }
    bool add(const Save &s) {
        const u32 entries = static_cast<u32>(s.files.size()) + 2;
        u32 want = (entries + 1) / 2 + 1;
        for (const File &f : s.files) want += static_cast<u32>((f.data.size() + 1023) / 1024);
        if (free_clusters() < want) return false;
        // its place in the card's first folder: one that is no longer used, or a new one at the end
        const u32 old = count();
        u32 at = 2;
        while (at < old && get16(entry(root_, at).data()) & kIsThere) ++at;
        if (at == old && at % 2 == 0) append_cluster(root_);
        const u32 inside = put_chain(Bytes(static_cast<std::size_t>(entries + 1) / 2 * 1024, 0xFF));
        Entry self = make(".", 0x8427, 0, 0, s.made, s.changed), up = make("..", 0x8427, 0, 0, s.made, s.changed);
        put32(self.data() + 20, at);
        put_entry(inside, 0, self), put_entry(inside, 1, up);
        u32 k = 2;
        for (const File &f : s.files) put_entry(inside, k++, make(f.name, f.mode, static_cast<u32>(f.data.size()), f.data.empty() ? kEnd : put_chain(f.data), f.made, f.changed));
        put_entry(root_, at, make(s.folder, s.mode, entries, inside, s.made, s.changed));
        if (at == old) {
            Entry top = entry(root_, 0);
            put32(top.data() + 4, old + 1);
            put_entry(root_, 0, top);
        }
        return true;
    }

private:
    static constexpr u32 kPages = 0x4000;
    using Entry = std::array<u8, 512>;

    u8 *page(u32 n) { return &b_[static_cast<std::size_t>(n) * 528]; }
    void put_page(u32 n, const u8 *data) {
        std::memcpy(page(n), data, 512);
        iop::sio2::page_ecc(page(n), page(n) + 512);
    }
    void put_cluster(u32 n, const u8 *data) { put_page(2 * n, data), put_page(2 * n + 1, data + 512); }

    void format() {
        std::fill(b_.begin(), b_.end(), u8{0xFF});
        std::array<u8, 1024> c{};
        std::memcpy(c.data(), "Sony PS2 Memory Card Format 1.2.0.0", 35);
        u8 *s = c.data();
        put16(s + 40, 512), put16(s + 42, 2), put16(s + 44, 16), put16(s + 46, 0xFF00);
        put32(s + 48, kPages / 2), put32(s + 52, 41), put32(s + 56, 8135), put32(s + 60, 0), put32(s + 64, 1023), put32(s + 68, 1022);
        put32(s + 80, 8);
        std::memset(s + 208, 0xFF, 128);  // no bad blocks
        s[336] = 2, s[337] = 0x2B;
        put32(s + 340, 1024), put32(s + 344, 256), put32(s + 348, 8), put32(s + 352, kEnd), put32(s + 368, 8001), put32(s + 380, kEnd);
        std::memset(s + 388, 0xFF, 124);
        put_page(0, s);
        for (u32 i = 0; i < 256; ++i) put32(&c[4 * i], i < 32 ? 9 + i : kEnd);
        put_cluster(8, c.data());
        for (u32 t = 0; t < 32; ++t) {
            for (u32 i = 0; i < 256; ++i) put32(&c[4 * i], t * 256 + i < 8135 ? kFree : kEnd);
            if (!t) put32(c.data(), kEnd);  // the first folder's own
            put_cluster(9 + t, c.data());
        }
        u8 now[8];
        card_time(std::time(nullptr), now);
        const Entry self = make(".", 0x8427, 2, 0, now, now), up = make("..", 0xA426, 0, 0, now, now);
        std::memcpy(c.data(), self.data(), 512), std::memcpy(&c[512], up.data(), 512);
        put_cluster(41, c.data());
    }

    static Entry make(const std::string &name, u16 mode, u32 bytes, u32 first, const u8 *made, const u8 *changed) {
        Entry e{};
        put16(e.data(), mode), put32(e.data() + 4, bytes), put32(e.data() + 16, first);
        std::memcpy(e.data() + 8, made, 8), std::memcpy(e.data() + 24, changed, 8);
        std::memcpy(e.data() + 64, name.data(), std::min<std::size_t>(name.size(), 31));
        return e;
    }
    // where the number of a cluster of the chains is: which page, and the byte in it
    u8 *link(u32 n, u32 &in) {
        if (n >= kPages / 2) return nullptr;
        const u32 table = get32(page(2 * lists_ + n / 256 / 128) + 4 * (n / 256 % 128));
        in = 2 * table + n % 256 / 128;
        return in < kPages ? page(in) + 4 * (n % 128) : nullptr;
    }
    u32 next(u32 n) {
        u32 in = 0;
        const u8 *p = link(n, in);
        return p ? get32(p) : kEnd;
    }
    void set_next(u32 n, u32 value) {
        u32 in = 0;
        u8 *p = link(n, in);
        if (!p) return;
        put32(p, value);
        iop::sio2::page_ecc(page(in), page(in) + 512);
    }
    u32 free_clusters() {
        u32 n = 0;
        for (u32 i = 0; i < last_; ++i) n += !(next(i) & kInUse);
        return n;
    }
    u32 take() {  // (add() counted them before)
        for (u32 i = 0; i < last_; ++i)
            if (!(next(i) & kInUse)) {
                set_next(i, kEnd);
                return i;
            }
        return 0;
    }
    u32 put_chain(const Bytes &data) {
        u32 first = kEnd, before = kEnd;
        std::array<u8, 1024> c{};
        for (std::size_t at = 0; at < data.size(); at += 1024) {
            const std::size_t n = std::min<std::size_t>(1024, data.size() - at);
            c.fill(0);
            std::memcpy(c.data(), &data[at], n);
            const u32 here = take();
            put_cluster(first_ + here, c.data());
            if (before == kEnd) first = here;
            else set_next(before, kInUse | here);
            before = here;
        }
        return first;
    }
    void free_chain(u32 n) {
        for (u32 steps = 0; steps < last_ && n < last_; ++steps) {
            const u32 then = next(n);
            set_next(n, kFree);
            if (then == kEnd || !(then & kInUse)) break;
            n = then & kFree;
        }
    }
    void append_cluster(u32 chain) {
        u32 end = chain;
        for (u32 steps = 0; steps < last_ && next(end) != kEnd; ++steps) end = next(end) & kFree;
        const u32 more = take();
        const std::array<u8, 1024> empty = [] { std::array<u8, 1024> a; a.fill(0xFF); return a; }();
        put_cluster(first_ + more, empty.data());
        set_next(end, kInUse | more);
    }
    u32 count() { return std::min<u32>(get32(entry(root_, 0).data() + 4), 1000); }
    u32 page_of(u32 chain, u32 i) {
        for (u32 k = 0; k < i / 2; ++k) {
            const u32 then = next(chain);
            if (then == kEnd) return 0;
            chain = then & kFree;
        }
        const u32 p = 2 * (first_ + chain) + i % 2;
        return p < kPages ? p : 0;
    }
    Entry entry(u32 chain, u32 i) {
        Entry e{};
        if (const u32 p = page_of(chain, i)) std::memcpy(e.data(), page(p), 512);
        return e;
    }
    void put_entry(u32 chain, u32 i, const Entry &e) {
        if (const u32 p = page_of(chain, i)) put_page(p, e.data());
    }
    Bytes &b_;
    u32 first_ = 0, last_ = 0, root_ = 0, lists_ = 0;
};

// ---- the other kinds
// .max: Haruhiko Okumura's LZARI, public since 1989 (an arithmetic coder over letters and lengths, and one over places).
class Lzari {
public:
    explicit Lzari(const u8 *from, std::size_t bytes) : p_(from), left_(bytes * 8) {
        for (int s = kLetters; s >= 1; --s) letter_[s] = s - 1, symbol_[s - 1] = s, often_[s] = 1, sum_[s - 1] = sum_[s] + 1;
        for (int i = kRing; i >= 1; --i) places_[i - 1] = places_[i] + 10000 / static_cast<u32>(i + 200);
        for (int i = 0; i < 17; ++i) value_ = 2 * value_ + bit();
    }
    Bytes unpack(std::size_t bytes) {
        Bytes out;
        out.reserve(bytes);
        std::vector<u8> ring(kRing, 0x20);
        int r = kRing - 60;
        while (out.size() < bytes && over_ < 64) {
            const int c = letter();
            if (c < 256) {
                out.push_back(ring[static_cast<std::size_t>(r)] = static_cast<u8>(c));
                r = (r + 1) & (kRing - 1);
                continue;
            }
            const int from = (r - place() - 1) & (kRing - 1), n = c - 253;
            for (int k = 0; k < n && out.size() < bytes; ++k) {
                out.push_back(ring[static_cast<std::size_t>(r)] = ring[static_cast<std::size_t>((from + k) & (kRing - 1))]);
                r = (r + 1) & (kRing - 1);
            }
        }
        return out;
    }

private:
    static constexpr int kRing = 4096, kLetters = 256 + 60 - 2;
    static constexpr u32 kQuarter = 1u << 15;
    u32 bit() {
        if (at_ >= left_) {
            ++over_;
            return 0;
        }
        const u32 v = p_[at_ / 8] >> (7 - at_ % 8) & 1u;
        ++at_;
        return v;
    }
    void narrow(u32 from, u32 to, u32 all) {
        const u32 range = high_ - low_;
        high_ = low_ + range * to / all, low_ += range * from / all;
        for (;;) {
            if (low_ >= 2 * kQuarter) value_ -= 2 * kQuarter, low_ -= 2 * kQuarter, high_ -= 2 * kQuarter;
            else if (low_ >= kQuarter && high_ <= 3 * kQuarter) value_ -= kQuarter, low_ -= kQuarter, high_ -= kQuarter;
            else if (high_ > 2 * kQuarter) break;
            low_ += low_, high_ += high_;
            value_ = 2 * value_ + bit();
        }
    }
    int letter() {
        const u32 x = ((value_ - low_ + 1) * sum_[0] - 1) / (high_ - low_);
        int s = 1, j = kLetters;
        while (s < j) {
            const int k = (s + j) / 2;
            if (sum_[k] > x) s = k + 1;
            else j = k;
        }
        narrow(sum_[s], sum_[s - 1], sum_[0]);
        const int c = letter_[s];
        if (sum_[0] >= kQuarter - 1) {
            u32 all = 0;
            for (int i = kLetters; i > 0; --i) sum_[i] = all, all += often_[i] = (often_[i] + 1) >> 1;
            sum_[0] = all;
        }
        int i = s;
        while (often_[i] == often_[i - 1]) --i;
        if (i < s) {
            std::swap(letter_[i], letter_[s]);
            symbol_[letter_[i]] = i, symbol_[letter_[s]] = s;
        }
        ++often_[i];
        while (--i >= 0) ++sum_[i];
        return c;
    }
    int place() {
        const u32 x = ((value_ - low_ + 1) * places_[0] - 1) / (high_ - low_);
        int i = 1, j = kRing;
        while (i < j) {
            const int k = (i + j) / 2;
            if (places_[k] > x) i = k + 1;
            else j = k;
        }
        narrow(places_[i], places_[i - 1], places_[0]);
        return i - 1;
    }
    const u8 *p_;
    std::size_t at_ = 0, left_, over_ = 0;
    u32 low_ = 0, high_ = 4 * kQuarter, value_ = 0;
    int letter_[kLetters + 1] = {}, symbol_[kLetters + 1] = {};
    u32 often_[kLetters + 1] = {}, sum_[kLetters + 1] = {}, places_[kRing + 1] = {};
};

struct Cut {};  // the file ends too early
struct Cursor {
    const Bytes &b;
    std::size_t at = 0;
    const u8 *take(std::size_t n) {
        if (n > b.size() || at > b.size() - n) throw Cut{};
        at += n;
        return b.data() + at - n;
    }
};

bool is_psu(const Bytes &b) {
    return b.size() >= 1536 && get16(&b[0]) & kIsFolder && get16(&b[512]) & kIsFolder && get16(&b[1024]) & kIsFolder && text_at(&b[512 + 64], 8) == "." && text_at(&b[1024 + 64], 8) == ".." && get32(&b[4]) >= 2;
}
Save from_psu(const Bytes &b) {
    Cursor c{b};
    const u8 *top = c.take(1536);
    Save s;
    s.folder = text_at(top + 64, 32), s.mode = get16(top);
    std::memcpy(s.made, top + 8, 8), std::memcpy(s.changed, top + 24, 8);
    for (u32 n = get32(top + 4) - 2; n && s.files.size() < 64; --n) {
        const u8 *e = c.take(512);
        File f;
        f.name = text_at(e + 64, 32), f.mode = get16(e);
        std::memcpy(f.made, e + 8, 8), std::memcpy(f.changed, e + 24, 8);
        const std::size_t bytes = get32(e + 4);
        const u8 *d = c.take(bytes);
        f.data.assign(d, d + bytes);
        c.at = std::min(b.size(), c.at + (0 - bytes) % 1024);  // (a file fills whole clusters)
        s.files.push_back(std::move(f));
    }
    return s;
}

constexpr std::string_view kMax = "Ps2PowerSave", kShark{"\x0d\0\0\0SharkPortSave", 17}, kPsv{"\0VSP", 4};
bool begins(const Bytes &b, std::string_view with) { return b.size() >= with.size() && std::memcmp(b.data(), with.data(), with.size()) == 0; }

Save from_max(const Bytes &b, const u8 now[8]) {
    Cursor c{b};
    const u8 *h = c.take(92);
    Save s;
    s.folder = text_at(h + 16, 32);
    std::memcpy(s.made, now, 8), std::memcpy(s.changed, now, 8);
    const u32 files = get32(h + 84), bytes = get32(h + 88);
    if (bytes > 8u << 20 || files > 64) throw Cut{};
    const Bytes all = Lzari(b.data() + 92, b.size() - 92).unpack(bytes);
    Cursor d{all};
    for (u32 i = 0; i < files; ++i) {
        const u8 *e = d.take(36);
        File f;
        f.name = text_at(e + 4, 32);
        std::memcpy(f.made, now, 8), std::memcpy(f.changed, now, 8);
        const std::size_t n = get32(e);
        const u8 *from = d.take(n);
        f.data.assign(from, from + n);
        d.at = std::min(all.size(), ((d.at + 8 + 15) & ~std::size_t{15}) - 8);
        s.files.push_back(std::move(f));
    }
    return s;
}

Save from_shark(const Bytes &b) {
    Cursor c{b};
    c.take(21);
    for (int i = 0; i < 3; ++i) c.take(get32(c.take(4)));
    c.take(4);
    const auto swapped = [](const u8 *p) { return static_cast<u16>(p[0] << 8 | p[1]); };
    const u8 *h = c.take(98);
    Save s;
    s.folder = text_at(h + 2, 64), s.mode = swapped(h + 78);
    std::memcpy(s.made, h + 82, 8), std::memcpy(s.changed, h + 90, 8);
    u32 files = get32(h + 66);
    c.take(std::max<std::size_t>(get16(h), 98) - 98);
    for (files = files > 2 ? files - 2 : 0; files && s.files.size() < 64; --files) {
        const u8 *e = c.take(98);
        File f;
        f.name = text_at(e + 2, 64), f.mode = swapped(e + 78);
        std::memcpy(f.made, e + 82, 8), std::memcpy(f.changed, e + 90, 8);
        const std::size_t n = get32(e + 66);
        c.take(std::max<std::size_t>(get16(e), 98) - 98);
        const u8 *d = c.take(n);
        f.data.assign(d, d + n);
        s.files.push_back(std::move(f));
    }
    return s;
}

Save from_psv(const Bytes &b) {
    Cursor c{b};
    const u8 *h = c.take(160);
    if (get32(h + 60) != 2) throw Cut{};
    Save s;
    s.folder = text_at(h + 128, 32), s.mode = static_cast<u16>(get32(h + 124));
    std::memcpy(s.made, h + 104, 8), std::memcpy(s.changed, h + 112, 8);
    for (u32 n = get32(h + 100); n && s.files.size() < 64; --n) {
        const u8 *e = c.take(60);
        File f;
        f.name = text_at(e + 24, 32), f.mode = static_cast<u16>(get32(e + 20));
        std::memcpy(f.made, e, 8), std::memcpy(f.changed, e + 8, 8);
        Cursor d{b, get32(e + 56)};
        const std::size_t bytes = get32(e + 16);
        const u8 *from = d.take(bytes);
        f.data.assign(from, from + bytes);
        s.files.push_back(std::move(f));
    }
    return s;
}

bool read_file(const fs::path &p, Bytes &out, std::size_t most) {
    std::error_code error;
    const auto bytes = fs::file_size(p, error);
    if (error || bytes > most) return false;
    std::ifstream in(p, std::ios::binary);
    out.resize(static_cast<std::size_t>(bytes));
    return in && (out.empty() || in.read(reinterpret_cast<char *>(out.data()), static_cast<std::streamsize>(out.size())));
}

// A save as a folder of files, as uLaunchELF copies it to a USB stick and as PCSX2's folder cards keep it.
Save from_folder(const fs::path &p) {
    Save s;
    s.folder = os::utf8(p.filename());
    std::time_t newest = 0;
    std::error_code error;
    for (fs::directory_iterator it(p, error), end; !error && it != end && s.files.size() < 64; it.increment(error)) {
        const std::string name = os::utf8(it->path().filename());
        std::error_code bad;
        if (starts(name, "_pcsx2_") || name.size() > 31 || !fs::is_regular_file(it->path(), bad)) continue;
        File f;
        f.name = name;
        if (!read_file(it->path(), f.data, 8u << 20)) continue;
        const std::time_t t = time_of(it->path());
        card_time(t, f.made), card_time(t, f.changed);
        if (name == s.folder) newest = t;
        s.files.push_back(std::move(f));
    }
    std::sort(s.files.begin(), s.files.end(), [&](const File &a, const File &b) { return std::pair(a.name != s.folder, a.name) < std::pair(b.name != s.folder, b.name); });
    card_time(newest, s.made), card_time(newest, s.changed);
    return s;
}

// The sums the game keeps in its saves, the bytes of three parts each: right behind each part, and all together. A save where they do not fit is "damaged" to it
// (Xtreme Legends 251030; the first game's as Xtreme Legends reads it, 6BC040).
bool sums_fit(Game g, const Bytes &b) {
    struct Part {
        std::size_t from, to;
    };
    static constexpr Part kNew[3] = {{0x14, 0x1350}, {0x1354, 0x2A5C}, {0x2A60, 0x1C660}}, kOld[3] = {{0x112D0, 0x11DA4}, {0x11DA8, 0x12A58}, {0x12A5C, 0x2C65C}};
    u32 all = 0;
    for (const Part &p : g == Game::legends ? kNew : kOld) {
        u32 sum = 0;
        for (std::size_t i = p.from; i < p.to; ++i) sum += b[i];
        if (sum != get32(&b[p.to])) return false;
        all += sum;
    }
    return all == get32(&b[g == Game::legends ? 0x10 : 4]);
}

// Whole, and in the form the game writes: a card takes only that.
bool whole(Save &s) {
    const Game g = game_of(s.folder);
    const File *m = s.main();
    if (g == Game::none || !m || m->data.size() != (g == Game::legends ? kLegendsBytes : kOriginalBytes)) return false;
    if (g == Game::original && get32(m->data.data()) != 1000) return false;  // (the number the game itself asks for)
    if (!sums_fit(g, m->data)) return false;
    s.mode = static_cast<u16>((s.mode & 0x8) | 0x8427);
    std::set<std::string> names;
    for (File &f : s.files) {
        f.mode = static_cast<u16>((f.mode & 0x8) | 0x8497);
        if (f.name.empty() || f.name.size() > 31 || f.name == "." || f.name == ".." || !names.insert(f.name).second) return false;
    }
    return true;
}

}  // namespace

const File *Save::main() const {
    for (const File &f : files)
        if (f.name == folder) return &f;
    return nullptr;
}

Game game_of(const std::string &folder) { return starts(folder, kLegends) ? Game::legends : starts(folder, kOriginal) ? Game::original : Game::none; }

std::vector<Save> read_saves(const std::string &path, std::string &why) {
    std::vector<Save> found;
    const fs::path p = os::path(path);
    std::error_code error;
    why = "No Samurai Warriors save in there.";
    try {
        if (fs::is_directory(p, error)) {
            if (game_of(os::utf8(p.filename())) != Game::none) found.push_back(from_folder(p));
            for (fs::directory_iterator it(p, error), end; !error && it != end; it.increment(error)) {
                std::error_code bad;
                if (game_of(os::utf8(it->path().filename())) != Game::none && fs::is_directory(it->path(), bad)) found.push_back(from_folder(it->path()));
            }
        } else {
            Bytes b(1536, 0);  // its beginning says what it is: a disc image of gigabytes is not read for nothing
            std::ifstream in(p, std::ios::binary);
            if (!in) {
                why = "Windows cannot read that file.";
                return {};
            }
            in.read(reinterpret_cast<char *>(b.data()), static_cast<std::streamsize>(b.size()));
            in.close();
            if (!begins(b, kCardMagic) && !begins(b, kMax) && !begins(b, kShark) && !begins(b, kPsv) && !is_psu(b)) {
                why = "That is no memory card and no save this game can read.";
                return {};
            }
            if (!read_file(p, b, std::size_t{1100} << 20)) {
                why = "Windows cannot read that file.";
                return {};
            }
            u8 now[8];
            card_time(time_of(p), now);
            if (CardReader card(b); card.open()) found = card.saves();
            else if (begins(b, kMax)) found.push_back(from_max(b, now));
            else if (begins(b, kShark)) found.push_back(from_shark(b));
            else if (begins(b, kPsv)) found.push_back(from_psv(b));
            else if (is_psu(b)) found.push_back(from_psu(b));
            else why = "That file is damaged or not complete.";
        }
    } catch (const Cut &) {
        why = "That file is damaged or not complete.";
        return {};
    }
    const std::size_t all = found.size();
    found.erase(std::remove_if(found.begin(), found.end(), [](Save &s) { return !whole(s); }), found.end());
    if (found.empty() && all) why = "The save in there is damaged or not from the American game.";
    if (!found.empty()) why.clear();
    return found;
}

bool put_on_card(Bytes &image, const Save &save, int &place, std::string &why) {
    Bytes b = image;
    CardWriter card(b);
    place = 0;
    if (!card.ready()) {
        why = "This game's memory card cannot be used.";
        return false;
    }
    Save s = save;
    const File *m = s.main();
    const Game g = game_of(s.folder);
    if (!m || g == Game::none) return false;
    CardReader now(b);
    const std::vector<Save> there = now.open() ? now.saves() : std::vector<Save>{};
    for (const Save &t : there)
        if (const File *n = t.main(); n && game_of(t.folder) == g && n->data == m->data) {
            place = g == Game::legends ? t.folder.back() - '0' + 1 : 0;
            why = g == Game::legends ? "This save is on your card already: save " + std::to_string(place) + "." : "";
            if (g == Game::original) return true;  // (there already, and nothing to write: the game can still take it over again)
            return false;
        }
    if (g == Game::legends) {
        const std::vector<std::string> names = card.folders();
        const std::string base = std::string(kLegends) + "-------";
        for (int n = 0; n < 5 && !place; ++n)
            if (std::find(names.begin(), names.end(), base + static_cast<char>('0' + n)) == names.end()) place = n + 1;
        if (!place) {
            why = "All five places on your card are taken.";
            return false;
        }
        const std::string old = s.folder, name = base + static_cast<char>('0' + place - 1);
        for (File &f : s.files) {
            if (f.name == old) f.name = name;
            // the title a console's own menu shows ends with "(SAVE DATA n)", in wide letters
            if (f.name == "icon.sys" && f.data.size() >= 0xC0 + 68)
                for (std::size_t i = 0xC0 + 66; i-- > 0xC0;)
                    if (f.data[i] == 0x82 && f.data[i + 1] >= 0x50 && f.data[i + 1] <= 0x54) {
                        f.data[i + 1] = static_cast<u8>(0x4F + place);
                        break;
                    }
        }
        s.folder = name;
    } else {
        s.folder = std::string(kOriginal) + "XXXXXXXX";
        for (File &f : s.files)
            if (f.name == save.folder) f.name = s.folder;
        card.remove(s.folder);
    }
    if (!card.add(s)) {
        why = "Your card has no room left for it.";
        return false;
    }
    // Read again as from any card: only what is really there, whole, counts as copied (a card may be damaged where nobody has looked).
    CardReader after(b);
    const std::vector<Save> have = after.open() ? after.saves() : std::vector<Save>{};
    const auto same = [](const Save &x, const Save &y) {
        return x.files.size() == y.files.size() && std::equal(x.files.begin(), x.files.end(), y.files.begin(), [](const File &p, const File &q) { return p.name == q.name && p.data == q.data; });
    };
    const auto holds = [&](const Save &x) { return std::any_of(have.begin(), have.end(), [&](const Save &y) { return y.folder == x.folder && same(x, y); }); };
    if (!holds(s) || !std::all_of(there.begin(), there.end(), [&](const Save &t) { return t.folder == s.folder || holds(t); })) {
        why = "This game's memory card is damaged.";
        return false;
    }
    image = std::move(b);
    return true;
}

// ---- looking for them
namespace {

struct Found {
    Save save;
    Row row;
    std::time_t when = 0;
    std::string path;
};
struct Seen {
    fs::file_time_type time{};
    std::uintmax_t bytes = 0;
    std::vector<Save> saves;
};
struct Finder {
    std::mutex lock;
    std::vector<Found> found;
    std::map<std::string, Seen> seen;  // what was read already, by path
    bool running = false, looked = false, again = false, browsing = false, news = false;
    std::chrono::steady_clock::time_point shown{};  // the page, last
    std::string news_text;
    std::size_t news_row = 0;
    int reload = 0;
} &g_find = *new Finder;  // never torn down: its threads may still work as the program ends

std::string shown(const std::string &name, std::size_t most) {  // the game's letters are plain ones
    std::string out;
    for (std::size_t i = 0; i < name.size(); ++i) {
        const auto c = static_cast<u8>(name[i]);
        if (c >= 0x80 && c < 0xC0) continue;  // (the rest of a letter of several bytes)
        out += c < 0x20 || c > 0x7E || c == '%' || c == '\\' ? '-' : name[i];
    }
    if (out.size() > most) out = out.substr(0, most - 2) + "..";
    return out;
}

struct Place {
    std::string path, where;
    int depth;  // folders below it that are looked into
};

bool wanted_ending(const std::string &name) {
    const std::size_t dot = name.rfind('.');
    if (dot == std::string::npos) return false;
    const std::string e = lower(name.substr(dot));
    for (const char *k : {".ps2", ".mcd", ".mc2", ".mcr", ".psu", ".max", ".xps", ".sps", ".psv", ".bin", ".vm2", ".mem"})
        if (e == k) return true;
    return false;
}

void look_at(const std::string &path, const std::string &where, std::vector<Found> &out) {
    std::error_code error;
    const fs::path p = os::path(path);
    const bool folder = fs::is_directory(p, error);
    const auto time = fs::last_write_time(p, error);
    const std::uintmax_t bytes = folder ? 0 : fs::file_size(p, error);
    if (!folder && (error || bytes < 1024)) return;
#ifdef _WIN32
    // Only a name here, the file itself in a cloud: it would be fetched just to look at it.
    if (const DWORD how = GetFileAttributesW(p.c_str()); how != INVALID_FILE_ATTRIBUTES && how & (FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS | FILE_ATTRIBUTE_RECALL_ON_OPEN)) return;
#endif
    std::vector<Save> saves;
    bool known = false;
    {
        const std::lock_guard<std::mutex> hold(g_find.lock);
        if (const auto it = g_find.seen.find(path); !folder && it != g_find.seen.end() && it->second.time == time && it->second.bytes == bytes) saves = it->second.saves, known = true;
    }
    if (!known) {
        std::string why;
        saves = read_saves(path, why);
        const std::lock_guard<std::mutex> hold(g_find.lock);
        g_find.seen[path] = {time, bytes, saves};
    }
    for (Save &s : saves) {
        Found f;
        f.path = path;
        f.when = time_from(s.main()->changed);
        if (!f.when) f.when = time_from(s.changed);
        f.row = {game_of(s.folder), date_text(f.when), shown(os::utf8(p.filename()), 17), where};
        f.save = std::move(s);
        out.push_back(std::move(f));
    }
}

void look_in(const Place &at, std::vector<Found> &out, int &left) {
    std::error_code error;
    const fs::path p = os::path(at.path);
    for (fs::directory_iterator it(p, fs::directory_options::skip_permission_denied, error), end; !error && it != end && left > 0; it.increment(error)) {
        --left;
        std::error_code bad;
        const std::string name = os::utf8(it->path().filename()), path = os::utf8(it->path());
        if (it->is_directory(bad)) {
            if (game_of(name) != Game::none || fs::exists(it->path() / "_pcsx2_superblock", bad)) look_at(path, at.where, out);
            else if (at.depth > 0 && name[0] != '$' && name[0] != '.' && name != "System Volume Information") look_in({path, at.where, at.depth - 1}, out, left);
        } else if (wanted_ending(name) && it->is_regular_file(bad)) {
            look_at(path, at.where, out);
        }
    }
}

#ifdef _WIN32
std::string known_folder(const KNOWNFOLDERID &id) {
    PWSTR text = nullptr;
    std::string out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DONT_VERIFY, nullptr, &text)) && text) out = os::utf8(fs::path(text));
    CoTaskMemFree(text);
    return out;
}

// Where PCSX2 keeps its cards: in Documents, in the folder its settings name, and in folders called PCSX2 in the usual places of every disk.
void pcsx2_places(std::vector<Place> &out, const std::string &documents, const std::vector<std::string> &disks) {
    const auto settings = [&](const fs::path &data) {
        out.push_back({os::utf8(data / "memcards"), "from PCSX2", 0});
        out.push_back({os::utf8(data / "saves"), "from PCSX2", 0});  // (as EmuDeck lays it out)
        std::ifstream in(data / "inis" / "PCSX2.ini");
        for (std::string line; std::getline(in, line);) {
            const std::size_t is = line.find('=');
            if (is == std::string::npos || line.compare(0, 11, "MemoryCards") != 0) continue;
            std::string value = line.substr(is + 1);
            value.erase(0, value.find_first_not_of(" \t"));
            while (!value.empty() && (value.back() == '\r' || value.back() == ' ')) value.pop_back();
            if (value.empty() || value == "memcards") continue;
            const fs::path to = os::path(value);
            out.push_back({os::utf8(to.is_absolute() ? to : data / to), "from PCSX2", 0});
        }
    };
    if (!documents.empty()) settings(os::path(documents) / "PCSX2");
    std::vector<fs::path> bases;
    for (const std::string &d : disks)
        for (const char *in : {"", "Games", "Emulators", "Emulator", "Emulation", "Program Files", "Program Files (x86)", "ROMs", "PS2", "Games\\Emulators", "Emulation\\saves"}) bases.push_back(os::path(d) / in);
    for (const KNOWNFOLDERID &id : {FOLDERID_Desktop, FOLDERID_Downloads, FOLDERID_Documents, FOLDERID_UserProgramFiles, FOLDERID_RoamingAppData}) bases.push_back(os::path(known_folder(id)));
    for (const fs::path &base : bases) {
        if (base.empty()) continue;
        std::error_code error;
        for (fs::directory_iterator it(base, fs::directory_options::skip_permission_denied, error), end; !error && it != end; it.increment(error)) {
            std::error_code bad;
            const std::string name = lower(os::utf8(it->path().filename()));
            const bool pcsx2 = name.find("pcsx2") != std::string::npos, retroarch = name.find("retroarch") != std::string::npos;
            if ((!pcsx2 && !retroarch) || !it->is_directory(bad)) continue;
            if (pcsx2) settings(it->path());
            else out.push_back({os::utf8(it->path() / "system" / "pcsx2" / "memcards"), "from RetroArch", 0}), out.push_back({os::utf8(it->path() / "saves"), "from RetroArch", 1});
        }
    }
}
#endif

std::vector<Place> places() {
    std::vector<Place> out;
    if (const std::string only = os::env("PS2_IMPORT_FROM"); !only.empty()) {  // for tests: only these folders, with ; between them
        for (std::size_t at = 0; at <= only.size();) {
            const std::size_t end = std::min(only.find(';', at), only.size());
            if (end > at) out.push_back({only.substr(at, end - at), "from the test", 4});
            at = end + 1;
        }
        return out;
    }
#ifdef _WIN32
    std::vector<std::string> disks, sticks;
    const DWORD all = GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
        if (!(all >> i & 1u)) continue;
        const std::string root{static_cast<char>('A' + i), ':', '\\'};
        const UINT kind = GetDriveTypeA(root.c_str());
        if (kind == DRIVE_FIXED) disks.push_back(root);
        else if (kind == DRIVE_REMOVABLE) sticks.push_back(root);
    }
    for (const std::string &s : sticks) out.push_back({s, "from drive " + s.substr(0, 2), 4});  // a USB stick, or the card of a MemCard PRO or an SD2PSX
    const std::string documents = known_folder(FOLDERID_Documents);
    pcsx2_places(out, documents, disks);
    for (const KNOWNFOLDERID &id : {FOLDERID_Downloads, FOLDERID_Desktop})
        if (const std::string p = known_folder(id); !p.empty()) out.push_back({p, id == FOLDERID_Desktop ? "from the desktop" : "from Downloads", 1});
#endif
    return out;
}

// The same save twice (a card and its copy) is one row.
void merge(std::vector<Found> &into, std::vector<Found> &&more) {
    for (Found &f : more) {
        const File *m = f.save.main();
        if (std::none_of(into.begin(), into.end(), [&](const Found &g) { return g.row.game == f.row.game && g.save.main()->data == m->data; })) into.push_back(std::move(f));
    }
}

void search() {
#ifdef _WIN32
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    SetErrorMode(SEM_FAILCRITICALERRORS);  // (an empty card reader asks for no card)
#endif
    for (;;) {
        std::vector<Found> found;
        std::set<std::string> been;
        for (const Place &p : places()) {
            if (!been.insert(lower(p.path)).second) continue;
            int left = 6000;
            std::vector<Found> here;
            look_in(p, here, left);
            merge(found, std::move(here));
        }
        std::stable_sort(found.begin(), found.end(), [](const Found &a, const Found &b) { return a.when > b.when; });
        if (found.size() > 40) found.resize(40);
        {
            const std::lock_guard<std::mutex> hold(g_find.lock);
            // What is on the page keeps its place; new ones come after it.
            merge(g_find.found, std::move(found));
            if (!g_find.looked) std::fprintf(stderr, "[import] %zu save(s) found\n", g_find.found.size());
            g_find.looked = true;
        }
        for (int i = 0; i < 40; ++i) {  // a USB stick may still come
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            const std::lock_guard<std::mutex> hold(g_find.lock);
            if (std::chrono::steady_clock::now() - g_find.shown > std::chrono::seconds(2)) {
                g_find.running = false;
                return;
            }
            if (std::exchange(g_find.again, false)) break;
        }
    }
}

void chosen(const std::string &path) {
    std::string why;
    fs::path p = os::path(path);
    std::error_code error;
    // A file out of a card or save that is a folder stands for the whole folder.
    if (!fs::is_directory(p, error)) {
        if (const fs::path up = p.parent_path(); game_of(os::utf8(up.filename())) != Game::none || fs::exists(up / "_pcsx2_superblock", error)) p = up;
        if (const fs::path up = p.parent_path(); fs::exists(up / "_pcsx2_superblock", error)) p = up;
    }
    std::vector<Found> here;
    std::vector<Save> saves = read_saves(os::utf8(p), why);
    for (Save &s : saves) {
        Found f;
        f.path = os::utf8(p);
        f.when = time_from(s.main()->changed);
        f.row = {game_of(s.folder), date_text(f.when), shown(os::utf8(p.filename()), 17), "from the file you chose"};
        f.save = std::move(s);
        here.push_back(std::move(f));
    }
    const std::lock_guard<std::mutex> hold(g_find.lock);
    g_find.news = true;
    if (here.empty()) {
        g_find.news_text = why;
        g_find.news_row = ~std::size_t{0};
        return;
    }
    const Bytes first = here.front().save.main()->data;
    const std::size_t n = here.size();
    merge(g_find.found, std::move(here));
    g_find.news_text = n == 1 ? "Found a save in it." : "Found " + std::to_string(n) + " saves in it.";
    g_find.news_row = static_cast<std::size_t>(std::find_if(g_find.found.begin(), g_find.found.end(), [&](const Found &f) { return f.save.main()->data == first; }) - g_find.found.begin());
}

#ifdef _WIN32
HWND own_window() {
    HWND best = nullptr;
    EnumWindows(
        [](HWND h, LPARAM to) -> BOOL {
            DWORD process = 0;
            GetWindowThreadProcessId(h, &process);
            if (process != GetCurrentProcessId() || !IsWindowVisible(h) || GetWindow(h, GW_OWNER)) return TRUE;
            *reinterpret_cast<HWND *>(to) = h;
            return FALSE;
        },
        reinterpret_cast<LPARAM>(&best));
    return best;
}

std::string ask_for_file() {
    std::string out;
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) return out;
    IFileOpenDialog *d = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)))) {
        const COMDLG_FILTERSPEC kinds[] = {{L"PS2 memory cards and saves", L"*.ps2;*.mcd;*.mc2;*.mcr;*.vm2;*.bin;*.mem;*.psu;*.max;*.xps;*.sps;*.psv;_pcsx2_superblock;BASLUS-*"}, {L"All files", L"*.*"}};
        d->SetFileTypes(2, kinds);
        d->SetTitle(L"Choose a PlayStation 2 memory card or a save");
        FILEOPENDIALOGOPTIONS how = 0;
        d->GetOptions(&how);
        d->SetOptions(how | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | FOS_NOCHANGEDIR);
        IShellItem *item = nullptr;
        if (SUCCEEDED(d->Show(own_window())) && SUCCEEDED(d->GetResult(&item))) {
            PWSTR text = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &text)) && text) out = os::utf8(fs::path(text));
            CoTaskMemFree(text);
            item->Release();
        }
        d->Release();
    }
    CoUninitialize();
    return out;
}
#else
std::string ask_for_file() { return {}; }
#endif

}  // namespace

void open_page() {
    const std::lock_guard<std::mutex> hold(g_find.lock);
    g_find.found.clear(), g_find.looked = g_find.news = false, g_find.again = true, g_find.reload = 0;
}
void stay_open() {
    const std::lock_guard<std::mutex> hold(g_find.lock);
    g_find.shown = std::chrono::steady_clock::now();
    if (g_find.running) return;
    g_find.running = true;
    std::thread(search).detach();
}
std::vector<Row> rows() {
    const std::lock_guard<std::mutex> hold(g_find.lock);
    std::vector<Row> out;
    for (const Found &f : g_find.found) out.push_back(f.row);
    return out;
}
bool first_look_done() {
    const std::lock_guard<std::mutex> hold(g_find.lock);
    return g_find.looked;
}

std::string take(std::size_t row) {
    Save save;
    {
        const std::lock_guard<std::mutex> hold(g_find.lock);
        if (row >= g_find.found.size()) return "";
        save = g_find.found[row].save;
    }
    Bytes card;
    if (!memory_card_image(card, true)) return "This game has no memory card right now.";
    const Bytes before = card;
    int place = 0;
    std::string why;
    if (!put_on_card(card, save, place, why)) return why;
    if (card != before && !change_memory_card(card)) return "Your card could not be written.";
    const bool legends = game_of(save.folder) == Game::legends;
    const std::lock_guard<std::mutex> hold(g_find.lock);
    if (row < g_find.found.size()) g_find.found[row].row.taken = true;
    g_find.reload = legends ? 1 : 2;
    std::fprintf(stderr, "[import] a save of %s is on the card now%s\n", legends ? "Xtreme Legends" : "Samurai Warriors", legends ? (", place " + std::to_string(place)).c_str() : "");
    return legends ? "Copied as save " + std::to_string(place) + ". DONE loads your saves." : "Copied. DONE lets you carry it over.";
}

bool copied() {
    const std::lock_guard<std::mutex> hold(g_find.lock);
    return g_find.reload != 0;
}
int reload() {
    const std::lock_guard<std::mutex> hold(g_find.lock);
    return std::exchange(g_find.reload, 0);
}

void browse() {
    {
        const std::lock_guard<std::mutex> hold(g_find.lock);
        if (g_find.browsing) return;
        g_find.browsing = true;
    }
    std::thread([] {
        const std::string given = os::env("PS2_IMPORT_FILE");  // for tests: as if this file had been chosen
        const std::string path = given.empty() ? ask_for_file() : given;
        if (!path.empty()) chosen(path);
        const std::lock_guard<std::mutex> hold(g_find.lock);
        g_find.browsing = false;
    }).detach();
}
bool browsing() {
    const std::lock_guard<std::mutex> hold(g_find.lock);
    return g_find.browsing;
}
bool news(std::string &text, std::size_t &row) {
    const std::lock_guard<std::mutex> hold(g_find.lock);
    if (!g_find.news) return false;
    g_find.news = false;
    text = g_find.news_text, row = g_find.news_row;
    return true;
}

}  // namespace ps2::card_import
