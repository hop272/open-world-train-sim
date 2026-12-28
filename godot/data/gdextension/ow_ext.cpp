// Hand-written GDExtension wrapper for the C++ data and lineside core.
// Exposes one Godot class, OWData, with String-returning methods. All heavy
// lifting stays in the C++ API (ow/data.hpp, ow/lineside.hpp).

#include "gdextension_interface.h"

#include <nlohmann/json.hpp>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "ow/data.hpp"
#include "ow/lineside.hpp"

using namespace ow;

namespace {

// --- GDExtension interface ------------------------------------------------
struct Api {
  GDExtensionInterfaceGetProcAddress get_proc = nullptr;
  GDExtensionInterfaceStringNewWithUtf8Chars string_new = nullptr;
  GDExtensionInterfaceStringNameNewWithUtf8Chars sname_new = nullptr;
  GDExtensionInterfaceClassdbRegisterExtensionClass4 register_class = nullptr;
  GDExtensionInterfaceClassdbRegisterExtensionClassMethod register_method = nullptr;
  GDExtensionInterfaceClassdbConstructObject2 construct_object = nullptr;
  GDExtensionInterfaceObjectSetInstance object_set_instance = nullptr;
  GDExtensionInterfaceGetVariantFromTypeConstructor get_from_type = nullptr;
  GDExtensionInterfaceVariantGetType variant_get_type = nullptr;
  GDExtensionInterfaceGetVariantGetInternalPtrFunc get_internal = nullptr;
  GDExtensionVariantFromTypeConstructorFunc string_to_variant = nullptr;
  GDExtensionVariantGetInternalPtrFunc as_double = nullptr;
  GDExtensionVariantGetInternalPtrFunc as_int = nullptr;
  GDExtensionVariantGetInternalPtrFunc as_bool = nullptr;
  GDExtensionClassLibraryPtr library = nullptr;
};

Api g;

template <typename T>
T proc(const char* name) {
  return reinterpret_cast<T>(g.get_proc(name));
}

// StringName built into caller-provided opaque storage (8 bytes).
struct SName {
  alignas(8) std::uint8_t storage[16] = {};
  explicit SName(const char* text) { g.sname_new(reinterpret_cast<GDExtensionUninitializedStringNamePtr>(storage), text); }
  GDExtensionStringNamePtr ptr() { return reinterpret_cast<GDExtensionStringNamePtr>(storage); }
};

SName* g_class_name = nullptr;
GDExtensionConstStringNamePtr g_class_name_ptr() { return g_class_name->ptr(); }
double variant_as_double(GDExtensionConstVariantPtr v) {
  GDExtensionVariantType t = g.variant_get_type(v);
  if (t == GDEXTENSION_VARIANT_TYPE_INT) {
    auto* p = static_cast<std::int64_t*>(g.as_int(const_cast<GDExtensionVariantPtr>(v)));
    return p ? static_cast<double>(*p) : 0.0;
  }
  if (t == GDEXTENSION_VARIANT_TYPE_BOOL) {
    auto* p = static_cast<bool*>(g.as_bool(const_cast<GDExtensionVariantPtr>(v)));
    return p && *p ? 1.0 : 0.0;
  }
  auto* p = static_cast<double*>(g.as_double(const_cast<GDExtensionVariantPtr>(v)));
  return p ? *p : 0.0;
}
std::int64_t variant_as_int(GDExtensionConstVariantPtr v) {
  GDExtensionVariantType t = g.variant_get_type(v);
  if (t == GDEXTENSION_VARIANT_TYPE_INT) {
    auto* p = static_cast<std::int64_t*>(g.as_int(const_cast<GDExtensionVariantPtr>(v)));
    return p ? *p : 0;
  }
  if (t == GDEXTENSION_VARIANT_TYPE_BOOL) {
    auto* p = static_cast<bool*>(g.as_bool(const_cast<GDExtensionVariantPtr>(v)));
    return p && *p ? 1 : 0;
  }
  auto* p = static_cast<double*>(g.as_double(const_cast<GDExtensionVariantPtr>(v)));
  return p ? static_cast<std::int64_t>(*p) : 0;
}

// --- shared helpers -------------------------------------------------------
std::string project_impl(double lat, double lon, double lat2, double lon2) {
  Projection proj({lat, lon});
  nlohmann::json j;
  j["ok"] = proj.ok();
  j["error"] = proj.error();
  LocalPoint a = proj.to_local({lat, lon});
  LocalPoint b = proj.to_local({lat2, lon2});
  j["a"] = {a.x, a.north};
  j["b"] = {b.x, b.north};
  return j.dump();
}

std::string corridor_impl(double lat, double lon, double half_m, bool allow_network) {
  CacheConfig cfg = default_cache_config();
  cfg.offline = !allow_network;
  CorridorStore store(cfg);
  Bbox bbox = Bbox::around({lat, lon}, half_m);
  CorridorData d = store.load(bbox);
  nlohmann::json j;
  if (!store.last_error().empty()) j["error"] = store.last_error();
  j["summary"] = d.summary();
  j["source"] = d.source;
  j["osm_timestamp"] = d.osm_timestamp;
  j["bbox"] = {d.bbox.south, d.bbox.west, d.bbox.north, d.bbox.east};
  j["rail_ways"] = d.rail_ways.size();
  j["roads"] = d.roads.size();
  j["platforms"] = d.platforms.size();
  j["stations"] = d.stations.size();
  nlohmann::json st = nlohmann::json::array();
  for (auto& s : d.stations) st.push_back({{"id", s.id}, {"name", s.name}, {"kind", s.kind}, {"lat", s.pos.lat}, {"lon", s.pos.lon}});
  j["station_list"] = st;
  return j.dump();
}

std::string height_impl(double lat, double lon) {
  CacheConfig cfg = default_cache_config();
  DemCache dem(cfg);
  double h = 0;
  std::string err;
  if (!dem.height({lat, lon}, &h, &err)) {
    nlohmann::json j;
    j["error"] = err;
    return j.dump();
  }
  nlohmann::json j;
  j["height"] = h;
  return j.dump();
}

// Height sampler with a tiny cache so repeated DEM taps are cheap.
struct Heights {
  DemCache dem;
  std::map<std::pair<long long, long long>, double> cache;
  bool failed = false;
  explicit Heights(const CacheConfig& cfg) : dem(cfg) {}
  double operator()(LatLon p) {
    long long k1 = static_cast<long long>(std::llround(p.lat * 1e6));
    long long k2 = static_cast<long long>(std::llround(p.lon * 1e6));
    auto key = std::make_pair(k1, k2);
    auto it = cache.find(key);
    if (it != cache.end()) return it->second;
    double h = 0;
    std::string err;
    if (!dem.height(p, &h, &err)) {
      failed = true;
      h = 0;
    }
    cache[key] = h;
    return h;
  }
};

bool is_active_rail(const RailWay& w) {
  return w.railway == "rail" || w.railway == "light_rail" || w.railway == "narrow_gauge";
}

double dist_point_seg(double px, double py, double ax, double ay, double bx, double by) {
  double dx = bx - ax, dy = by - ay;
  double l2 = dx * dx + dy * dy;
  double t = l2 > 1e-12 ? std::clamp(((px - ax) * dx + (py - ay) * dy) / l2, 0.0, 1.0) : 0.0;
  double qx = ax + dx * t, qy = ay + dy * t;
  return std::sqrt((px - qx) * (px - qx) + (py - qy) * (py - qy));
}

// Pick and chain the driven rail way: the given id, or the active rail way
// nearest to the start point.
std::vector<LatLon> driven_rail_points(const CorridorData& data, const Projection& proj,
                                       LatLon start, long long rail_id, std::string* out_name) {
  const RailWay* chosen = nullptr;
  if (rail_id != 0) {
    chosen = data.rail_way(rail_id);
  } else {
    LocalPoint c = proj.to_local(start);
    double best = 1e30;
    for (auto& w : data.rail_ways) {
      if (w.points.size() < 2 || !is_active_rail(w)) continue;
      for (std::size_t i = 0; i + 1 < w.points.size(); ++i) {
        LocalPoint a = proj.to_local(w.points[i]), b = proj.to_local(w.points[i + 1]);
        double d = dist_point_seg(c.x, c.north, a.x, a.north, b.x, b.north);
        if (d < best) {
          best = d;
          chosen = &w;
        }
      }
    }
  }
  if (!chosen) return {};
  if (out_name) *out_name = chosen->name;
  std::vector<LatLon> pts = chosen->points;
  // Chain connected rail ways that continue from the ends (max 12 links).
  std::vector<long long> used{chosen->id};
  for (int end = 0; end < 2; ++end) {
    for (int hop = 0; hop < 6; ++hop) {
      LatLon tip = end == 1 ? pts.back() : pts.front();
      LatLon prev = end == 1 ? pts[pts.size() - 2] : pts[1];
      LocalPoint lt = proj.to_local(tip), lp = proj.to_local(prev);
      double inx = lt.x - lp.x, inn = lt.north - lp.north;
      double in_len = std::sqrt(inx * inx + inn * inn);
      if (in_len < 1e-6) break;
      inx /= in_len;
      inn /= in_len;
      const RailWay* best = nullptr;
      bool best_flip = false;
      double best_align = 0.5;
      for (auto& w : data.rail_ways) {
        if (w.points.size() < 2 || !is_active_rail(w)) continue;
        if (std::find(used.begin(), used.end(), w.id) != used.end()) continue;
        for (int which = 0; which < 2; ++which) {
          LocalPoint ep = proj.to_local(which == 0 ? w.points.front() : w.points.back());
          double dd = std::sqrt((ep.x - lt.x) * (ep.x - lt.x) + (ep.north - lt.north) * (ep.north - lt.north));
          if (dd > 1.5) continue;
          LocalPoint nxt = proj.to_local(which == 0 ? w.points[1] : w.points[w.points.size() - 2]);
          double ox = nxt.x - ep.x, on = nxt.north - ep.north;
          double ol = std::sqrt(ox * ox + on * on);
          if (ol < 1e-6) continue;
          double al = (inx * ox + inn * on) / ol;
          if (al > best_align) {
            best_align = al;
            best = &w;
            best_flip = which == 1;
          }
        }
      }
      if (!best) break;
      used.push_back(best->id);
      std::vector<LatLon> add = best->points;
      if (best_flip) std::reverse(add.begin(), add.end());
      if (end == 1) {
        for (std::size_t i = 1; i < add.size(); ++i) pts.push_back(add[i]);
      } else {
        std::vector<LatLon> np;
        for (std::size_t i = add.size() - 1; i-- > 0;) np.push_back(add[i]);
        np.insert(np.end(), pts.begin(), pts.end());
        pts = std::move(np);
      }
    }
  }
  return pts;
}

std::string build_lineside_impl(double lat, double lon, double half_m, std::int64_t rail_id,
                                bool allow_network) {
  CacheConfig cfg = default_cache_config();
  cfg.offline = !allow_network;
  LatLon origin{lat, lon};
  Projection proj(origin);
  nlohmann::json out;
  if (!proj.ok()) {
    out["error"] = "projection: " + proj.error();
    return out.dump();
  }
  CorridorStore store(cfg);
  Bbox bbox = Bbox::around(origin, half_m);
  CorridorData data = store.load(bbox);
  if (!store.last_error().empty()) out["load_error"] = store.last_error();
  out["corridor_summary"] = data.summary();

  std::string rail_name;
  std::vector<LatLon> driven_pts =
      driven_rail_points(data, proj, origin, static_cast<long long>(rail_id), &rail_name);
  if (driven_pts.size() < 2) {
    out["error"] = "no driven rail way found near the start point";
    out["diagnostics"] = nlohmann::json::array();
    return out.dump();
  }
  Heights heights(cfg);
  HeightFn ground = [&](LatLon p) { return heights(p); };
  HeightFn rail_top = [&](LatLon p) { return heights(p) + 0.25; };
  // Warm the DEM around the corridor before the geometry calls.
  heights.dem.warm_bbox(bbox);

  DrivenLine line(driven_pts, proj, rail_top);
  LinesideOptions opt;
  LinesideScene scene = build_lineside(data, proj, line, rail_top, ground, opt);
  if (heights.failed) scene.diagnostics.push_back("WARNING: some DEM heights missing (used 0 m)");

  nlohmann::json j = nlohmann::json::parse(scene.to_json());
  j["error"] = "";
  j["origin"] = {{"lat", origin.lat}, {"lon", origin.lon}};
  j["driven_rail_name"] = rail_name;
  j["driven_rail_id"] = static_cast<long long>(rail_id);
  j["has_nwr"] = false;

  // Context for the proof project: driven line, rail ways, roads in world
  // coordinates, plus a coarse ground height grid.
  nlohmann::json dl = nlohmann::json::array();
  for (auto& p : line.points()) dl.push_back({p.x, -p.north});
  nlohmann::json dly = nlohmann::json::array();
  for (double s = 0; s <= line.length() + 1e-6; s += std::max(2.0, line.length() / 120.0))
    dly.push_back(line.rail_top_at_s(std::min(s, line.length())));
  j["context"] = {{"driven_line", dl}, {"driven_rail_top", dly}, {"driven_length_m", line.length()}};

  nlohmann::json rails = nlohmann::json::array();
  for (auto& w : data.rail_ways) {
    if (w.points.size() < 2) continue;
    nlohmann::json pts = nlohmann::json::array();
    for (auto& p : w.points) {
      LocalPoint lp = proj.to_local(p);
      pts.push_back({lp.x, -lp.north});
    }
    rails.push_back({{"id", w.id}, {"railway", w.railway}, {"name", w.name},
                     {"usage", w.usage}, {"service", w.service}, {"bridge", w.bridge},
                     {"tunnel", w.tunnel}, {"points", pts}});
  }
  j["context"]["rail_ways"] = rails;

  nlohmann::json roads = nlohmann::json::array();
  for (auto& r : data.roads) {
    if (r.points.size() < 2) continue;
    nlohmann::json pts = nlohmann::json::array();
    for (auto& p : r.points) {
      LocalPoint lp = proj.to_local(p);
      pts.push_back({lp.x, -lp.north});
    }
    roads.push_back({{"id", r.id}, {"highway", r.highway}, {"name", r.name},
                     {"is_drivable", r.is_drivable}, {"is_footway", r.is_footway},
                     {"bridge", r.bridge}, {"tunnel", r.tunnel}, {"points", pts}});
  }
  j["context"]["roads"] = roads;

  // Ground grid (world x, z; height from DEM).
  const int gn = 36;
  double hx = half_m * 1.15;
  nlohmann::json gh = nlohmann::json::array();
  double lat_span = half_m / 110574.0 * 1.15;
  double lon_span = half_m / (111320.0 * std::max(0.05, std::cos(origin.lat * M_PI / 180.0))) * 1.15;
  for (int iz = 0; iz < gn; ++iz) {
    for (int ix = 0; ix < gn; ++ix) {
      double fx = -1.0 + 2.0 * ix / (gn - 1);
      double fz = -1.0 + 2.0 * iz / (gn - 1);
      LatLon p{origin.lat - fz * lat_span, origin.lon + fx * lon_span};
      LocalPoint lp = proj.to_local(p);
      double h = ground(p);
      gh.push_back({lp.x, h, -lp.north});
    }
  }
  j["context"]["ground_grid"] = {{"n", gn}, {"points", gh}};
  j["context"]["half_m"] = half_m;
  out = j;
  return out.dump();
}

std::string nwr_summary_impl(std::int64_t reload) {
  (void)reload;
  CacheConfig cfg = default_cache_config();
  NwrModel m;
  std::string err;
  nlohmann::json j;
  if (!load_nwr_dir(cfg.nwr_dir, m, err)) {
    j["ok"] = false;
    j["error"] = err;
    j["dir"] = cfg.nwr_dir;
    return j.dump();
  }
  j["ok"] = true;
  j["summary"] = m.summary();
  j["links"] = m.links.size();
  j["nodes"] = m.nodes.size();
  j["zip"] = m.source_zip;
  return j.dump();
}

// --- OWData methods -------------------------------------------------------
enum MethodId {
  M_VERSION = 1,
  M_PROJECT,
  M_CORRIDOR,
  M_HEIGHT,
  M_BUILD_LINESIDE,
  M_NWR_SUMMARY,
};

struct ArgSpec {
  GDExtensionVariantType type;
  const char* name;
};

std::string invoke(int method, const double* dargs, const std::int64_t* iargs) {
  switch (method) {
    case M_VERSION:
      return "0.6.0-cpp";
    case M_PROJECT:
      return project_impl(dargs[0], dargs[1], dargs[2], dargs[3]);
    case M_CORRIDOR:
      return corridor_impl(dargs[0], dargs[1], dargs[2], iargs[0] != 0);
    case M_HEIGHT:
      return height_impl(dargs[0], dargs[1]);
    case M_BUILD_LINESIDE:
      return build_lineside_impl(dargs[0], dargs[1], dargs[2], iargs[0], iargs[1] != 0);
    case M_NWR_SUMMARY:
      return nwr_summary_impl(iargs[0]);
  }
  return "{}";
}

std::string return_string;
const std::string& invoke_variant(int method, const GDExtensionConstVariantPtr* p_args) {
  double dargs[8] = {};
  std::int64_t iargs[4] = {};
  // Method arg kinds in order: use a small table per method.
  auto read_f = [&](int k) { dargs[k] = variant_as_double(p_args[k]); };
  auto read_i = [&](int k, int slot) { iargs[slot] = variant_as_int(p_args[k]); };
  switch (method) {
    case M_PROJECT: read_f(0); read_f(1); read_f(2); read_f(3); break;
    case M_CORRIDOR: read_f(0); read_f(1); read_f(2); read_i(3, 0); break;
    case M_HEIGHT: read_f(0); read_f(1); break;
    case M_BUILD_LINESIDE: read_f(0); read_f(1); read_f(2); read_i(3, 0); read_i(4, 1); break;
    case M_NWR_SUMMARY: read_i(0, 0); break;
    default: break;
  }
  return_string = invoke(method, dargs, iargs);
  return return_string;
}

std::uint8_t scratch_string[64];

void set_return_string(GDExtensionUninitializedStringPtr dest, const std::string& s) {
  std::memset(dest, 0, sizeof(void*));
  g.string_new(dest, s.c_str());
}

void call_func(void* userdata, GDExtensionClassInstancePtr, const GDExtensionConstVariantPtr* p_args,
               GDExtensionInt p_arg_count, GDExtensionVariantPtr r_return,
               GDExtensionCallError* r_error) {
  int method = static_cast<int>(reinterpret_cast<std::intptr_t>(userdata));
  (void)p_arg_count;
  if (r_error) {
    r_error->error = GDEXTENSION_CALL_OK;
    r_error->argument = 0;
    r_error->expected = 0;
  }
  const std::string& s = invoke_variant(method, p_args);
  std::memset(scratch_string, 0, 16);
  set_return_string(reinterpret_cast<GDExtensionUninitializedStringPtr>(scratch_string), s);
  g.string_to_variant(r_return, scratch_string);
}

void ptrcall_func(void* userdata, GDExtensionClassInstancePtr, const GDExtensionConstTypePtr* p_args,
                  GDExtensionTypePtr r_ret) {
  int method = static_cast<int>(reinterpret_cast<std::intptr_t>(userdata));
  double dargs[8] = {};
  std::int64_t iargs[4] = {};
  auto df = [&](int k) { dargs[k] = p_args[k] ? *static_cast<const double*>(p_args[k]) : 0.0; };
  auto di = [&](int k, int slot) {
    iargs[slot] = p_args[k] ? *static_cast<const std::int64_t*>(p_args[k]) : 0;
  };
  switch (method) {
    case M_PROJECT: df(0); df(1); df(2); df(3); break;
    case M_CORRIDOR: df(0); df(1); df(2); di(3, 0); break;
    case M_HEIGHT: df(0); df(1); break;
    case M_BUILD_LINESIDE: df(0); df(1); df(2); di(3, 0); di(4, 1); break;
    case M_NWR_SUMMARY: di(0, 0); break;
    default: break;
  }
  std::string s = invoke(method, dargs, iargs);
  set_return_string(reinterpret_cast<GDExtensionUninitializedStringPtr>(r_ret), s);
}

GDExtensionObjectPtr create_instance(void*, GDExtensionBool) {
  SName parent("RefCounted");
  GDExtensionObjectPtr obj = g.construct_object(parent.ptr());
  auto* self = new int(1);
  g.object_set_instance(obj, g_class_name_ptr(), self);
  return obj;
}

void free_instance(void*, GDExtensionClassInstancePtr p_instance) {
  delete static_cast<int*>(p_instance);
}

void register_method(const char* name, int id, std::initializer_list<ArgSpec> args) {
  SName sname(name);
  SName ret_name("return");
  SName ret_class("");
  std::uint8_t ret_hint[16] = {};
  std::memset(ret_hint, 0, sizeof(ret_hint));
  g.string_new(reinterpret_cast<GDExtensionUninitializedStringPtr>(ret_hint), "");
  GDExtensionPropertyInfo ret_info{};
  ret_info.type = GDEXTENSION_VARIANT_TYPE_STRING;
  ret_info.name = ret_name.ptr();
  ret_info.class_name = ret_class.ptr();
  ret_info.hint = 0;
  ret_info.hint_string = reinterpret_cast<GDExtensionStringPtr>(ret_hint);
  ret_info.usage = 6;

  std::vector<SName*> arg_names;
  std::vector<SName*> arg_classes;
  std::vector<std::uint8_t*> arg_hints;
  std::vector<GDExtensionPropertyInfo> arg_infos;
  std::vector<GDExtensionClassMethodArgumentMetadata> metas;
  for (auto& a : args) {
    arg_names.push_back(new SName(a.name));
    arg_classes.push_back(new SName(""));
    auto* h = new std::uint8_t[16]();
    g.string_new(reinterpret_cast<GDExtensionUninitializedStringPtr>(h), "");
    arg_hints.push_back(h);
    GDExtensionPropertyInfo pi{};
    pi.type = a.type;
    pi.name = arg_names.back()->ptr();
    pi.class_name = arg_classes.back()->ptr();
    pi.hint = 0;
    pi.hint_string = reinterpret_cast<GDExtensionStringPtr>(h);
    pi.usage = 6;
    arg_infos.push_back(pi);
    metas.push_back(a.type == GDEXTENSION_VARIANT_TYPE_INT
                        ? GDEXTENSION_METHOD_ARGUMENT_METADATA_INT_IS_INT64
                        : GDEXTENSION_METHOD_ARGUMENT_METADATA_REAL_IS_DOUBLE);
  }
  GDExtensionClassMethodInfo mi{};
  mi.name = sname.ptr();
  mi.method_userdata = reinterpret_cast<void*>(static_cast<std::intptr_t>(id));
  mi.call_func = call_func;
  mi.ptrcall_func = ptrcall_func;
  mi.method_flags = GDEXTENSION_METHOD_FLAG_NORMAL;
  mi.has_return_value = 1;
  mi.return_value_info = &ret_info;
  mi.return_value_metadata = GDEXTENSION_METHOD_ARGUMENT_METADATA_NONE;
  mi.argument_count = static_cast<std::uint32_t>(arg_infos.size());
  mi.arguments_info = arg_infos.empty() ? nullptr : arg_infos.data();
  mi.arguments_metadata = metas.empty() ? nullptr : metas.data();
  g.register_method(g.library, g_class_name_ptr(), &mi);
}

void initialize(void*, GDExtensionInitializationLevel level) {
  if (level != GDEXTENSION_INITIALIZATION_SCENE) return;
  SName cname("OWData");
  SName pname("RefCounted");
  static SName class_keep("OWData");
  (void)cname;
  GDExtensionClassCreationInfo4 info{};
  info.is_virtual = 0;
  info.is_abstract = 0;
  info.is_exposed = 1;
  info.is_runtime = 0;
  info.create_instance_func = create_instance;
  info.free_instance_func = free_instance;
  g.register_class(g.library, class_keep.ptr(), pname.ptr(), &info);

  const auto D = GDEXTENSION_VARIANT_TYPE_FLOAT;
  const auto I = GDEXTENSION_VARIANT_TYPE_INT;
  register_method("version", M_VERSION, {});
  register_method("project", M_PROJECT, {{D, "lat"}, {D, "lon"}, {D, "lat2"}, {D, "lon2"}});
  register_method("corridor_summary", M_CORRIDOR,
                  {{D, "lat"}, {D, "lon"}, {D, "half_m"}, {I, "allow_network"}});
  register_method("height", M_HEIGHT, {{D, "lat"}, {D, "lon"}});
  register_method("build_lineside", M_BUILD_LINESIDE,
                  {{D, "lat"}, {D, "lon"}, {D, "half_m"}, {I, "rail_id"}, {I, "allow_network"}});
  register_method("nwr_summary", M_NWR_SUMMARY, {{I, "reload"}});
}

void deinitialize(void*, GDExtensionInitializationLevel) {}

}  // namespace

extern "C" {

__attribute__((visibility("default"))) GDExtensionBool ow_library_init(
    GDExtensionInterfaceGetProcAddress p_get_proc_address, GDExtensionClassLibraryPtr p_library,
    GDExtensionInitialization* r_initialization) {
  g.get_proc = p_get_proc_address;
  g.library = p_library;
  g.string_new = proc<GDExtensionInterfaceStringNewWithUtf8Chars>("string_new_with_utf8_chars");
  g.sname_new =
      proc<GDExtensionInterfaceStringNameNewWithUtf8Chars>("string_name_new_with_utf8_chars");
  g.register_class =
      proc<GDExtensionInterfaceClassdbRegisterExtensionClass4>("classdb_register_extension_class4");
  g.register_method = proc<GDExtensionInterfaceClassdbRegisterExtensionClassMethod>(
      "classdb_register_extension_class_method");
  g.construct_object =
      proc<GDExtensionInterfaceClassdbConstructObject2>("classdb_construct_object2");
  g.object_set_instance = proc<GDExtensionInterfaceObjectSetInstance>("object_set_instance");
  g.get_from_type = proc<GDExtensionInterfaceGetVariantFromTypeConstructor>(
      "get_variant_from_type_constructor");
  g.variant_get_type = proc<GDExtensionInterfaceVariantGetType>("variant_get_type");
  g.get_internal =
      proc<GDExtensionInterfaceGetVariantGetInternalPtrFunc>("variant_get_ptr_internal_getter");
  if (!g.get_from_type || !g.variant_get_type || !g.get_internal) {
    // variant_get_ptr_internal_getter is 4.4+; older builds fall back to 0.
  }
  if (g.get_internal) {
    g.as_double = g.get_internal(GDEXTENSION_VARIANT_TYPE_FLOAT);
    g.as_int = g.get_internal(GDEXTENSION_VARIANT_TYPE_INT);
    g.as_bool = g.get_internal(GDEXTENSION_VARIANT_TYPE_BOOL);
  }
  if (g.get_from_type) g.string_to_variant = g.get_from_type(GDEXTENSION_VARIANT_TYPE_STRING);
  g_class_name = new SName("OWData");
  r_initialization->initialize = initialize;
  r_initialization->deinitialize = deinitialize;
  r_initialization->userdata = nullptr;
  r_initialization->minimum_initialization_level = GDEXTENSION_INITIALIZATION_SCENE;
  return g.string_new && g.register_class && g.register_method && g.construct_object;
}

}  // extern "C"
