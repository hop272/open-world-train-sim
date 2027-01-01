// Network Rail Track Model (NWR) reader and spatial index. See ow_nwr.hpp.
#include "ow_nwr.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <queue>
#include <set>
#include <unordered_map>

#include "miniz/miniz.h"

namespace fs = std::filesystem;

namespace ownwr {

namespace {

const double kPi = 3.14159265358979323846;
inline double rad(double d) { return d * kPi / 180.0; }
inline double deg(double r) { return r * 180.0 / kPi; }

double now_ms() {
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

std::string lower(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}
std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (unsigned char)s[a] <= ' ') a++;
    while (b > a && (unsigned char)s[b - 1] <= ' ') b--;
    return s.substr(a, b - a);
}
std::string norm_key(const std::string& s) {
    std::string o;
    for (char c : s)
        if (std::isalnum((unsigned char)c)) o += (char)std::tolower((unsigned char)c);
    return o;
}

// ---------------------------------------------------------------- shapefile

double rd_f64(const uint8_t* p) { double v; std::memcpy(&v, p, 8); return v; }
float rd_f32(const uint8_t* p) { float v; std::memcpy(&v, p, 4); return v; }
int32_t rd_i32(const uint8_t* p) { int32_t v; std::memcpy(&v, p, 4); return v; }
uint32_t rd_u32be(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}
void wr_u32(std::vector<uint8_t>& o, uint32_t v) { const uint8_t* p = (const uint8_t*)&v; o.insert(o.end(), p, p + 4); }
void wr_i32(std::vector<uint8_t>& o, int32_t v) { const uint8_t* p = (const uint8_t*)&v; o.insert(o.end(), p, p + 4); }
void wr_u64(std::vector<uint8_t>& o, uint64_t v) { const uint8_t* p = (const uint8_t*)&v; o.insert(o.end(), p, p + 8); }
void wr_i64(std::vector<uint8_t>& o, int64_t v) { const uint8_t* p = (const uint8_t*)&v; o.insert(o.end(), p, p + 8); }
void wr_f32(std::vector<uint8_t>& o, float v) { const uint8_t* p = (const uint8_t*)&v; o.insert(o.end(), p, p + 4); }
void wr_f64(std::vector<uint8_t>& o, double v) { const uint8_t* p = (const uint8_t*)&v; o.insert(o.end(), p, p + 8); }
void wr_u16(std::vector<uint8_t>& o, uint16_t v) { const uint8_t* p = (const uint8_t*)&v; o.insert(o.end(), p, p + 2); }
void wr_str(std::vector<uint8_t>& o, const std::string& s) {
    wr_u16(o, (uint16_t)std::min<size_t>(65535, s.size()));
    o.insert(o.end(), s.begin(), s.begin() + std::min<size_t>(65535, s.size()));
}

struct Reader {
    const uint8_t* d = nullptr;
    size_t n = 0, at = 0;
    bool ok = true;
    uint8_t u8() { if (at + 1 > n) { ok = false; return 0; } return d[at++]; }
    uint16_t u16() { uint16_t v; if (at + 2 > n) { ok = false; return 0; } std::memcpy(&v, d + at, 2); at += 2; return v; }
    uint32_t u32() { uint32_t v; if (at + 4 > n) { ok = false; return 0; } std::memcpy(&v, d + at, 4); at += 4; return v; }
    uint64_t u64() { uint64_t v; if (at + 8 > n) { ok = false; return 0; } std::memcpy(&v, d + at, 8); at += 8; return v; }
    int64_t i64() { int64_t v; if (at + 8 > n) { ok = false; return 0; } std::memcpy(&v, d + at, 8); at += 8; return v; }
    float f32() { float v; if (at + 4 > n) { ok = false; return 0; } std::memcpy(&v, d + at, 4); at += 4; return v; }
    double f64() { double v; if (at + 8 > n) { ok = false; return 0; } std::memcpy(&v, d + at, 8); at += 8; return v; }
    std::string str() {
        uint16_t l = u16();
        if (!ok || at + l > n) { ok = false; return ""; }
        std::string s((const char*)d + at, l);
        at += l;
        return s;
    }
};

// ---------------------------------------------------------------- coordinates

// British National Grid (OSGB36) -> WGS84 lat/lon. Transverse Mercator inverse
// on the Airy 1830 ellipsoid with the standard 7-parameter Helmert shift.
struct BngToWgs {
    double a360 = 6377563.396, b360 = 6356256.909;
    double e2_36, n, F0 = 0.9996012717;
    double lat0 = rad(49.0), lon0 = rad(-2.0), E0 = 400000.0, N0 = -100000.0;
    double M0 = 0.0;
    double a84 = 6378137.0, e2_84;

    double meridional(double phi) const {
        return b360 * F0 * ((1 + n + 1.25 * n * n + 1.25 * n * n * n) * (phi - lat0)
            - (3 * n + 3 * n * n + 21.0 / 8.0 * n * n * n) * std::sin(phi - lat0) * std::cos(phi + lat0)
            + (15.0 / 8.0 * n * n + 15.0 / 8.0 * n * n * n) * std::sin(2 * (phi - lat0)) * std::cos(2 * (phi + lat0))
            - (35.0 / 24.0 * n * n * n) * std::sin(3 * (phi - lat0)) * std::cos(3 * (phi + lat0)));
    }
    BngToWgs() {
        e2_36 = 1.0 - (b360 * b360) / (a360 * a360);
        n = (a360 - b360) / (a360 + b360);
        M0 = meridional(lat0);
        e2_84 = 1.0 - std::pow(6356752.3142 / a84, 2.0);
    }
    LatLon to_wgs(double E, double N) const {
        // meridional() already includes the F0 scale factor, so the northing
        // offset (N - N0) is compared with it directly (dividing by F0 moved
        // every NWR point about 300 m north and broke OSM alignment).
        double target = M0 + (N - N0);
        double phi = lat0;
        for (int i = 0; i < 12; ++i) {
            double sp0 = std::sin(phi);
            double dM = a360 * F0 * (1 - e2_36) / std::pow(1 - e2_36 * sp0 * sp0, 1.5);
            double err = target - meridional(phi);
            phi += err / dM;
            if (std::fabs(err) < 1e-7) break;
        }
        double sp = std::sin(phi), cp = std::cos(phi), tp = std::tan(phi);
        double nu = a360 * F0 / std::sqrt(1 - e2_36 * sp * sp);
        double rho = a360 * F0 * (1 - e2_36) / std::pow(1 - e2_36 * sp * sp, 1.5);
        double eta2 = nu / rho - 1.0;
        double t2 = tp * tp, t4 = t2 * t2, sec = 1.0 / cp;
        double VII = tp / (2 * rho * nu);
        double VIII = tp / (24 * rho * nu * nu * nu) * (5 + 3 * t2 + eta2 - 9 * t2 * eta2);
        double IX = tp / (720 * rho * std::pow(nu, 5)) * (61 + 90 * t2 + 45 * t4);
        double X = sec / nu;
        double XI = sec / (6 * nu * nu * nu) * (nu / rho + 2 * t2);
        double XII = sec / (120 * std::pow(nu, 5)) * (5 + 28 * t2 + 24 * t4);
        double XIII = sec / (5040 * std::pow(nu, 7)) * (61 + 662 * t2 + 1320 * t4 + 720 * t4 * t2);
        double dE = E - E0;
        double lat36 = phi - VII * dE * dE + VIII * std::pow(dE, 4) - IX * std::pow(dE, 6);
        double lon36 = lon0 + X * dE - XI * std::pow(dE, 3) + XII * std::pow(dE, 5) - XIII * std::pow(dE, 7);
        // OSGB36 -> ECEF -> Helmert -> WGS84 ECEF -> geodetic.
        double s36 = std::sin(lat36), c36 = std::cos(lat36);
        double nu36 = a360 / std::sqrt(1 - e2_36 * s36 * s36);
        double x = nu36 * c36 * std::cos(lon36), y = nu36 * c36 * std::sin(lon36), z = nu36 * (1 - e2_36) * s36;
        const double AS2R = 1.0 / 206264.80624709636;
        double rx = 0.1502 * AS2R, ry = 0.247 * AS2R, rz = 0.842 * AS2R, sc = 1.0 - 20.489e-6;
        double x2 = 446.448 + sc * (x - rz * y + ry * z);
        double y2 = -125.157 + sc * (rz * x + y - rx * z);
        double z2 = 542.06 + sc * (-ry * x + rx * y + z);
        double lon = std::atan2(y2, x2);
        double p = std::sqrt(x2 * x2 + y2 * y2);
        double lat = std::atan2(z2, p * (1 - e2_84));
        for (int i = 0; i < 8; ++i) {
            double sl = std::sin(lat);
            double nn = a84 / std::sqrt(1 - e2_84 * sl * sl);
            lat = std::atan2(z2 + e2_84 * nn * sl, p);
        }
        return {deg(lat), deg(lon)};
    }
};

enum class CoordSys { Wgs84, Bng, Unknown };

CoordSys coord_sys_from_prj(const std::string& prj) {
    std::string p = lower(prj);
    if (p.empty()) return CoordSys::Unknown;
    if (p.find("osgb") != std::string::npos || p.find("british_national_grid") != std::string::npos ||
        p.find("airy_1830") != std::string::npos || p.find("27700") != std::string::npos)
        return CoordSys::Bng;
    if (p.find("4326") != std::string::npos || p.find("wgs") != std::string::npos ||
        p.find("longlat") != std::string::npos)
        return CoordSys::Wgs84;
    return CoordSys::Unknown;
}

// ---------------------------------------------------------------- zip / dbf

struct ZipEntry {
    std::string name;
    std::string base;   // path without extension, lower case
    std::string stem;   // file name without directory and extension, lower case
    std::string ext;
    mz_uint index = 0;
    size_t size = 0;
};

struct Zip {
    mz_zip_archive zip;
    bool opened = false;
    std::vector<ZipEntry> entries;
    bool open(const std::string& path) {
        std::memset(&zip, 0, sizeof(zip));
        if (!mz_zip_reader_init_file(&zip, path.c_str(), 0)) return false;
        opened = true;
        mz_uint n = mz_zip_reader_get_num_files(&zip);
        for (mz_uint i = 0; i < n; ++i) {
            char name[1024];
            mz_zip_reader_get_filename(&zip, i, name, sizeof(name));
            ZipEntry e;
            e.name = name;
            std::string low = lower(e.name);
            size_t dot = low.find_last_of('.');
            e.ext = dot == std::string::npos ? "" : low.substr(dot + 1);
            e.base = dot == std::string::npos ? low : low.substr(0, dot);
            size_t slash = e.base.find_last_of("/\\");
            e.stem = slash == std::string::npos ? e.base : e.base.substr(slash + 1);
            e.index = i;
            mz_zip_archive_file_stat st;
            if (mz_zip_reader_file_stat(&zip, i, &st)) e.size = (size_t)st.m_uncomp_size;
            entries.push_back(e);
        }
        return true;
    }
    ~Zip() { if (opened) mz_zip_reader_end(&zip); }
    bool read(const ZipEntry& e, std::vector<uint8_t>& out) {
        out.resize(e.size);
        if (e.size == 0) return true;
        return mz_zip_reader_extract_to_mem(&zip, e.index, out.data(), out.size(), 0) != 0;
    }
    int find_companion(const ZipEntry& e, const std::string& ext) const {
        for (size_t i = 0; i < entries.size(); ++i)
            if (entries[i].base == e.base && entries[i].ext == ext) return (int)i;
        return -1;
    }
};

struct Dbf {
    struct Field { std::string name; char type = 'C'; int len = 0; };
    std::vector<Field> fields;
    size_t rec_len = 0, header_len = 0, records = 0;
    const uint8_t* d = nullptr;
    size_t n = 0;
    bool parse(const std::vector<uint8_t>& data) {
        d = data.data();
        n = data.size();
        if (n < 32) return false;
        records = (size_t)d[4] | ((size_t)d[5] << 8) | ((size_t)d[6] << 16) | ((size_t)d[7] << 24);
        header_len = (size_t)d[8] | ((size_t)d[9] << 8);
        rec_len = (size_t)d[10] | ((size_t)d[11] << 8);
        size_t at = 32;
        while (at + 32 <= header_len && at + 32 <= n && d[at] != 0x0D) {
            Field f;
            char nm[12];
            std::memcpy(nm, d + at, 11);
            nm[11] = 0;
            f.name = trim(nm);
            f.type = (char)d[at + 11];
            f.len = d[at + 16];
            fields.push_back(f);
            at += 32;
        }
        return !fields.empty() && rec_len > 0;
    }
    bool record(size_t i, std::map<std::string, std::string>& out) const {
        out.clear();
        size_t off = header_len + i * rec_len;
        if (off + rec_len > n) return false;
        size_t p = off + 1;
        for (const Field& f : fields) {
            if (p + (size_t)f.len > off + rec_len) break;
            out[f.name] = trim(std::string((const char*)d + p, (size_t)f.len));
            p += (size_t)f.len;
        }
        return true;
    }
};

std::string pick(const std::map<std::string, std::string>& rec, std::initializer_list<const char*> keys) {
    for (const char* k : keys) {
        std::string want = k;
        for (const auto& kv : rec) {
            if (norm_key(kv.first) == want && !kv.second.empty()) return kv.second;
        }
    }
    return "";
}
double pick_num(const std::map<std::string, std::string>& rec, std::initializer_list<const char*> keys, bool* has = nullptr) {
    std::string s = pick(rec, keys);
    if (s.empty()) { if (has) *has = false; return 0.0; }
    try {
        size_t used = 0;
        double v = std::stod(s, &used);
        if (has) *has = used > 0 && std::isfinite(v);
        return std::isfinite(v) ? v : 0.0;
    } catch (...) {
        if (has) *has = false;
        return 0.0;
    }
}

// Layer names of the real Track Model zip: NWR_TrackCentreLines (links),
// NWR_TrackNodes (nodes), NWR_Waymarks. Proof zips built from OSM may use
// Railway Links / Railway Nodes.
int layer_of_stem(const std::string& stem) {
    if (stem.find("waymark") != std::string::npos || stem.find("milepost") != std::string::npos) return 2;
    if (stem.find("gradient") != std::string::npos || stem.find("grade") != std::string::npos) return 3;
    if (stem.find("node") != std::string::npos) return 1;
    if (stem.find("link") != std::string::npos || stem.find("centreline") != std::string::npos ||
        stem.find("centerline") != std::string::npos || stem.find("trackline") != std::string::npos)
        return 0;
    return -1;
}

}  // namespace

double Store::haversine_m(LatLon a, LatLon b) {
    double r = 6371008.8;
    double p1 = rad(a.lat), p2 = rad(b.lat);
    double dp = p2 - p1, dl = rad(b.lon - a.lon);
    double h = std::sin(dp / 2) * std::sin(dp / 2) + std::cos(p1) * std::cos(p2) * std::sin(dl / 2) * std::sin(dl / 2);
    return 2 * r * std::asin(std::sqrt(std::min(1.0, h)));
}

std::string Store::status_text(const Info& info) {
    if (!info.ok) return info.error.empty() ? "NWR Track Model: not loaded" : info.error;
    char buf[512];
    std::snprintf(buf, sizeof(buf),
                  "NWR Track Model: %d links, %d nodes (%d switch, %d diamond)%s; %s; index %s at %s",
                  info.links, info.nodes, info.switches, info.diamonds,
                  info.has_z ? ", links carry heights" : ", links have no heights (DEM profile)",
                  info.zip_path.c_str(), info.index_hit ? "reused" : "built", info.index_path.c_str());
    return buf;
}

// ---------------------------------------------------------------- gradient / speed tables

namespace {

bool parse_number_prefix(const std::string& raw, double& out, size_t* used = nullptr) {
    std::string s = trim(raw);
    if (s.empty()) return false;
    // A decimal comma is used by some tables (0,75).
    if (s.find('.') == std::string::npos) {
        size_t c = s.find(',');
        if (c != std::string::npos && c + 1 < s.size() && std::isdigit((unsigned char)s[c + 1])) s[c] = '.';
    }
    char* end = nullptr;
    double v = std::strtod(s.c_str(), &end);
    if (end == s.c_str() || !std::isfinite(v)) return false;
    out = v;
    if (used) *used = (size_t)(end - s.c_str());
    return true;
}

// Speed text in km/h. An explicit unit wins ("70 mph", "110 km/h"); a bare
// number uses default_mph (Great Britain rail tables and OSM maxspeed in GB).
bool parse_speed_kmh(const std::string& raw, bool default_mph, double& out_kmh) {
    std::string s = lower(trim(raw));
    if (s.empty()) return false;
    if (s.find("none") != std::string::npos || s.find("unknown") != std::string::npos ||
        s.find("signals") != std::string::npos || s.find("variable") != std::string::npos)
        return false;
    double v = 0.0;
    if (!parse_number_prefix(s, v)) return false;
    bool mph = default_mph;
    if (s.find("mph") != std::string::npos) mph = true;
    else if (s.find("km/h") != std::string::npos || s.find("kmh") != std::string::npos ||
             s.find("kph") != std::string::npos) mph = false;
    else if (s.find("knot") != std::string::npos) v *= 1.852;
    if (mph) v *= 1.609344;
    if (!(v > 0.0) || v > 500.0) return false;
    out_kmh = v;
    return true;
}

// Gradient text in percent: percent ("1.5%", "1.5"), per-mille ("15â€°",
// "15 per mille"), ratio ("1 in 120", "1:120", "1/120") and a bare reciprocal
// greater than 20 ("120" = 1 in 120).
bool parse_grade_pct(const std::string& raw, double& out_pct) {
    std::string s = lower(trim(raw));
    if (s.empty()) return false;
    if (s.find("level") != std::string::npos && s.find_first_of("0123456789") == std::string::npos) {
        out_pct = 0.0;
        return true;
    }
    std::string compact;
    for (char c : s) if (c != ' ' && c != '\t') compact += c;
    bool neg = !compact.empty() && compact[0] == '-';
    bool percent = compact.find('%') != std::string::npos;
    bool permille = compact.find("\xE2\x80\xB0") != std::string::npos || compact.find("permil") != std::string::npos ||
                    compact.find("per1000") != std::string::npos || compact.find("mm/m") != std::string::npos;
    double v = 0.0;
    if (!parse_number_prefix(compact, v)) return false;
    double mag = std::fabs(v);
    // Ratio forms: 1 in N, 1:N, 1/N (or a unit "N" column).
    size_t in_pos = compact.find("in");
    size_t sep_pos = compact.find(':');
    if (sep_pos == std::string::npos) sep_pos = compact.find('/');
    if (in_pos != std::string::npos && mag > 0.0 && mag <= 1.0) {
        double den = 0.0;
        if (parse_number_prefix(compact.substr(in_pos + 2), den) && den > 0.0) mag = 100.0 / den;
    } else if (sep_pos != std::string::npos && mag > 0.0 && mag <= 1.0) {
        double den = 0.0;
        if (parse_number_prefix(compact.substr(sep_pos + 1), den) && den > 0.0) mag = 100.0 / den;
    } else if (percent) {
        // mag is percent
    } else if (permille) {
        mag /= 10.0;
    } else if (mag > 20.0) {
        mag = 100.0 / mag;
    }
    if (!std::isfinite(mag)) return false;
    if (mag > 25.0) return false;
    out_pct = neg ? -mag : mag;
    return true;
}

bool split_line(const std::string& line, char delim, std::vector<std::string>& out) {
    out.clear();
    std::string cur;
    bool quoted = false;
    for (size_t i = 0; i < line.size(); ++i) {
        char c = line[i];
        if (quoted) {
            if (c == '"') {
                if (i + 1 < line.size() && line[i + 1] == '"') { cur += '"'; ++i; }
                else quoted = false;
            } else cur += c;
        } else if (c == '"') {
            quoted = true;
        } else if (c == delim) {
            out.push_back(trim(cur));
            cur.clear();
        } else cur += c;
    }
    out.push_back(trim(cur));
    return !out.empty();
}

template <class Fn>
void read_csv_text(const std::string& text, Fn fn) {
    std::vector<std::string> lines;
    size_t at = 0;
    while (at <= text.size()) {
        size_t nl = text.find('\n', at);
        std::string line = nl == std::string::npos ? text.substr(at) : text.substr(at, nl - at);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(line);
        if (nl == std::string::npos) break;
        at = nl + 1;
    }
    char delim = ',';
    size_t header_idx = 0;
    while (header_idx < lines.size() && trim(lines[header_idx]).empty()) ++header_idx;
    if (header_idx >= lines.size()) return;
    std::string head = lines[header_idx];
    if (head.find(';') != std::string::npos) delim = ';';
    else if (head.find('\t') != std::string::npos) delim = '\t';
    std::vector<std::string> names;
    split_line(head, delim, names);
    if (names.empty()) return;
    std::vector<std::string> cells;
    for (size_t i = header_idx + 1; i < lines.size(); ++i) {
        if (trim(lines[i]).empty()) continue;
        if (trim(lines[i])[0] == '#') continue;
        split_line(lines[i], delim, cells);
        std::map<std::string, std::string> rec;
        for (size_t k = 0; k < names.size() && k < cells.size(); ++k)
            if (!names[k].empty()) rec[names[k]] = cells[k];
        fn(rec);
    }
}

template <class Fn>
void read_dbf_rows(const std::vector<uint8_t>& bytes, Fn fn) {
    Dbf dbf;
    if (!dbf.parse(bytes)) return;
    std::map<std::string, std::string> rec;
    for (size_t i = 0; i < dbf.records; ++i) {
        if (!dbf.record(i, rec)) continue;
        fn(rec);
    }
}

template <class Fn>
void read_table_bytes(const std::vector<uint8_t>& bytes, const std::string& ext, Fn fn) {
    if (ext == "dbf") read_dbf_rows(bytes, fn);
    else if (ext == "csv" || ext == "txt") read_csv_text(std::string(bytes.begin(), bytes.end()), fn);
}

bool is_gradient_name(const std::string& low) {
    return low.find("gradient") != std::string::npos || low.find("grade") != std::string::npos;
}
bool is_speed_name(const std::string& low) {
    return low.find("speed") != std::string::npos || low.find("linespeed") != std::string::npos;
}

bool gradient_row_from(const std::map<std::string, std::string>& rec, GradientRow& row) {
    row = GradientRow();
    row.elr = pick(rec, {"elr", "elrcode", "engineerslinereference"});
    row.track_id = pick(rec, {"trackid", "track", "trackno", "trackcode"});
    bool hs = false, he = false;
    row.start = pick_num(rec, {"start", "startchainage", "startmiles", "startmileage", "from", "begin"}, &hs);
    row.end = pick_num(rec, {"end", "endchainage", "endmiles", "endmileage", "to", "finish"}, &he);
    if (!hs || !he) return false;
    std::string text;
    for (const auto& kv : rec) {
        std::string k = norm_key(kv.first);
        if (k.empty() || kv.second.empty()) continue;
        bool is_g = k.find("grad") != std::string::npos || k.find("incline") != std::string::npos || k.find("slope") != std::string::npos;
        if (!is_g) continue;
        if (k.find("start") != std::string::npos || k.find("end") != std::string::npos) continue;
        if (k.find("note") != std::string::npos || k.find("source") != std::string::npos || k.find("desc") != std::string::npos) continue;
        text = kv.second;
        break;
    }
    if (text.empty()) return false;
    if (!parse_grade_pct(text, row.grade_pct)) return false;
    // Keep every row with start < end, with the sign along increasing chainage.
    if (row.end < row.start) {
        std::swap(row.start, row.end);
        row.grade_pct = -row.grade_pct;
    }
    return true;
}

bool speed_row_from(const std::map<std::string, std::string>& rec, SpeedRow& row) {
    row = SpeedRow();
    row.elr = pick(rec, {"elr", "elrcode", "engineerslinereference"});
    row.track_id = pick(rec, {"trackid", "track", "trackno", "trackcode"});
    bool hs = false, he = false;
    row.start = pick_num(rec, {"start", "startchainage", "startmiles", "startmileage", "from", "begin"}, &hs);
    row.end = pick_num(rec, {"end", "endchainage", "endmiles", "endmileage", "to", "finish"}, &he);
    if (!hs || !he) return false;
    if (row.end < row.start) std::swap(row.start, row.end);
    auto parse_field_speed = [&](const std::string& key, const std::string& val, double& out) -> bool {
        bool def_mph = true;
        if (key.find("mph") != std::string::npos) def_mph = true;
        else if (key.find("kph") != std::string::npos || key.find("kmh") != std::string::npos ||
                 key.find("km") != std::string::npos || key.find("metric") != std::string::npos) def_mph = false;
        return parse_speed_kmh(val, def_mph, out);
    };
    for (const auto& kv : rec) {
        std::string k = norm_key(kv.first);
        if (k.empty() || kv.second.empty()) continue;
        bool is_speed = k.find("speed") != std::string::npos || k.find("limit") != std::string::npos || k == "psr";
        if (!is_speed) continue;
        if (k.find("freight") != std::string::npos || k.find("goods") != std::string::npos ||
            k.find("reason") != std::string::npos || k.find("note") != std::string::npos ||
            k.find("source") != std::string::npos || k.find("desc") != std::string::npos ||
            k.find("category") != std::string::npos || k.find("type") != std::string::npos)
            continue;
        bool fwd = k.find("forward") != std::string::npos || k.find("fwd") != std::string::npos;
        bool bwd = k.find("backward") != std::string::npos || k.find("bwd") != std::string::npos;
        double kmh = 0.0;
        if (!parse_field_speed(k, kv.second, kmh)) continue;
        if (fwd) { row.has_forward = true; row.forward_kmh = kmh; row.has_any = true; }
        else if (bwd) { row.has_backward = true; row.backward_kmh = kmh; row.has_any = true; }
        else if (!row.has_base) { row.has_base = true; row.base_kmh = kmh; row.has_any = true; }
    }
    return row.has_any;
}

bool read_file_bytes(const std::string& path, std::vector<uint8_t>& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    f.seekg(0, std::ios::end);
    std::streamoff n = f.tellg();
    if (n <= 0 || n > 512LL * 1024 * 1024) return false;
    f.seekg(0, std::ios::beg);
    out.resize((size_t)n);
    return (bool)f.read((char*)out.data(), n);
}

std::string file_name_of(const std::string& path) {
    size_t p = path.find_last_of("/\\");
    return p == std::string::npos ? path : path.substr(p + 1);
}

}  // namespace

GradientData load_gradients(const std::string& nwr_zip_path) {
    GradientData out;
    if (nwr_zip_path.empty()) return out;
    std::error_code ec;
    if (!fs::exists(nwr_zip_path, ec)) return out;
    auto add_bytes = [&](const std::vector<uint8_t>& bytes, const std::string& ext, const std::string& label) {
        size_t before = out.rows.size();
        read_table_bytes(bytes, ext, [&](const std::map<std::string, std::string>& rec) {
            GradientRow row;
            if (gradient_row_from(rec, row)) out.rows.push_back(row);
        });
        if (out.rows.size() > before) {
            if (!out.source.empty()) out.source += ", ";
            out.source += label;
        }
    };
    auto scan_zip = [&](const std::string& zip_path) {
        Zip zip;
        if (!zip.open(zip_path)) return;
        for (const ZipEntry& e : zip.entries) {
            if (e.ext != "dbf" && e.ext != "csv" && e.ext != "txt") continue;
            if (!is_gradient_name(lower(e.name))) continue;
            std::vector<uint8_t> bytes;
            if (!zip.read(e, bytes)) continue;
            add_bytes(bytes, e.ext, file_name_of(zip_path) + ":" + e.name);
        }
    };
    // The Track Model zip itself (a gradient layer inside it).
    std::string low = lower(nwr_zip_path);
    if (low.size() >= 4 && low.substr(low.size() - 4) == ".zip") scan_zip(nwr_zip_path);
    // Free gradient tables beside it: *.zip, *.csv, *.dbf whose name says gradient/grade.
    fs::path parent = fs::path(nwr_zip_path).parent_path();
    if (!parent.empty() && fs::is_directory(parent, ec)) {
        std::vector<fs::path> files;
        for (const auto& de : fs::directory_iterator(parent, ec)) {
            if (ec) break;
            if (!de.is_regular_file(ec)) continue;
            files.push_back(de.path());
        }
        std::sort(files.begin(), files.end());
        for (const fs::path& p : files) {
            std::string pstr = p.string();
            std::string nm = lower(p.filename().string());
            if (!is_gradient_name(nm)) continue;
            if (pstr == nwr_zip_path) continue;
            std::string ext = lower(p.extension().string());
            if (!ext.empty() && ext[0] == '.') ext.erase(ext.begin());
            if (ext == "zip") scan_zip(pstr);
            else if (ext == "csv" || ext == "dbf" || ext == "txt") {
                std::vector<uint8_t> bytes;
                if (read_file_bytes(pstr, bytes)) add_bytes(bytes, ext, p.filename().string());
            }
        }
    }
    return out;
}

SpeedData load_nwr_speeds(const std::string& nwr_zip_path) {
    SpeedData out;
    if (nwr_zip_path.empty()) return out;
    std::error_code ec;
    if (!fs::exists(nwr_zip_path, ec)) return out;
    auto add_bytes = [&](const std::vector<uint8_t>& bytes, const std::string& ext, const std::string& label) {
        size_t before = out.rows.size();
        read_table_bytes(bytes, ext, [&](const std::map<std::string, std::string>& rec) {
            SpeedRow row;
            if (speed_row_from(rec, row)) out.rows.push_back(row);
        });
        if (out.rows.size() > before) {
            if (!out.source.empty()) out.source += ", ";
            out.source += label;
        }
    };
    auto scan_zip = [&](const std::string& zip_path) {
        Zip zip;
        if (!zip.open(zip_path)) return;
        for (const ZipEntry& e : zip.entries) {
            if (e.ext != "dbf" && e.ext != "csv" && e.ext != "txt") continue;
            if (!is_speed_name(lower(e.name))) continue;
            std::vector<uint8_t> bytes;
            if (!zip.read(e, bytes)) continue;
            add_bytes(bytes, e.ext, file_name_of(zip_path) + ":" + e.name);
        }
    };
    std::string low = lower(nwr_zip_path);
    if (low.size() >= 4 && low.substr(low.size() - 4) == ".zip") scan_zip(nwr_zip_path);
    fs::path parent = fs::path(nwr_zip_path).parent_path();
    if (!parent.empty() && fs::is_directory(parent, ec)) {
        std::vector<fs::path> files;
        for (const auto& de : fs::directory_iterator(parent, ec)) {
            if (ec) break;
            if (!de.is_regular_file(ec)) continue;
            files.push_back(de.path());
        }
        std::sort(files.begin(), files.end());
        for (const fs::path& p : files) {
            std::string pstr = p.string();
            std::string nm = lower(p.filename().string());
            if (!is_speed_name(nm)) continue;
            if (pstr == nwr_zip_path) continue;
            std::string ext = lower(p.extension().string());
            if (!ext.empty() && ext[0] == '.') ext.erase(ext.begin());
            if (ext == "zip") scan_zip(pstr);
            else if (ext == "csv" || ext == "dbf" || ext == "txt") {
                std::vector<uint8_t> bytes;
                if (read_file_bytes(pstr, bytes)) add_bytes(bytes, ext, p.filename().string());
            }
        }
    }
    return out;
}

bool gradient_at(const std::vector<GradientRow>& rows, const std::string& elr,
                 const std::string& track_id, double chainage, double& grade_pct) {
    if (rows.empty()) return false;
    std::string want_elr = lower(trim(elr));
    std::string want_track = lower(trim(track_id));
    int best_rank = -1;
    double best_span = 0.0;
    bool found = false;
    const double eps = 1e-4;
    for (const GradientRow& r : rows) {
        std::string re = lower(trim(r.elr));
        std::string rt = lower(trim(r.track_id));
        if (!re.empty() && !want_elr.empty() && re != want_elr) continue;
        if (!rt.empty() && !want_track.empty() && rt != want_track) continue;
        double lo = std::min(r.start, r.end), hi = std::max(r.start, r.end);
        if (chainage < lo - eps || chainage > hi + eps) continue;
        int rank = 0;
        if (!re.empty() && re == want_elr) rank += 2;
        if (!rt.empty() && rt == want_track) rank += 2;
        double span = hi - lo;
        if (rank > best_rank || (rank == best_rank && span < best_span)) {
            best_rank = rank;
            best_span = span;
            grade_pct = r.grade_pct;
            found = true;
        }
    }
    return found;
}

bool speed_at(const std::vector<SpeedRow>& rows, const std::string& elr,
              const std::string& track_id, double chainage, bool forward, double& kmh) {
    if (rows.empty()) return false;
    std::string want_elr = lower(trim(elr));
    std::string want_track = lower(trim(track_id));
    int best_rank = -1;
    double best_span = 0.0;
    bool found = false;
    const double eps = 1e-4;
    for (const SpeedRow& r : rows) {
        std::string re = lower(trim(r.elr));
        std::string rt = lower(trim(r.track_id));
        if (!re.empty() && !want_elr.empty() && re != want_elr) continue;
        if (!rt.empty() && !want_track.empty() && rt != want_track) continue;
        double lo = std::min(r.start, r.end), hi = std::max(r.start, r.end);
        if (chainage < lo - eps || chainage > hi + eps) continue;
        double v = 0.0;
        if (forward) {
            if (r.has_forward) v = r.forward_kmh;
            else if (r.has_base) v = r.base_kmh;
            else continue;
        } else {
            if (r.has_backward) v = r.backward_kmh;
            else if (r.has_base) v = r.base_kmh;
            else continue;
        }
        int rank = 0;
        if (!re.empty() && re == want_elr) rank += 2;
        if (!rt.empty() && rt == want_track) rank += 2;
        double span = hi - lo;
        if (rank > best_rank || (rank == best_rank && span < best_span)) {
            best_rank = rank;
            best_span = span;
            kmh = v;
            found = true;
        }
    }
    return found;
}

// ---------------------------------------------------------------- Store

struct LinkEntry {
    float minlat = 0, minlon = 0, maxlat = 0, maxlon = 0;
    uint64_t offset = 0;
    uint32_t len = 0;
    uint32_t pad = 0;
};
struct NodeEntry {
    float lat = 0, lon = 0;
    int32_t valency = 0;
    int64_t id = 0;
    uint32_t pad = 0;
};

struct Store::Impl {
    Info info;
    std::vector<LinkEntry> links;
    std::vector<NodeEntry> nodes;
    uint64_t blob_offset = 0;
    FILE* blob = nullptr;
    double last_mtime = 0;

    ~Impl() { if (blob) std::fclose(blob); }

    bool read_blob(uint64_t off, uint32_t len, std::vector<uint8_t>& out) {
        out.resize(len);
        if (!blob || len == 0) return false;
        if (std::fseek(blob, (long)(blob_offset + off), SEEK_SET) != 0) return false;
        return std::fread(out.data(), 1, len, blob) == len;
    }

    static bool decode_link(const uint8_t* d, size_t n, Link& L) {
        Reader r{d, n, 0, true};
        L.id = r.i64();
        uint8_t flags = r.u8();
        L.has_ch = (flags & 1) != 0;
        L.has_z = (flags & 2) != 0;
        if (L.has_ch) { L.start_ch = r.f64(); L.end_ch = r.f64(); }
        L.elr = r.str();
        L.track_id = r.str();
        uint32_t npts = r.u32();
        if (!r.ok || npts > 200000) return false;
        L.pts.resize(npts);
        L.z.resize(L.has_z ? npts : 0);
        for (uint32_t i = 0; i < npts && r.ok; ++i) {
            L.pts[i].lat = r.f64();
            L.pts[i].lon = r.f64();
            if (L.has_z) L.z[i] = r.f32();
        }
        return r.ok && npts >= 2;
    }
};

Store::Store() : impl_(new Impl()) {}
Store::~Store() = default;
void Store::close() { impl_.reset(new Impl()); }
bool Store::ready() const { return impl_->info.ok; }
const Info& Store::info() const { return impl_->info; }
const std::string& Store::zip_path() const { return impl_->info.zip_path; }
const std::string& Store::error() const { return impl_->info.error; }

namespace {

uint64_t fnv1a(const std::string& s) {
    uint64_t h = 1469598103934665603ULL;
    for (unsigned char c : s) { h ^= c; h *= 1099511628211ULL; }
    return h;
}

// Decode the shapefile records: links (polyline parts, optional Z) and nodes
// (points). Coordinates are converted to WGS84.
struct ShpOut {
    std::vector<std::vector<LatLon>> parts;
    std::vector<std::vector<float>> zparts;
    bool any_z = false;
    int scanned = 0, invalid = 0;
};

void decode_point(const uint8_t* c, size_t len, int shape, CoordSys sys, const BngToWgs& bng, bool& ok, LatLon& out, float& z) {
    ok = false;
    if (len < 20 || shape % 10 != 1) return;
    double x = rd_f64(c + 4), y = rd_f64(c + 12);
    if (!std::isfinite(x) || !std::isfinite(y)) return;
    z = (float)y;
    if (shape % 10 == 1 && shape >= 10 && len >= 28) z = rd_f32(c + 20);
    if (sys == CoordSys::Bng) out = bng.to_wgs(x, y);
    else out = {y, x};
    ok = std::isfinite(out.lat) && std::isfinite(out.lon) && std::fabs(out.lat) <= 90 &&
         std::fabs(out.lon) <= 180 && !(out.lat == 0 && out.lon == 0);
}

ShpOut read_shp_polylines(const std::vector<uint8_t>& d, CoordSys sys, const BngToWgs& bng) {
    ShpOut out;
    if (d.size() < 100) { out.invalid = 1; return out; }
    size_t at = 100;
    while (at + 8 <= d.size()) {
        uint32_t words = rd_u32be(d.data() + at + 4);
        size_t len = (size_t)words * 2;
        size_t c = at + 8;
        if (c + len > d.size() || len < 4) break;
        int shape = rd_i32(d.data() + c);
        if (shape % 10 != 3 && shape % 10 != 5) { at = c + len; continue; }
        ++out.scanned;
        if (shape % 10 != 3 || len < 44) { ++out.invalid; at = c + len; continue; }
        int nparts = rd_i32(d.data() + c + 36);
        int npts = rd_i32(d.data() + c + 40);
        size_t parts_at = c + 44;
        size_t pts_at = parts_at + (size_t)std::max(0, nparts) * 4;
        if (nparts <= 0 || npts <= 0 || nparts > 10000 || pts_at + (size_t)npts * 16 > c + len) {
            ++out.invalid;
            at = c + len;
            continue;
        }
        bool has_z = (shape == 13 || shape == 23 || shape == 15 || shape == 25);
        size_t z_at = pts_at + (size_t)npts * 16 + 16;
        bool z_ok = has_z && z_at + (size_t)npts * 8 <= c + len;
        for (int p = 0; p < nparts; ++p) {
            int s = rd_i32(d.data() + parts_at + p * 4);
            int e = (p + 1 < nparts) ? rd_i32(d.data() + parts_at + (p + 1) * 4) : npts;
            s = std::max(0, s);
            e = std::min(e, npts);
            if (e - s < 2) continue;
            std::vector<LatLon> pts;
            std::vector<float> zs;
            pts.reserve((size_t)(e - s));
            bool good = true;
            for (int i = s; i < e; ++i) {
                double x = rd_f64(d.data() + pts_at + (size_t)i * 16);
                double y = rd_f64(d.data() + pts_at + (size_t)i * 16 + 8);
                LatLon ll = (sys == CoordSys::Bng) ? bng.to_wgs(x, y) : LatLon{y, x};
                if (!std::isfinite(ll.lat) || !std::isfinite(ll.lon) || std::fabs(ll.lat) > 90 ||
                    std::fabs(ll.lon) > 180 || (ll.lat == 0 && ll.lon == 0)) {
                    good = false;
                    break;
                }
                pts.push_back(ll);
                if (z_ok) zs.push_back((float)rd_f64(d.data() + z_at + (size_t)i * 8));
            }
            if (!good || pts.size() < 2) { ++out.invalid; continue; }
            if (z_ok) out.any_z = true;
            out.parts.push_back(std::move(pts));
            out.zparts.push_back(std::move(zs));
        }
        at = c + len;
    }
    return out;
}

}  // namespace

bool Store::open(const std::string& zip_path, const std::string& cache_dir) {
    close();
    double t0 = now_ms();
    Info& info = impl_->info;
    info.zip_path = zip_path;
    std::error_code ec;
    if (zip_path.empty()) { info.error = "NWR: no zip path set"; return false; }
    if (!fs::exists(zip_path, ec) || !fs::is_regular_file(zip_path, ec)) {
        info.error = "NWR: file not found: " + zip_path;
        return false;
    }
    std::string low = lower(zip_path);
    if (low.size() < 4 || low.substr(low.size() - 4) != ".zip") {
        info.error = "That file is not a zip file. Choose the Track Model .zip file.";
        return false;
    }
    std::error_code ec_sz, ec_tm;
    uint64_t zsize = (uint64_t)fs::file_size(zip_path, ec_sz);
    auto ftime = fs::last_write_time(zip_path, ec_tm);
    // Key: path + size + write time.
    uint64_t mticks = 0;
    if (!ec_tm) mticks = (uint64_t)ftime.time_since_epoch().count();
    char keybuf[64];
    std::snprintf(keybuf, sizeof(keybuf), "%016llx", (unsigned long long)fnv1a(zip_path + "|" + std::to_string((unsigned long long)mticks) + "|" + std::to_string((unsigned long long)zsize)));
    std::string cdir = cache_dir.empty() ? "." : cache_dir;
    std::error_code ec2;
    fs::create_directories(cdir, ec2);
    std::string index_path = cdir + "/nwr_" + keybuf + ".owidx";
    info.index_path = index_path;

    // Try the cached index first. Use C stdio only (no C++ iostream state in
    // the Godot extension).
    {
        FILE* f = std::fopen(index_path.c_str(), "rb");
        if (f) {
            std::vector<uint8_t> hdr(52);
            size_t hn = std::fread(hdr.data(), 1, 52, f);
            if (hn == 52 && std::memcmp(hdr.data(), "OWNWIDX2", 8) == 0) {
                Reader r{hdr.data(), hdr.size(), 8, true};
                uint32_t ver = r.u32();
                uint64_t sz = r.u64();
                uint64_t mt = r.u64();
                uint32_t nl = r.u32(), nn = r.u32(), nw = r.u32();
                uint8_t flags = r.u8();
                uint8_t bngf = r.u8();
                r.u16();
                uint64_t blob_off = r.u64();
                if (r.ok && ver == 3 && sz == zsize && mt == mticks && nl < 5000000 && nn < 5000000) {
                    std::vector<uint8_t> lt((size_t)nl * 32), nt((size_t)nn * 24);
                    size_t ln = std::fread(lt.data(), 1, lt.size(), f);
                    size_t nnr = std::fread(nt.data(), 1, nt.size(), f);
                    std::fclose(f);
                    f = nullptr;
                    if (ln == lt.size() && nnr == nt.size()) {
                        impl_->links.resize(nl);
                        impl_->nodes.resize(nn);
                        {
                            for (uint32_t i = 0; i < nl; ++i) {
                                const uint8_t* p = lt.data() + (size_t)i * 32;
                                impl_->links[i].minlat = rd_f32(p); impl_->links[i].minlon = rd_f32(p + 4);
                                impl_->links[i].maxlat = rd_f32(p + 8); impl_->links[i].maxlon = rd_f32(p + 12);
                                std::memcpy(&impl_->links[i].offset, p + 16, 8);
                                impl_->links[i].len = (uint32_t)rd_i32(p + 24);
                            }
                            for (uint32_t i = 0; i < nn; ++i) {
                                const uint8_t* p = nt.data() + (size_t)i * 24;
                                impl_->nodes[i].lat = rd_f32(p); impl_->nodes[i].lon = rd_f32(p + 4);
                                impl_->nodes[i].valency = rd_i32(p + 8);
                                std::memcpy(&impl_->nodes[i].id, p + 12, 8);
                            }
                            impl_->blob = std::fopen(index_path.c_str(), "rb");
                            if (impl_->blob) {
                                impl_->blob_offset = blob_off;
                                info.index_hit = true;
                                info.ok = true;
                                info.links = (int)nl; info.nodes = (int)nn;
                                info.has_z = (flags & 1) != 0;
                                info.bng = (bngf & 1) != 0;
                                info.links_scanned = info.links; info.links_invalid = 0;
                                info.last_open_ms = now_ms() - t0;
                                // Switch / diamond counts come from valency in the node table.
                                int sw = 0, di = 0;
                                for (auto& nd : impl_->nodes) { if (nd.valency >= 4) di++; else if (nd.valency == 3) sw++; }
                                info.switches = sw; info.diamonds = di;
                                return true;
                            }
                        }
                    }
                }
            }
            if (f) std::fclose(f);
        }
    }

    // Slow path: read the zip and build the index.
    Zip zip;
    if (!zip.open(zip_path)) {
        info.error = "That file is not a zip file. Choose the Track Model .zip file.";
        return false;
    }
    int li = -1, ni = -1;
    for (size_t i = 0; i < zip.entries.size(); ++i) {
        const ZipEntry& e = zip.entries[i];
        if (e.ext != "shp") continue;
        int l = layer_of_stem(e.stem);
        if (l == 0 && li < 0) li = (int)i;
        if (l == 1 && ni < 0) ni = (int)i;
    }
    if (li < 0 || ni < 0) {
        std::string layers;
        for (auto& e : zip.entries) if (e.ext == "shp") { if (!layers.empty()) layers += ", "; layers += e.name; }
        info.error = "That zip has no Track Model layers. It needs Railway Links and Railway Nodes. It holds .shp layers: " + (layers.empty() ? "(none)" : layers);
        return false;
    }
    const ZipEntry& le = zip.entries[(size_t)li];
    const ZipEntry& ne = zip.entries[(size_t)ni];
    auto read_prj = [&](const ZipEntry& e) {
        int pi = zip.find_companion(e, "prj");
        std::vector<uint8_t> d;
        if (pi >= 0 && zip.read(zip.entries[(size_t)pi], d)) return std::string(d.begin(), d.end());
        return std::string();
    };
    std::string prj = read_prj(le);
    if (prj.empty()) prj = read_prj(ne);
    info.prj = prj;
    CoordSys sys = coord_sys_from_prj(prj);
    if (sys == CoordSys::Unknown) {
        info.error = "NWR: the .prj says this zip is not WGS84 lon/lat or British National Grid; cannot place it.";
        return false;
    }
    BngToWgs bng;
    info.bng = sys == CoordSys::Bng;

    // Links shapefile.
    std::vector<uint8_t> shp;
    if (!zip.read(le, shp)) { info.error = "NWR: cannot read the links shapefile from the zip"; return false; }
    ShpOut links = read_shp_polylines(shp, sys, bng);
    info.links_scanned = links.scanned;
    info.links_invalid = links.invalid;
    shp.clear(); shp.shrink_to_fit();
    if (links.parts.empty()) {
        info.error = "NWR: the links layer has no usable lines";
        return false;
    }
    // Links DBF (the buffer must outlive the Dbf view).
    Dbf ldbf;
    std::vector<uint8_t> link_dbf_bytes;
    {
        int di = zip.find_companion(le, "dbf");
        if (di >= 0 && zip.read(zip.entries[(size_t)di], link_dbf_bytes)) ldbf.parse(link_dbf_bytes);
    }
    std::vector<uint8_t> blob;
    std::vector<LinkEntry> lent;
    lent.reserve(links.parts.size());
    size_t rec_i = 0;
    std::map<std::string, std::string> rec;
    static const std::set<std::string> stop = {"link", "node", "waymark"};
    for (size_t i = 0; i < links.parts.size(); ++i) {
        const auto& pts = links.parts[i];
        bool has_z = !links.zparts[i].empty() && links.zparts[i].size() == pts.size();
        if (has_z) {
            double zmin = 1e30, zmax = -1e30;
            for (float z : links.zparts[i]) if (std::isfinite(z)) { zmin = std::min(zmin, (double)z); zmax = std::max(zmax, (double)z); }
            // Real 2D layers sometimes carry all-zero Z; treat that as no heights.
            if (!(zmax > -90.0 && zmin < 4000.0) || (std::fabs(zmax) < 1e-6 && std::fabs(zmin) < 1e-6)) has_z = false;
        }
        Link L;
        L.has_z = has_z;
        long long raw_id = 0;
        bool has_id = false;
        std::string idtxt;
        if (ldbf.d && ldbf.record(rec_i, rec)) {
            idtxt = pick(rec, {"assetid", "linkid", "id"});
            if (!idtxt.empty()) {
                try { raw_id = std::stoll(idtxt); has_id = true; } catch (...) {}
            }
            L.elr = pick(rec, {"elr", "elr_code"});
            L.track_id = pick(rec, {"trackid", "track", "trackno"});
            L.start_ch = pick_num(rec, {"start", "startchainage"}, &L.has_ch);
            bool has_e = false;
            L.end_ch = pick_num(rec, {"end", "endchainage"}, &has_e);
            L.has_ch = L.has_ch && has_e;
        }
        L.id = has_id ? raw_id : (long long)(rec_i + 1);
        L.zip_index = (int)rec_i;
        ++rec_i;
        // Multiple parts: first keeps the ID, later parts get id*100+p as in the old reader.
        (void)stop;
        L.pts = pts;
        if (has_z) L.z = links.zparts[i];
        double minlat = 90, minlon = 180, maxlat = -90, maxlon = -180;
        for (auto& p : L.pts) {
            minlat = std::min(minlat, p.lat); maxlat = std::max(maxlat, p.lat);
            minlon = std::min(minlon, p.lon); maxlon = std::max(maxlon, p.lon);
        }
        // Encode record.
        LinkEntry e;
        e.minlat = (float)minlat; e.minlon = (float)minlon; e.maxlat = (float)maxlat; e.maxlon = (float)maxlon;
        e.offset = blob.size();
        std::vector<uint8_t>& b = blob;
        wr_i64(b, L.id);
        uint8_t fl = (uint8_t)((L.has_ch ? 1 : 0) | (L.has_z ? 2 : 0));
        b.push_back(fl);
        if (L.has_ch) { wr_f64(b, L.start_ch); wr_f64(b, L.end_ch); }
        wr_str(b, L.elr);
        wr_str(b, L.track_id);
        wr_u32(b, (uint32_t)L.pts.size());
        for (size_t k = 0; k < L.pts.size(); ++k) {
            wr_f64(b, L.pts[k].lat);
            wr_f64(b, L.pts[k].lon);
            if (L.has_z) wr_f32(b, L.z[k]);
        }
        e.len = (uint32_t)(blob.size() - e.offset);
        lent.push_back(e);
        if (L.has_z) info.has_z = true;
    }
    links.parts.clear(); links.zparts.clear();

    // Nodes shapefile: points.
    std::vector<uint8_t> nshp;
    if (!zip.read(ne, nshp)) { info.error = "NWR: cannot read the nodes shapefile from the zip"; return false; }
    Dbf ndbf;
    std::vector<uint8_t> node_dbf_bytes;
    {
        int di = zip.find_companion(ne, "dbf");
        if (di >= 0 && zip.read(zip.entries[(size_t)di], node_dbf_bytes)) ndbf.parse(node_dbf_bytes);
    }
    std::vector<NodeEntry> nent;
    {
        if (nshp.size() < 100) { info.error = "NWR: the nodes shapefile is too short"; return false; }
        size_t at = 100, idx = 0;
        while (at + 8 <= nshp.size()) {
            uint32_t words = rd_u32be(nshp.data() + at + 4);
            size_t len = (size_t)words * 2;
            size_t c = at + 8;
            if (c + len > nshp.size() || len < 4) break;
            int shape = rd_i32(nshp.data() + c);
            bool okp = false;
            LatLon ll; float z = 0;
            decode_point(nshp.data() + c, len, shape, sys, bng, okp, ll, z);
            if (okp) {
                NodeEntry e;
                e.lat = (float)ll.lat; e.lon = (float)ll.lon;
                long long id = (long long)(idx + 1);
                int val = 0;
                if (ndbf.d && ndbf.record(idx, rec)) {
                    bool hv = false;
                    double v = pick_num(rec, {"valency", "numlinks", "nolinks", "degree", "linkcount"}, &hv);
                    if (hv) val = (int)std::llround(v);
                    std::string itxt = pick(rec, {"assetid", "nodeid", "id"});
                    if (!itxt.empty()) { try { id = std::stoll(itxt); } catch (...) {} }
                }
                e.valency = val;
                e.id = id;
                nent.push_back(e);
            }
            ++idx;
            at = c + len;
        }
    }
    if (lent.empty()) { info.error = "NWR: the links layer has no valid links"; return false; }
    // Count switch / diamond from valency, else from link endpoint valency
    // computed by the world window (valency 0 here).
    int sw = 0, di = 0;
    for (auto& nd : nent) { if (nd.valency >= 4) di++; else if (nd.valency == 3) sw++; }
    // Write the index atomically: header, link table, node table, blob.
    {
        uint64_t blob_off = 52 + (uint64_t)lent.size() * 32 + (uint64_t)nent.size() * 24;
        std::vector<uint8_t> out;
        out.reserve((size_t)blob_off + blob.size());
        out.insert(out.end(), {'O','W','N','W','I','D','X','2'});
        wr_u32(out, 3);
        wr_u64(out, zsize);
        wr_u64(out, mticks);
        wr_u32(out, (uint32_t)lent.size());
        wr_u32(out, (uint32_t)nent.size());
        wr_u32(out, 0);
        out.push_back((uint8_t)(info.has_z ? 1 : 0));
        out.push_back((uint8_t)(info.bng ? 1 : 0));
        wr_u16(out, 0);
        wr_u64(out, blob_off);
        for (auto& e : lent) {
            wr_f32(out, e.minlat); wr_f32(out, e.minlon); wr_f32(out, e.maxlat); wr_f32(out, e.maxlon);
            wr_u64(out, e.offset); wr_u32(out, e.len); wr_u32(out, 0);
        }
        for (auto& e : nent) {
            wr_f32(out, e.lat); wr_f32(out, e.lon); wr_i32(out, e.valency); wr_i64(out, e.id); wr_u32(out, 0);
        }
        out.insert(out.end(), blob.begin(), blob.end());
        std::string tmp = index_path + ".tmp";
        {
            FILE* wf = std::fopen(tmp.c_str(), "wb");
            if (wf) { std::fwrite(out.data(), 1, out.size(), wf); std::fclose(wf); }
        }
        std::error_code ec3;
        fs::rename(tmp, index_path, ec3);
        if (ec3) { std::remove(tmp.c_str()); }
    }
    impl_->links = std::move(lent);
    impl_->nodes = std::move(nent);
    impl_->blob_offset = 52 + (uint64_t)impl_->links.size() * 32 + (uint64_t)impl_->nodes.size() * 24;
    impl_->blob = std::fopen(index_path.c_str(), "rb");
    if (!impl_->blob) {
        // Index file could not be reopened: keep tables but window reads fail.
        info.error = "NWR: could not open the index file " + index_path;
        return false;
    }
    info.ok = true;
    info.links = (int)impl_->links.size();
    info.nodes = (int)impl_->nodes.size();
    info.switches = sw;
    info.diamonds = di;
    info.index_hit = false;
    info.last_open_ms = now_ms() - t0;
    return true;
}

bool Store::has_links_in(const Bbox& b) {
    if (!impl_->info.ok) return false;
    for (const auto& e : impl_->links)
        if (e.maxlon >= b.west && e.minlon <= b.east && e.maxlat >= b.south && e.minlat <= b.north) return true;
    return false;
}

std::vector<Link> Store::links_in(const Bbox& b) {
    std::vector<Link> out;
    if (!impl_->info.ok) return out;
    impl_->info.window_reads++;
    std::vector<uint8_t> buf;
    for (const auto& e : impl_->links) {
        if (e.maxlon < b.west || e.minlon > b.east || e.maxlat < b.south || e.minlat > b.north) continue;
        if (!impl_->read_blob(e.offset, e.len, buf)) continue;
        Link L;
        if (Impl::decode_link(buf.data(), buf.size(), L)) {
            out.push_back(std::move(L));
            impl_->info.window_links++;
        }
    }
    return out;
}

std::vector<Node> Store::nodes_in(const Bbox& b) {
    std::vector<Node> out;
    if (!impl_->info.ok) return out;
    for (const auto& e : impl_->nodes) {
        if (e.lon < b.west || e.lon > b.east || e.lat < b.south || e.lat > b.north) continue;
        Node n;
        n.id = e.id;
        n.pos = {e.lat, e.lon};
        n.valency = e.valency;
        out.push_back(n);
    }
    return out;
}

// ---------------------------------------------------------------- route plan

namespace {

double point_seg_m(LatLon p, LatLon a, LatLon b, LatLon* out, double* t_out) {
    double latm = 111132.92, lonm = 111412.84 * std::cos(rad(p.lat));
    double ax = (a.lon - p.lon) * lonm, ay = (a.lat - p.lat) * latm;
    double bx = (b.lon - p.lon) * lonm, by = (b.lat - p.lat) * latm;
    double dx = bx - ax, dy = by - ay;
    double L2 = dx * dx + dy * dy;
    double t = L2 > 1e-9 ? -(ax * dx + ay * dy) / L2 : 0.0;
    t = std::max(0.0, std::min(1.0, t));
    double qx = ax + dx * t, qy = ay + dy * t;
    if (out) *out = {p.lat + qy / latm, p.lon + qx / lonm};
    if (t_out) *t_out = t;
    return std::sqrt(qx * qx + qy * qy);
}

double polyline_len(const std::vector<LatLon>& pts) {
    double L = 0;
    for (size_t i = 1; i < pts.size(); ++i) L += Store::haversine_m(pts[i - 1], pts[i]);
    return L;
}

struct Snap {
    int link = -1;
    double t = 0;       // fraction along the whole link (by segment index + local t)
    int seg = 0;
    double segt = 0;
    LatLon pos;
    double dist = 1e30;
};

// Point at a fraction along a link (by segments).
LatLon link_at(const Link& L, int seg, double t) {
    return {L.pts[seg].lat + (L.pts[seg + 1].lat - L.pts[seg].lat) * t,
            L.pts[seg].lon + (L.pts[seg + 1].lon - L.pts[seg].lon) * t};
}

std::vector<Snap> nearest_snaps(const std::vector<Link>& links, LatLon p, double max_m, double margin) {
    std::vector<std::pair<double, Snap>> all;
    for (size_t li = 0; li < links.size(); ++li) {
        const Link& L = links[li];
        if (L.pts.size() < 2) continue;
        double dmin = 1e30;
        int bs = 0; double bt = 0; LatLon bp;
        for (size_t s = 0; s + 1 < L.pts.size(); ++s) {
            LatLon q; double t;
            double d = point_seg_m(p, L.pts[s], L.pts[s + 1], &q, &t);
            if (d < dmin) { dmin = d; bs = (int)s; bt = t; bp = q; }
        }
        if (dmin <= max_m) {
            Snap s; s.link = (int)li; s.seg = bs; s.segt = bt; s.pos = bp; s.dist = dmin;
            all.push_back({dmin, s});
        }
    }
    std::sort(all.begin(), all.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<Snap> out;
    if (all.empty()) return out;
    double limit = all.front().first + margin;
    for (const auto& e : all) {
        if (e.first > limit || out.size() >= 8) break;
        out.push_back(e.second);
    }
    return out;
}

Snap nearest_snap(const std::vector<Link>& links, LatLon p, double max_m) {
    std::vector<Snap> s = nearest_snaps(links, p, max_m, 0.0);
    if (s.empty()) { Snap none; none.link = -1; return none; }
    return s.front();
}

std::vector<LatLon> link_sub(const Link& L, int seg0, double t0, int seg1, double t1) {
    std::vector<LatLon> out;
    out.push_back(link_at(L, seg0, t0));
    for (int s = seg0 + 1; s <= seg1; ++s) out.push_back(L.pts[(size_t)s]);
    if (seg1 == seg0) out.back() = link_at(L, seg0, t1);
    else {
        LatLon e = link_at(L, seg1, t1);
        if (Store::haversine_m(out.back(), e) > 1e-6) out.push_back(e);
    }
    return out;
}

// Append points of seg to out until acc reaches limit; returns true when the
// limit is reached (the last point is cut at the limit).
bool append_limited(std::vector<LatLon>& out, const std::vector<LatLon>& seg, double& acc, double limit) {
    for (size_t i = 0; i < seg.size(); ++i) {
        if (out.empty()) { out.push_back(seg[i]); continue; }
        double d = Store::haversine_m(out.back(), seg[i]);
        if (d < 1e-6) continue;
        if (acc + d >= limit - 1e-9) {
            double u = std::max(0.0, std::min(1.0, (limit - acc) / d));
            if (u > 0.0) {
                LatLon q{out.back().lat + (seg[i].lat - out.back().lat) * u,
                         out.back().lon + (seg[i].lon - out.back().lon) * u};
                out.push_back(q);
            }
            acc = limit;
            return true;
        }
        acc += d;
        out.push_back(seg[i]);
    }
    return false;
}

// Continue past the end snap along the NWR links that really carry on from
// the end link: to the dead end of the track data, or limit metres.
void extend_route_tail(std::vector<LatLon>& pts, const std::vector<Link>& links, int cur_link,
                       int seg, double segt, int dir, double limit) {
    if (pts.size() < 2 || links.empty() || cur_link < 0 || cur_link >= (int)links.size()) return;
    double acc = 0.0;
    const Link& L0 = links[(size_t)cur_link];
    int lastseg = (int)L0.pts.size() - 2;
    if (lastseg < 0) return;
    std::vector<LatLon> seg0;
    if (dir > 0) seg0 = link_sub(L0, seg, segt, lastseg, 1.0);
    else {
        seg0 = link_sub(L0, 0, 0.0, seg, segt);
        std::reverse(seg0.begin(), seg0.end());
    }
    if (append_limited(pts, seg0, acc, limit)) return;
    int cur = cur_link;
    while (acc < limit - 0.01) {
        LatLon endp = pts.back();
        double ax = 0.0, ay = 0.0;
        for (int i = (int)pts.size() - 2; i >= 0; --i) {
            double latm = 111132.92, lonm = 111412.84 * std::cos(rad(pts[(size_t)i].lat));
            double dx = (endp.lon - pts[(size_t)i].lon) * lonm, dy = (endp.lat - pts[(size_t)i].lat) * latm;
            double l = std::sqrt(dx * dx + dy * dy);
            if (l > 0.5) { ax = dx / l; ay = dy / l; break; }
        }
        int best_j = -1, best_dir = 0;
        double best = 0.2;
        for (size_t j = 0; j < links.size(); ++j) {
            if ((int)j == cur) continue;
            const Link& L = links[j];
            for (int side = 0; side < 2; ++side) {
                LatLon e = side == 0 ? L.pts.front() : L.pts.back();
                if (Store::haversine_m(e, endp) > 6.0) continue;
                double latm = 111132.92, lonm = 111412.84 * std::cos(rad(e.lat));
                double ux = 0.0, uy = 0.0;
                // Direction of the link going away from this end.
                for (size_t k = 1; k < L.pts.size(); ++k) {
                    const LatLon& q = side == 0 ? L.pts[k] : L.pts[L.pts.size() - 1 - k];
                    double dx = (q.lon - e.lon) * lonm, dy = (q.lat - e.lat) * latm;
                    double l = std::sqrt(dx * dx + dy * dy);
                    if (l > 0.5) { ux = dx / l; uy = dy / l; break; }
                }
                if (ux == 0.0 && uy == 0.0) continue;
                double dot = ax * ux + ay * uy;
                if (dot > best) { best = dot; best_j = (int)j; best_dir = side == 0 ? 1 : -1; }
            }
        }
        if (best_j < 0) break;
        const Link& L = links[(size_t)best_j];
        std::vector<LatLon> nxt;
        if (best_dir > 0) nxt = L.pts;
        else nxt.assign(L.pts.rbegin(), L.pts.rend());
        cur = best_j;
        if (append_limited(pts, nxt, acc, limit)) break;
    }
}

double polyline_len_n(const std::vector<LatLon>& pts, int n) {
    double L = 0;
    for (int i = 1; i < n && i < (int)pts.size(); ++i) L += Store::haversine_m(pts[(size_t)i - 1], pts[(size_t)i]);
    return L;
}

// True when the route doubles back on itself: somewhere along it the
// direction of travel over the next few metres is opposite to the direction
// over the previous few metres.
bool route_has_reversal(const std::vector<LatLon>& pts) {
    const int n = (int)pts.size();
    for (int i = 2; i + 2 < n; ++i) {
        int j = i - 1;
        double back = Store::haversine_m(pts[(size_t)i], pts[(size_t)j]);
        while (j > 0 && back < 4.0) {
            double d = Store::haversine_m(pts[(size_t)j], pts[(size_t)(j - 1)]);
            if (back + d > 4.0) break;
            back += d; --j;
        }
        int k = i + 1;
        double fwd = Store::haversine_m(pts[(size_t)i], pts[(size_t)k]);
        while (k + 1 < n && fwd < 4.0) {
            double d = Store::haversine_m(pts[(size_t)k], pts[(size_t)k + 1]);
            if (fwd + d > 4.0) break;
            fwd += d; ++k;
        }
        if (back < 3.0 || fwd < 3.0) continue;
        double latm = 111132.92, lonm = 111412.84 * std::cos(rad(pts[(size_t)i].lat));
        double ax = (pts[(size_t)i].lon - pts[(size_t)j].lon) * lonm;
        double ay = (pts[(size_t)i].lat - pts[(size_t)j].lat) * latm;
        double bx = (pts[(size_t)k].lon - pts[(size_t)i].lon) * lonm;
        double by = (pts[(size_t)k].lat - pts[(size_t)i].lat) * latm;
        double la = std::sqrt(ax * ax + ay * ay), lb = std::sqrt(bx * bx + by * by);
        if (la < 1e-6 || lb < 1e-6) continue;
        if ((ax * bx + ay * by) / (la * lb) < -0.5) return true;
    }
    return false;
}

}  // namespace

RoutePlan Store::plan(LatLon start, LatLon end) {
    RoutePlan res;
    if (!impl_->info.ok) { res.error = "NWR Track Model is not loaded"; return res; }
    double midlat = 0.5 * (start.lat + end.lat);
    double latm = 111132.92, lonm = 111412.84 * std::cos(rad(midlat));
    double dlat = (end.lat - start.lat), dlon = (end.lon - start.lon);
    double dist_m = std::sqrt(dlat * dlat * latm * latm + dlon * dlon * lonm * lonm);
    // Window around the line between the two points: first tight, then wider.
    std::vector<double> pads = {std::max(2500.0, dist_m * 0.25), std::max(6000.0, dist_m * 0.6), 20000.0};
    std::vector<Link> links;
    for (double pad_m : pads) {
        Bbox b;
        b.south = std::min(start.lat, end.lat) - pad_m / latm;
        b.north = std::max(start.lat, end.lat) + pad_m / latm;
        b.west = std::min(start.lon, end.lon) - pad_m / lonm;
        b.east = std::max(start.lon, end.lon) + pad_m / lonm;
        links = links_in(b);
        if (links.size() < 2) continue;
        // At a station or between parallel tracks the nearest link can be the
        // wrong track, forcing the planner to reverse through a crossover.
        // Keep every link within 2.5 m of the nearest one as a snap candidate.
        std::vector<Snap> sa_cands = nearest_snaps(links, start, 4000.0, 2.5);
        std::vector<Snap> sb_cands = nearest_snaps(links, end, 4000.0, 2.5);
        Snap sa = sa_cands.empty() ? Snap{} : sa_cands.front();
        Snap sb = sb_cands.empty() ? Snap{} : sb_cands.front();
        if (sa_cands.empty()) sa.link = -1;
        if (sb_cands.empty()) sb.link = -1;
        // Keep only links connected to a corridor between the two snapped links
        // (simple BFS on endpoints) to keep Dijkstra small on dense data.
        if (sa.link >= 0 && sb.link >= 0) {
            res.start_snap_m = sa.dist;
            res.end_snap_m = sb.dist;
            res.can_drive = sa.dist <= 250.0 && sb.dist <= 250.0;
            res.from_index = impl_->info.index_hit;
            // Same link: direct sub-polyline.
            if (sa.link == sb.link) {
                const Link& L = links[(size_t)sa.link];
                bool fwd = (sa.seg < sb.seg) || (sa.seg == sb.seg && sa.segt <= sb.segt);
                std::vector<LatLon> trip;
                if (fwd) trip = link_sub(L, sa.seg, sa.segt, sb.seg, sb.segt);
                else {
                    trip = link_sub(L, sb.seg, sb.segt, sa.seg, sa.segt);
                    std::reverse(trip.begin(), trip.end());
                }
                res.trip_point_count = (int)trip.size();
                res.length_m = polyline_len(trip);
                std::vector<LatLon> pts = std::move(trip);
                extend_route_tail(pts, links, sa.link, sb.seg, sb.segt, fwd ? 1 : -1, ROUTE_OVERRUN_M);
                res.route_length_m = polyline_len(pts);
                res.overrun_m = std::max(0.0, res.route_length_m - res.length_m);
                res.points = std::move(pts);
                res.links_used = 1;
                res.ok = res.points.size() >= 2;
                if (!res.ok) res.error = "No NWR link near the start and end";
                return res;
            }
            // Build the shortest route through the graph for one set of end snap
            // candidates. The route is checked for a reversal; the caller picks
            // a non-reversing route when one exists.
            struct CandResult {
                bool ok = false;
                bool reversal = false;
                double score = 1e30;
                double start_snap = 0.0;
                double end_snap = 0.0;
                RoutePlan rp;
            };
            auto plan_with = [&](const std::vector<Snap>& scands) -> CandResult {
                CandResult cr;
                RoutePlan& rp = cr.rp;
                // Graph: vertices are link ends. Snap link ends to NWR nodes within 5 m,
                // else cluster link ends within 6 m. Vertex ids: node index or cluster.
                Bbox wb = b.expand(0.01);
                std::vector<Node> nodes = nodes_in(wb);
                // Spatial hash for nodes (cell ~ 20 m).
                double ncell = 0.0002;
                std::unordered_map<uint64_t, std::vector<int>> nhash;
                for (size_t i = 0; i < nodes.size(); ++i) {
                    int64_t cy = (int64_t)std::floor(nodes[i].pos.lat / ncell);
                    int64_t cx = (int64_t)std::floor(nodes[i].pos.lon / ncell);
                    nhash[((uint64_t)(uint32_t)cy << 32) | (uint32_t)cx].push_back((int)i);
                }
                auto find_node = [&](LatLon p) -> int {
                    int64_t cy = (int64_t)std::floor(p.lat / ncell);
                    int64_t cx = (int64_t)std::floor(p.lon / ncell);
                    int best = -1; double bd = 5.0;
                    for (int dy = -1; dy <= 1; ++dy)
                        for (int dx = -1; dx <= 1; ++dx) {
                            auto it = nhash.find(((uint64_t)(uint32_t)(cy + dy) << 32) | (uint32_t)(cx + dx));
                            if (it == nhash.end()) continue;
                            for (int ni : it->second) {
                                double d = haversine_m(p, nodes[(size_t)ni].pos);
                                if (d <= bd) { bd = d; best = ni; }
                            }
                        }
                    return best;
                };
                // Vertex numbering: nodes first (0..nn-1), clusters after.
                int nn = (int)nodes.size();
                std::vector<int> endv(links.size() * 2, -1);
                // Cluster only link ends that are actually within 6 m of each other.
                // Two ends in a neighbouring grid cell can still be 20-30 m apart;
                // merging them creates a jump across the gap and a fold in the route.
                std::unordered_map<uint64_t, std::vector<int>> cluster;
                std::vector<LatLon> cluster_pos;
                int next_v = nn;
                auto cluster_v = [&](LatLon p) -> int {
                    int64_t cy = (int64_t)std::floor(p.lat / ncell);
                    int64_t cx = (int64_t)std::floor(p.lon / ncell);
                    int best_ci = -1;
                    double bd = 6.0;
                    for (int dy = -1; dy <= 1; ++dy)
                        for (int dx = -1; dx <= 1; ++dx) {
                            auto it = cluster.find(((uint64_t)(uint32_t)(cy + dy) << 32) | (uint32_t)(cx + dx));
                            if (it == cluster.end()) continue;
                            for (int ci : it->second) {
                                double d = haversine_m(p, cluster_pos[(size_t)ci]);
                                if (d <= bd) { bd = d; best_ci = ci; }
                            }
                        }
                    if (best_ci >= 0) return nn + best_ci;
                    int ci = (int)cluster_pos.size();
                    cluster_pos.push_back(p);
                    cluster[((uint64_t)(uint32_t)cy << 32) | (uint32_t)cx].push_back(ci);
                    return nn + ci;
                };
                for (size_t i = 0; i < links.size(); ++i) {
                    for (int side = 0; side < 2; ++side) {
                        LatLon p = side == 0 ? links[i].pts.front() : links[i].pts.back();
                        int v = find_node(p);
                        if (v < 0) v = cluster_v(p);
                        endv[i * 2 + side] = v;
                        if (v < nn) nodes[(size_t)v].degree++;
                    }
                }
                (void)endv;
                next_v = nn + (int)cluster_pos.size();
                // Adjacency: edges are links (both directions), plus start/end snap connectors.
                int Vs = next_v++;
                int Vt = next_v++;
                struct E { int to; double w; int link; int dir; };
                std::vector<std::vector<E>> adj((size_t)next_v);
                auto add_edge = [&](int a, int b, double w, int link, int dir) {
                    adj[(size_t)a].push_back({b, w, link, dir});
                    adj[(size_t)b].push_back({a, w, link, -dir});
                };
                for (size_t i = 0; i < links.size(); ++i) {
                    double L = polyline_len(links[i].pts);
                    add_edge(endv[i * 2], endv[i * 2 + 1], L, (int)i, 1);
                }
                for (const Snap& s : sa_cands) {
                    const Link& Ls = links[(size_t)s.link];
                    double head = polyline_len(link_sub(Ls, 0, 0.0, s.seg, s.segt));
                    double tail = polyline_len(link_sub(Ls, s.seg, s.segt, (int)Ls.pts.size() - 2, 1.0));
                    adj[(size_t)Vs].push_back({endv[s.link * 2], head, s.link, 1});
                    adj[(size_t)Vs].push_back({endv[s.link * 2 + 1], tail, s.link, -1});
                    adj[(size_t)endv[s.link * 2]].push_back({Vs, head, s.link, -1});
                    adj[(size_t)endv[s.link * 2 + 1]].push_back({Vs, tail, s.link, 1});
                }
                for (const Snap& s : scands) {
                    const Link& Lt = links[(size_t)s.link];
                    double head = polyline_len(link_sub(Lt, 0, 0.0, s.seg, s.segt));
                    double tail = polyline_len(link_sub(Lt, s.seg, s.segt, (int)Lt.pts.size() - 2, 1.0));
                    adj[(size_t)Vt].push_back({endv[s.link * 2], head, s.link, 1});
                    adj[(size_t)Vt].push_back({endv[s.link * 2 + 1], tail, s.link, -1});
                    adj[(size_t)endv[s.link * 2]].push_back({Vt, head, s.link, -1});
                    adj[(size_t)endv[s.link * 2 + 1]].push_back({Vt, tail, s.link, 1});
                }
                // Dijkstra (edge weights are metres; the graph is small enough without A*).
                std::vector<double> dist((size_t)next_v, 1e30);
                std::vector<int> prev_v((size_t)next_v, -1), prev_link((size_t)next_v, -1), prev_dir((size_t)next_v, 0);
                using Q = std::pair<double, int>;
                std::priority_queue<Q, std::vector<Q>, std::greater<Q>> pq;
                dist[(size_t)Vs] = 0;
                pq.push({0, Vs});
                while (!pq.empty()) {
                    auto [d, v] = pq.top(); pq.pop();
                    if (d > dist[(size_t)v] + 1e-9) continue;
                    if (v == Vt) break;
                    for (const E& e : adj[(size_t)v]) {
                        double nd = d + e.w;
                        if (nd < dist[(size_t)e.to] - 1e-9) {
                            dist[(size_t)e.to] = nd;
                            prev_v[(size_t)e.to] = v;
                            prev_link[(size_t)e.to] = e.link;
                            prev_dir[(size_t)e.to] = e.dir;
                            pq.push({nd, e.to});
                        }
                    }
                }
                if (dist[(size_t)Vt] >= 1e29) return cr;  // no path to this end snap
                // Reconstruct vertex path Vs -> ... -> Vt.
                std::vector<int> vpath;
                for (int v = Vt; v >= 0; v = prev_v[(size_t)v]) {
                    vpath.push_back(v);
                    if (v == Vs) break;
                }
                std::reverse(vpath.begin(), vpath.end());
                // Find which snap candidates the chosen path actually used.
                Snap sa_used = sa_cands.front(), sb_used = scands.front();
                if (vpath.size() >= 2) {
                    int sl = prev_link[(size_t)vpath[1]];
                    for (const Snap& s : sa_cands) if (s.link == sl) { sa_used = s; break; }
                    int el = prev_link[(size_t)Vt];
                    for (const Snap& s : scands) if (s.link == el) { sb_used = s; break; }
                }
                const Link& Ls = links[(size_t)sa_used.link];
                const Link& Lt = links[(size_t)sb_used.link];
                std::vector<LatLon> pts;
                auto append = [&](const std::vector<LatLon>& seg) {
                    for (const LatLon& p : seg) {
                        if (pts.empty() || haversine_m(pts.back(), p) > 0.05) pts.push_back(p);
                    }
                };
                pts.push_back(sa_used.pos);
                int used = 0;
                // Start link from the snap to the end the route leaves by. This leg
                // comes first: the interior loop below starts at the leave vertex.
                int leave = vpath.size() >= 2 ? vpath[1] : -1;
                {
                    std::vector<LatLon> seg;
                    if (leave == endv[sa_used.link * 2]) seg = link_sub(Ls, 0, 0.0, sa_used.seg, sa_used.segt);
                    else seg = link_sub(Ls, sa_used.seg, sa_used.segt, (int)Ls.pts.size() - 2, 1.0);
                    if (leave == endv[sa_used.link * 2]) std::reverse(seg.begin(), seg.end());
                    append(seg);
                    ++used;
                }
                for (size_t k = 1; k < vpath.size(); ++k) {
                    int a = vpath[k - 1], b = vpath[k];
                    int li = prev_link[(size_t)b];
                    int dir = prev_dir[(size_t)b];
                    if (li < 0) continue;
                    const Link& L = links[(size_t)li];
                    if ((a == Vs || b == Vs) || (a == Vt || b == Vt)) continue;  // snap link handled below
                    if (dir > 0) append(L.pts);
                    else append(std::vector<LatLon>(L.pts.rbegin(), L.pts.rend()));
                    ++used;
                }
                // End link: enter at the vertex the route arrives from, run to the end snap.
                int arrive = vpath.size() >= 2 ? vpath[vpath.size() - 2] : -1;
                {
                    std::vector<LatLon> seg;
                    if (arrive == endv[sb_used.link * 2]) seg = link_sub(Lt, 0, 0.0, sb_used.seg, sb_used.segt);
                    else seg = link_sub(Lt, sb_used.seg, sb_used.segt, (int)Lt.pts.size() - 2, 1.0);
                    if (arrive != endv[sb_used.link * 2]) std::reverse(seg.begin(), seg.end());
                    append(seg);
                    ++used;
                }
                append({sb_used.pos});
                const int trip_n = (int)pts.size();
                const int tail_dir = (arrive == endv[sb_used.link * 2]) ? 1 : -1;
            rp.trip_point_count = trip_n;
            rp.length_m = polyline_len_n(pts, trip_n);
            extend_route_tail(pts, links, sb_used.link, sb_used.seg, sb_used.segt, tail_dir, ROUTE_OVERRUN_M);
            rp.route_length_m = polyline_len(pts);
            rp.overrun_m = std::max(0.0, rp.route_length_m - rp.length_m);
            cr.reversal = route_has_reversal(pts);
            rp.points = std::move(pts);
            rp.links_used = used;
            rp.ok = rp.points.size() >= 2 && rp.length_m > 1.0;
            if (!rp.ok) rp.error = "NWR: no drivable NWR link route between these points";
            cr.ok = rp.ok;
            cr.start_snap = sa_used.dist;
            cr.end_snap = sb_used.dist;
            cr.score = rp.length_m + sb_used.dist;
            return cr;
            };
            // Use the shortest route through all end snaps. If it doubles back,
            // try each end snap with a wider snap window and keep the shortest
            // route without a reversal.
            CandResult first_res = plan_with(sb_cands);
            if (!first_res.ok) continue;  // try a wider window
            CandResult chosen = first_res;
            if (first_res.reversal) {
                CandResult best;
                std::vector<Snap> wide = nearest_snaps(links, end, 4000.0, 12.0);
                for (const Snap& s : wide) {
                    std::vector<Snap> one(1, s);
                    CandResult cr = plan_with(one);
                    if (!cr.ok || cr.reversal) continue;
                    if (!best.ok || cr.score < best.score) best = cr;
                }
                if (best.ok) chosen = best;
            }
            res = chosen.rp;
            res.start_snap_m = chosen.start_snap;
            res.end_snap_m = chosen.end_snap;
            res.can_drive = chosen.start_snap <= 250.0 && chosen.end_snap <= 250.0;
            res.from_index = impl_->info.index_hit;
            return res;
        }
    }
    res.error = "NWR: no NWR links near the start and end (or not connected)";
    return res;
}

}  // namespace ownwr
