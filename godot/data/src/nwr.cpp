// Network Rail Track Model reader (zip of ESRI shapefiles).
//
// The Track Model zip holds shapefiles: Railway Links (track centrelines
// between nodes), Railway Nodes (link ends: 3 links = switch, 4 links =
// diamond crossing) and Network Waymarks. The zip is read in place from
// memory and never unpacked to disk. Coordinates are British National Grid
// (EPSG:27700) and are converted to WGS84 lat/lon with PROJ.

#include "ow/data.hpp"

#include <proj.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <set>

#include "miniz.h"

#include "internal.hpp"

namespace fs = std::filesystem;

namespace ow {

namespace {

double rd_f64_le(const std::uint8_t* p) {
  double v;
  std::memcpy(&v, p, 8);
  return v;
}
std::int32_t rd_i32_le(const std::uint8_t* p) {
  std::int32_t v;
  std::memcpy(&v, p, 4);
  return v;
}
std::uint32_t rd_u32_be(const std::uint8_t* p) {
  return (static_cast<std::uint32_t>(p[0]) << 24) | (static_cast<std::uint32_t>(p[1]) << 16) |
         (static_cast<std::uint32_t>(p[2]) << 8) | p[3];
}

std::string stem_lower(const std::string& path) {
  std::string p = lower(path);
  std::size_t slash = p.find_last_of("/\\");
  if (slash != std::string::npos) p = p.substr(slash + 1);
  std::size_t dot = p.find_last_of('.');
  if (dot != std::string::npos) p = p.substr(0, dot);
  return p;
}

std::string ext_lower(const std::string& path) {
  std::string p = lower(path);
  std::size_t dot = p.find_last_of('.');
  return dot == std::string::npos ? "" : p.substr(dot + 1);
}

enum class Layer { Links, Nodes, Other };

Layer layer_of_stem(const std::string& stem) {
  if (stem.find("waymark") != std::string::npos || stem.find("milepost") != std::string::npos)
    return Layer::Other;
  if (stem.find("reference") != std::string::npos || stem.find("elr") != std::string::npos)
    return Layer::Other;
  if (stem.find("node") != std::string::npos) return Layer::Nodes;
  if (stem.find("link") != std::string::npos || stem.find("centreline") != std::string::npos ||
      stem.find("centerline") != std::string::npos || stem.find("trackline") != std::string::npos)
    return Layer::Links;
  return Layer::Other;
}

struct ZipEntry {
  std::string name;
  std::string base;
  std::string ext;
  std::size_t index = 0;
};

struct Zip {
  mz_zip_archive zip;
  std::vector<ZipEntry> entries;
  bool open(const std::string& path) {
    std::memset(&zip, 0, sizeof(zip));
    if (!mz_zip_reader_init_file(&zip, path.c_str(), 0)) return false;
    mz_uint n = mz_zip_reader_get_num_files(&zip);
    for (mz_uint i = 0; i < n; ++i) {
      char name[1024];
      mz_zip_reader_get_filename(&zip, i, name, sizeof(name));
      ZipEntry e;
      e.name = name;
      e.ext = ext_lower(e.name);
      e.base = e.ext.empty() ? lower(e.name) : lower(e.name.substr(0, e.name.size() - e.ext.size() - 1));
      e.index = i;
      entries.push_back(e);
    }
    return true;
  }
  ~Zip() {
    if (zip.m_pState) mz_zip_reader_end(&zip);
  }
  bool read(std::size_t index, std::vector<std::uint8_t>& out) {
    mz_zip_archive_file_stat st;
    if (!mz_zip_reader_file_stat(&zip, static_cast<mz_uint>(index), &st)) return false;
    out.resize(static_cast<std::size_t>(st.m_uncomp_size));
    if (out.empty()) return true;
    return mz_zip_reader_extract_to_mem(&zip, static_cast<mz_uint>(index), out.data(), out.size(),
                                        0) != 0;
  }
  int find_companion(const std::string& base, const std::string& ext) const {
    for (auto& e : entries)
      if (e.base == base && e.ext == ext) return static_cast<int>(e.index);
    return -1;
  }
};

// Minimal DBF reader: returns field name -> value for one record.
struct Dbf {
  struct Field {
    std::string name;
    char type = 'C';
    int length = 0;
  };
  std::vector<Field> fields;
  std::size_t record_len = 0, header_len = 0, num_records = 0;

  bool parse(const std::vector<std::uint8_t>& d) {
    if (d.size() < 32) return false;
    num_records = static_cast<std::size_t>(d[4]) | (static_cast<std::size_t>(d[5]) << 8) |
                  (static_cast<std::size_t>(d[6]) << 16) | (static_cast<std::size_t>(d[7]) << 24);
    header_len = static_cast<std::size_t>(d[8]) | (static_cast<std::size_t>(d[9]) << 8);
    record_len = static_cast<std::size_t>(d[10]) | (static_cast<std::size_t>(d[11]) << 8);
    std::size_t at = 32;
    while (at + 32 <= header_len && at + 32 <= d.size() && d[at] != 0x0D) {
      Field f;
      char nm[12];
      std::memcpy(nm, d.data() + at, 11);
      nm[11] = 0;
      f.name = trim(nm);
      f.type = static_cast<char>(d[at + 11]);
      f.length = d[at + 16];
      fields.push_back(f);
      at += 32;
    }
    return !fields.empty() && record_len > 0;
  }
  std::map<std::string, std::string> record(std::size_t i) const {
    std::map<std::string, std::string> out;
    return out;
  }
  std::map<std::string, std::string> record(const std::vector<std::uint8_t>& d,
                                            std::size_t i) const {
    std::map<std::string, std::string> out;
    std::size_t off = header_len + i * record_len;
    if (off + record_len > d.size()) return out;
    std::size_t p = off + 1;
    for (auto& f : fields) {
      if (p + f.length > off + record_len) break;
      std::string raw(reinterpret_cast<const char*>(d.data() + p), f.length);
      out[f.name] = trim(raw);
      p += f.length;
    }
    return out;
  }
};

std::string pick(const std::map<std::string, std::string>& rec,
                 std::initializer_list<const char*> keys) {
  for (auto* k : keys) {
    for (auto& [name, val] : rec)
      if (lower(name) == k && !val.empty()) return val;
  }
  return "";
}

struct CoordTransform {
  PJ_CONTEXT* ctx = nullptr;
  PJ* pj = nullptr;
  bool degrees = false;
  bool init(const std::string& prj, std::string& error) {
    std::string p = lower(prj);
    if (p.find("4326") != std::string::npos || p.find("wgs") != std::string::npos ||
        p.find("longlat") != std::string::npos) {
      degrees = true;
      return true;
    }
    ctx = proj_context_create();
    if (!ctx) {
      error = "PROJ context failed";
      return false;
    }
    // British National Grid (OSGB36) easting/northing -> OSGB36 lat/lon
    // (Airy 1830 transverse Mercator), then the standard 7-parameter Helmert
    // shift to WGS84. This needs no datum grid files, so it works offline.
    const char* pipeline =
        "+proj=pipeline "
        "+step +inv +proj=tmerc +lat_0=49 +lon_0=-2 +k=0.9996012717 +x_0=400000 +y_0=-100000 "
        "+ellps=airy "
        "+step +proj=push +v_3 "
        "+step +proj=cart +ellps=airy "
        "+step +proj=helmert +x=446.448 +y=-125.157 +z=542.06 +s=-20.489 "
        "+rx=0.1502 +ry=0.247 +rz=0.842 +convention=position_vector "
        "+step +inv +proj=cart +ellps=WGS84 "
        "+step +proj=pop +v_3 "
        "+step +proj=unitconvert +xy_in=rad +xy_out=deg";
    pj = proj_create(ctx, pipeline);
    if (!pj) {
      error = "PROJ could not create the British National Grid transform";
      return false;
    }
    return true;
  }
  LatLon to_wgs84(double x, double y) const {
    if (degrees) return {y, x};
    if (!pj) return {0, 0};
    PJ_COORD in = proj_coord(x, y, 0, 0);
    PJ_COORD out = proj_trans(pj, PJ_FWD, in);
    if (out.v[0] == HUGE_VAL) return {0, 0};
    return {out.v[1], out.v[0]};  // lon, lat
  }
  ~CoordTransform() {
    if (pj) proj_destroy(pj);
    if (ctx) proj_context_destroy(ctx);
  }
};

// Read one shapefile layer: polylines or points.
struct ShpRecord {
  int parts = 1;
  std::vector<LatLon> points;  // points: one item; polyline: all rings joined
};

bool read_shp_points(const std::vector<std::uint8_t>& d, int wanted_shape,
                     const CoordTransform& tf, std::vector<ShpRecord>& out, int& scanned) {
  if (d.size() < 100) return false;
  std::size_t at = 100;
  while (at + 8 <= d.size()) {
    std::uint32_t content_words = rd_u32_be(d.data() + at + 4);
    std::size_t len = static_cast<std::size_t>(content_words) * 2;
    std::size_t c = at + 8;
    if (c + len > d.size() || len < 4) break;
    std::int32_t shape = rd_i32_le(d.data() + c);
    if (shape == wanted_shape || shape == wanted_shape + 10 || shape == wanted_shape + 20) {
      ++scanned;
      if (shape % 10 == 1 && len >= 20) {  // Point
        ShpRecord r;
        r.points.push_back(tf.to_wgs84(rd_f64_le(d.data() + c + 4), rd_f64_le(d.data() + c + 12)));
        out.push_back(std::move(r));
      } else if (shape % 10 == 3 && len >= 44) {  // PolyLine
        std::int32_t nparts = rd_i32_le(d.data() + c + 36);
        std::int32_t npts = rd_i32_le(d.data() + c + 40);
        std::size_t parts_at = c + 44;
        std::size_t pts_at = parts_at + static_cast<std::size_t>(std::max(0, nparts)) * 4;
        if (nparts <= 0 || npts <= 0 ||
            pts_at + static_cast<std::size_t>(npts) * 16 > c + len)
          break;
        for (int p = 0; p < nparts; ++p) {
          int start = rd_i32_le(d.data() + parts_at + p * 4);
          int end = (p + 1 < nparts) ? rd_i32_le(d.data() + parts_at + (p + 1) * 4) : npts;
          start = std::max(0, start);
          end = std::min(end, npts);
          if (end - start < 2) continue;
          ShpRecord r;
          r.parts = nparts;
          for (int i = start; i < end; ++i) {
            double x = rd_f64_le(d.data() + pts_at + static_cast<std::size_t>(i) * 16);
            double y = rd_f64_le(d.data() + pts_at + static_cast<std::size_t>(i) * 16 + 8);
            r.points.push_back(tf.to_wgs84(x, y));
          }
          out.push_back(std::move(r));
        }
      }
    }
    at = c + len;
  }
  return true;
}

}  // namespace

std::string NwrModel::summary() const {
  int switches = 0, diamonds = 0;
  for (auto& n : nodes) {
    if (n.kind == "switch") ++switches;
    if (n.kind == "diamond") ++diamonds;
  }
  char buf[320];
  std::snprintf(buf, sizeof(buf),
                "NWR track model: %zu links, %zu nodes (%d switch, %d diamond), %d scanned, "
                "%d invalid, source=%s",
                links.size(), nodes.size(), switches, diamonds, links_scanned, links_invalid,
                source_zip.empty() ? "none" : source_zip.c_str());
  return buf;
}

static bool zip_has_track_layers(const std::string& path) {
  Zip zip;
  if (!zip.open(path)) return false;
  bool links = false, nodes = false;
  for (auto& e : zip.entries) {
    if (e.ext != "shp") continue;
    Layer l = layer_of_stem(stem_lower(e.name));
    if (l == Layer::Links) links = true;
    if (l == Layer::Nodes) nodes = true;
  }
  return links && nodes;
}

std::string find_nwr_zip(const std::string& dir) {
  if (dir.empty()) return "";
  std::error_code ec;
  if (!fs::exists(dir, ec)) return "";
  std::vector<std::string> found;
  for (auto it = fs::recursive_directory_iterator(dir, ec);
       !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
    if (!it->is_regular_file(ec)) continue;
    std::string ext = ext_lower(it->path().string());
    if (ext == "zip") found.push_back(it->path().string());
  }
  std::sort(found.begin(), found.end());
  for (auto& p : found)
    if (zip_has_track_layers(p)) return p;
  return "";
}

bool load_nwr_zip(const std::string& zip_path, NwrModel& out, std::string& error) {
  out = NwrModel();
  out.source_zip = zip_path;
  Zip zip;
  if (!zip.open(zip_path)) {
    error = "cannot open zip: " + zip_path;
    return false;
  }
  // Find links and nodes layers by name, else by shape type.
  std::vector<ZipEntry> link_shp, node_shp;
  for (auto& e : zip.entries) {
    if (e.ext != "shp") continue;
    std::string stem = stem_lower(e.name);
    Layer l = layer_of_stem(stem);
    if (l == Layer::Links) link_shp.push_back(e);
    if (l == Layer::Nodes) node_shp.push_back(e);
  }
  if (link_shp.empty() || node_shp.empty()) {
    // Fall back to the shape type in the 100-byte header.
    for (auto& e : zip.entries) {
      if (e.ext != "shp") continue;
      std::vector<std::uint8_t> head;
      mz_zip_archive_file_stat st;
      if (!mz_zip_reader_file_stat(&zip.zip, static_cast<mz_uint>(e.index), &st)) continue;
      std::size_t n = std::min<std::size_t>(static_cast<std::size_t>(st.m_uncomp_size), 100);
      if (n < 100) continue;
      std::vector<std::uint8_t> buf(n);
      if (!mz_zip_reader_extract_to_mem(&zip.zip, static_cast<mz_uint>(e.index), buf.data(), n, 0))
        continue;
      std::int32_t shape = rd_i32_le(buf.data() + 32);
      bool named_link = layer_of_stem(stem_lower(e.name)) == Layer::Links;
      if (shape == 3 || shape == 13 || shape == 23) {
        if (std::find_if(link_shp.begin(), link_shp.end(),
                         [&](auto& x) { return x.index == e.index; }) == link_shp.end())
          link_shp.push_back(e);
      } else if (shape == 1 || shape == 11 || shape == 21) {
        if (std::find_if(node_shp.begin(), node_shp.end(),
                         [&](auto& x) { return x.index == e.index; }) == node_shp.end())
          node_shp.push_back(e);
      }
      (void)named_link;
    }
  }
  if (link_shp.empty() || node_shp.empty()) {
    error = "zip has no Track Model layers (need Railway Links and Railway Nodes)";
    return false;
  }
  auto& lz = link_shp.front();
  auto& nz = node_shp.front();

  auto read_prj = [&](const ZipEntry& e) -> std::string {
    int prj = zip.find_companion(e.base, "prj");
    std::vector<std::uint8_t> d;
    if (prj >= 0 && zip.read(prj, d)) return std::string(d.begin(), d.end());
    return "";
  };
  std::string prj = read_prj(lz);
  if (prj.empty()) prj = read_prj(nz);
  CoordTransform tf;
  std::string tf_err;
  if (!tf.init(prj, tf_err)) {
    error = tf_err;
    return false;
  }

  // Links
  std::vector<std::uint8_t> shp, dbf;
  if (!zip.read(lz.index, shp)) {
    error = "cannot read links shapefile";
    return false;
  }
  Dbf link_dbf;
  int dbf_index = zip.find_companion(lz.base, "dbf");
  bool have_dbf = dbf_index >= 0 && zip.read(dbf_index, dbf) && link_dbf.parse(dbf);

  std::vector<ShpRecord> link_recs;
  int scanned = 0;
  read_shp_points(shp, 3, tf, link_recs, scanned);
  out.links_scanned = scanned;
  for (std::size_t i = 0; i < link_recs.size(); ++i) {
    auto& r = link_recs[i];
    if (r.points.size() < 2) {
      ++out.links_invalid;
      continue;
    }
    bool valid = true;
    for (auto& p : r.points)
      if (!std::isfinite(p.lat) || !std::isfinite(p.lon) || std::fabs(p.lat) > 90 ||
          std::fabs(p.lon) > 180 || (p.lat == 0 && p.lon == 0))
        valid = false;
    if (!valid) {
      ++out.links_invalid;
      continue;
    }
    NwrModel::Link link;
    link.id = static_cast<long long>(i) + 1;
    link.points = r.points;
    if (have_dbf) {
      auto rec = link_dbf.record(dbf, i);
      link.name = pick(rec, {"name", "link_name", "linkname"});
      link.elr = pick(rec, {"elr", "elr_code"});
      link.track_id = pick(rec, {"track_id", "trackid", "track"});
    }
    out.links.push_back(std::move(link));
  }

  // Nodes
  if (!zip.read(nz.index, shp)) {
    error = "cannot read nodes shapefile";
    return false;
  }
  Dbf node_dbf;
  int ndbf = zip.find_companion(nz.base, "dbf");
  bool have_ndbf = ndbf >= 0 && zip.read(ndbf, dbf) && node_dbf.parse(dbf);
  std::vector<ShpRecord> node_recs;
  int nscanned = 0;
  read_shp_points(shp, 1, tf, node_recs, nscanned);
  for (std::size_t i = 0; i < node_recs.size(); ++i) {
    if (node_recs[i].points.empty()) continue;
    LatLon p = node_recs[i].points[0];
    if (!std::isfinite(p.lat) || !std::isfinite(p.lon) || (p.lat == 0 && p.lon == 0)) continue;
    NwrNode n;
    n.id = static_cast<long long>(i) + 1;
    n.pos = p;
    if (have_ndbf) {
      auto rec = node_dbf.record(dbf, i);
      std::string links = pick(rec, {"num_links", "nolinks", "no_of_link", "links", "link_count",
                                     "number_of_links", "degree"});
      if (!links.empty()) {
        try {
          n.degree = static_cast<int>(std::stod(links));
        } catch (...) {
        }
      }
    }
    out.nodes.push_back(n);
  }
  // Degree from geometry: count link endpoints at each node position.
  if (out.nodes.size() > 0 && out.links.size() > 0) {
    const double eps = 1e-7;
    auto key = [eps](LatLon p) {
      return std::make_pair(static_cast<long long>(std::llround(p.lat / eps)),
                            static_cast<long long>(std::llround(p.lon / eps)));
    };
    std::map<std::pair<long long, long long>, int> ends;
    for (auto& l : out.links) {
      if (l.points.size() < 2) continue;
      ends[key(l.points.front())]++;
      ends[key(l.points.back())]++;
    }
    for (auto& n : out.nodes) {
      auto it = ends.find(key(n.pos));
      if (it != ends.end()) n.degree = std::max(n.degree, it->second);
      if (n.degree >= 4)
        n.kind = "diamond";
      else if (n.degree == 3)
        n.kind = "switch";
      else
        n.kind = "plain";
    }
  }
  error.clear();
  return true;
}

bool load_nwr_dir(const std::string& dir, NwrModel& out, std::string& error) {
  std::string zip = find_nwr_zip(dir);
  if (zip.empty()) {
    error = "no Track Model zip in " + dir;
    return false;
  }
  return load_nwr_zip(zip, out, error);
}

}  // namespace ow
