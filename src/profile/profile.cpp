#include <profile/profile.hpp>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <format>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace snes2dhd::profile {
namespace {

constexpr std::size_t MaxJsonDepth = 64;
constexpr std::uint32_t MaxWramAddr = 0x20000;

auto is_hex_digit(char c) -> bool {
  return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

auto hex_value(char c) -> std::uint32_t {
  if(c >= '0' && c <= '9') return static_cast<std::uint32_t>(c - '0');
  if(c >= 'a' && c <= 'f') return static_cast<std::uint32_t>(c - 'a' + 10);
  return static_cast<std::uint32_t>(c - 'A' + 10);
}

auto ascii_lower(char c) -> char {
  if(c >= 'A' && c <= 'Z') return static_cast<char>(c - 'A' + 'a');
  return c;
}

auto to_lower_ascii(std::string_view s) -> std::string {
  std::string out;
  out.reserve(s.size());
  for(char c : s) out.push_back(ascii_lower(c));
  return out;
}

auto is_valid_sha256_hex(std::string_view s) -> bool {
  if(s.size() != 64) return false;
  for(char c : s) {
    if(!is_hex_digit(c)) return false;
  }
  return true;
}

auto is_valid_lower_sha256_hex(std::string_view s) -> bool {
  if(s.size() != 64) return false;
  for(char c : s) {
    if(!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
  }
  return true;
}

auto is_json_ws(char c) -> bool {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

auto has_non_whitespace(std::string_view s) -> bool {
  for(char c : s) {
    if(!is_json_ws(c)) return true;
  }
  return false;
}

auto append_utf8(std::string& out, std::uint32_t cp) -> void {
  if(cp <= 0x7f) {
    out.push_back(static_cast<char>(cp));
  } else if(cp <= 0x7ff) {
    out.push_back(static_cast<char>(0xc0 | (cp >> 6)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3f)));
  } else if(cp <= 0xffff) {
    out.push_back(static_cast<char>(0xe0 | (cp >> 12)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3f)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3f)));
  } else {
    out.push_back(static_cast<char>(0xf0 | (cp >> 18)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3f)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3f)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3f)));
  }
}

struct JsonValue;
using JsonArray = std::vector<JsonValue>;
using JsonObject = std::vector<std::pair<std::string, JsonValue>>;

struct JsonNumber {
  double value = 0.0;
  std::int64_t int_value = 0;
  bool is_integer = false;
};

struct JsonValue {
  std::variant<std::nullptr_t, bool, JsonNumber, std::string, JsonArray, JsonObject> data;
};

class JsonParser {
public:
  explicit JsonParser(std::string_view src) : src_(src) {}

  auto parse(JsonValue& root, std::string& error) -> bool {
    if(!parse_value(root, 0)) {
      error = std::move(error_);
      return false;
    }
    skip_ws();
    if(pos_ != src_.size()) {
      error = "unexpected trailing data after JSON root";
      return false;
    }
    return true;
  }

private:
  std::string_view src_;
  std::size_t pos_ = 0;
  std::string error_;

  auto fail(std::string msg) -> bool {
    if(error_.empty()) error_ = std::move(msg);
    return false;
  }

  auto skip_ws() -> void {
    while(pos_ < src_.size() && is_json_ws(src_[pos_])) pos_++;
  }

  auto parse_value(JsonValue& out, std::size_t depth) -> bool {
    // Cap nesting depth so adversarial inputs cannot exhaust the call stack.
    if(depth > MaxJsonDepth) return fail("JSON nesting depth exceeds limit");
    skip_ws();
    if(pos_ >= src_.size()) return fail("unexpected end of JSON input");

    const char c = src_[pos_];
    if(c == '{') return parse_object(out, depth + 1);
    if(c == '[') return parse_array(out, depth + 1);
    if(c == '"') {
      std::string s;
      if(!parse_string(s)) return false;
      out.data = std::move(s);
      return true;
    }
    if(c == 't') return parse_literal("true", JsonValue{true}, out);
    if(c == 'f') return parse_literal("false", JsonValue{false}, out);
    if(c == 'n') return parse_literal("null", JsonValue{nullptr}, out);
    if(c == '-' || (c >= '0' && c <= '9')) {
      JsonNumber num;
      if(!parse_number(num)) return false;
      out.data = num;
      return true;
    }
    return fail("unexpected token in JSON");
  }

  auto parse_literal(std::string_view lit, JsonValue val, JsonValue& out) -> bool {
    if(src_.substr(pos_, lit.size()) != lit) return fail("invalid JSON literal");
    pos_ += lit.size();
    out = std::move(val);
    return true;
  }

  auto parse_hex4(std::uint32_t& out) -> bool {
    if(pos_ + 4 > src_.size()) return fail("truncated unicode escape");
    std::uint32_t v = 0;
    for(int i = 0; i < 4; i++) {
      const char c = src_[pos_++];
      if(!is_hex_digit(c)) return fail("invalid hex digit in unicode escape");
      v = (v << 4) | hex_value(c);
    }
    out = v;
    return true;
  }

  auto parse_utf8_multibyte(unsigned char lead, std::string& out) -> bool {
    auto cont = [&](std::size_t idx, std::uint8_t min_b, std::uint8_t max_b) -> bool {
      if(idx >= src_.size()) return false;
      const auto b = static_cast<unsigned char>(src_[idx]);
      return b >= min_b && b <= max_b;
    };

    std::size_t len = 0;
    if(lead >= 0xc2 && lead <= 0xdf) {
      if(!cont(pos_, 0x80, 0xbf)) return fail("invalid UTF-8 sequence");
      len = 1;
    } else if(lead >= 0xe0 && lead <= 0xef) {
      const std::uint8_t lo = (lead == 0xe0) ? 0xa0 : 0x80;
      const std::uint8_t hi = (lead == 0xed) ? 0x9f : 0xbf;
      if(!cont(pos_, lo, hi) || !cont(pos_ + 1, 0x80, 0xbf)) return fail("invalid UTF-8 sequence");
      len = 2;
    } else if(lead >= 0xf0 && lead <= 0xf4) {
      const std::uint8_t lo = (lead == 0xf0) ? 0x90 : 0x80;
      const std::uint8_t hi = (lead == 0xf4) ? 0x8f : 0xbf;
      if(!cont(pos_, lo, hi) || !cont(pos_ + 1, 0x80, 0xbf) || !cont(pos_ + 2, 0x80, 0xbf)) {
        return fail("invalid UTF-8 sequence");
      }
      len = 3;
    } else {
      return fail("invalid UTF-8 lead byte");
    }

    out.push_back(static_cast<char>(lead));
    for(std::size_t i = 0; i < len; i++) out.push_back(src_[pos_++]);
    return true;
  }

  auto parse_string(std::string& out) -> bool {
    if(pos_ >= src_.size() || src_[pos_] != '"') return fail("expected '\"'");
    pos_++;
    while(pos_ < src_.size()) {
      const auto c = static_cast<unsigned char>(src_[pos_++]);
      if(c == '"') return true;
      if(c < 0x20) return fail("unescaped control character in JSON string");
      if(c == '\\') {
        if(pos_ >= src_.size()) return fail("unterminated escape sequence");
        const char esc = src_[pos_++];
        switch(esc) {
          case '"': out.push_back('"'); break;
          case '\\': out.push_back('\\'); break;
          case '/': out.push_back('/'); break;
          case 'b': out.push_back('\b'); break;
          case 'f': out.push_back('\f'); break;
          case 'n': out.push_back('\n'); break;
          case 'r': out.push_back('\r'); break;
          case 't': out.push_back('\t'); break;
          case 'u': {
            std::uint32_t cp = 0;
            if(!parse_hex4(cp)) return false;
            if(cp >= 0xd800 && cp <= 0xdbff) {
              if(pos_ + 2 > src_.size() || src_[pos_] != '\\' || src_[pos_ + 1] != 'u') {
                return fail("unpaired UTF-16 high surrogate");
              }
              pos_ += 2;
              std::uint32_t lo = 0;
              if(!parse_hex4(lo)) return false;
              if(lo < 0xdc00 || lo > 0xdfff) return fail("invalid UTF-16 low surrogate");
              cp = 0x10000u + (((cp - 0xd800u) << 10) | (lo - 0xdc00u));
            } else if(cp >= 0xdc00 && cp <= 0xdfff) {
              return fail("unpaired UTF-16 low surrogate");
            }
            append_utf8(out, cp);
            break;
          }
          default: return fail("invalid escape sequence in JSON string");
        }
      } else if(c < 0x80) {
        out.push_back(static_cast<char>(c));
      } else {
        if(!parse_utf8_multibyte(c, out)) return false;
      }
    }
    return fail("unterminated JSON string");
  }

  auto parse_number(JsonNumber& out) -> bool {
    const std::size_t start = pos_;
    if(src_[pos_] == '-') pos_++;
    if(pos_ >= src_.size()) return fail("invalid JSON number");

    if(src_[pos_] == '0') {
      pos_++;
      if(pos_ < src_.size() && src_[pos_] >= '0' && src_[pos_] <= '9') {
        return fail("leading zero in JSON number");
      }
    } else if(src_[pos_] >= '1' && src_[pos_] <= '9') {
      while(pos_ < src_.size() && src_[pos_] >= '0' && src_[pos_] <= '9') pos_++;
    } else {
      return fail("invalid JSON number");
    }

    bool has_frac_or_exp = false;
    if(pos_ < src_.size() && src_[pos_] == '.') {
      has_frac_or_exp = true;
      pos_++;
      if(pos_ >= src_.size() || src_[pos_] < '0' || src_[pos_] > '9') {
        return fail("invalid fraction in JSON number");
      }
      while(pos_ < src_.size() && src_[pos_] >= '0' && src_[pos_] <= '9') pos_++;
    }
    if(pos_ < src_.size() && (src_[pos_] == 'e' || src_[pos_] == 'E')) {
      has_frac_or_exp = true;
      pos_++;
      if(pos_ < src_.size() && (src_[pos_] == '+' || src_[pos_] == '-')) pos_++;
      if(pos_ >= src_.size() || src_[pos_] < '0' || src_[pos_] > '9') {
        return fail("invalid exponent in JSON number");
      }
      while(pos_ < src_.size() && src_[pos_] >= '0' && src_[pos_] <= '9') pos_++;
    }

    const char* begin = src_.data() + start;
    const char* end = src_.data() + pos_;
    double dval = 0.0;
    const auto [dptr, dec] = std::from_chars(begin, end, dval);
    if(dec != std::errc{} || dptr != end || !std::isfinite(dval)) {
      return fail("JSON number out of finite double range");
    }

    out.value = dval;
    out.is_integer = false;
    out.int_value = 0;
    if(!has_frac_or_exp) {
      std::int64_t ival = 0;
      const auto [iptr, iec] = std::from_chars(begin, end, ival, 10);
      if(iec == std::errc{} && iptr == end) {
        out.is_integer = true;
        out.int_value = ival;
      }
    }
    return true;
  }

  auto parse_array(JsonValue& out, std::size_t depth) -> bool {
    pos_++;  // '['
    skip_ws();
    JsonArray arr;
    if(pos_ < src_.size() && src_[pos_] == ']') {
      pos_++;
      out.data = std::move(arr);
      return true;
    }
    while(true) {
      JsonValue elem;
      if(!parse_value(elem, depth)) return false;
      arr.push_back(std::move(elem));
      skip_ws();
      if(pos_ >= src_.size()) return fail("unterminated JSON array");
      if(src_[pos_] == ']') {
        pos_++;
        out.data = std::move(arr);
        return true;
      }
      if(src_[pos_] != ',') return fail("expected ',' or ']' in JSON array");
      pos_++;
    }
  }

  auto parse_object(JsonValue& out, std::size_t depth) -> bool {
    pos_++;  // '{'
    skip_ws();
    JsonObject obj;
    if(pos_ < src_.size() && src_[pos_] == '}') {
      pos_++;
      out.data = std::move(obj);
      return true;
    }
    while(true) {
      skip_ws();
      if(pos_ >= src_.size() || src_[pos_] != '"') return fail("expected object key string");
      std::string key;
      if(!parse_string(key)) return false;
      for(const auto& [existing, _] : obj) {
        if(existing == key) return fail("duplicate JSON key '" + key + "'");
      }
      skip_ws();
      if(pos_ >= src_.size() || src_[pos_] != ':') return fail("expected ':' after object key");
      pos_++;
      JsonValue val;
      if(!parse_value(val, depth)) return false;
      obj.emplace_back(std::move(key), std::move(val));
      skip_ws();
      if(pos_ >= src_.size()) return fail("unterminated JSON object");
      if(src_[pos_] == '}') {
        pos_++;
        out.data = std::move(obj);
        return true;
      }
      if(src_[pos_] != ',') return fail("expected ',' or '}' in JSON object");
      pos_++;
    }
  }
};

auto read_int_range(const JsonValue& v, const std::string& ctx, std::int64_t min_val,
                    std::int64_t max_val, std::int64_t& out, std::string& error) -> bool {
  const auto* num = std::get_if<JsonNumber>(&v.data);
  if(!num || !num->is_integer) {
    error = ctx + " must be an integer";
    return false;
  }
  if(num->int_value < min_val || num->int_value > max_val) {
    error = ctx + " out of allowed integer range";
    return false;
  }
  out = num->int_value;
  return true;
}

auto read_float(const JsonValue& v, const std::string& ctx, float min_val, float max_val,
                bool min_inclusive, float& out, std::string& error) -> bool {
  const auto* num = std::get_if<JsonNumber>(&v.data);
  if(!num) {
    error = ctx + " must be a number";
    return false;
  }
  const float f = static_cast<float>(num->value);
  if(!std::isfinite(f)) {
    error = ctx + " must be a finite float";
    return false;
  }
  const bool min_ok = min_inclusive ? (f >= min_val) : (f > min_val);
  if(!min_ok || f > max_val) {
    error = ctx + " out of allowed range";
    return false;
  }
  out = f;
  return true;
}

auto parse_render_mode(const JsonValue& v, const std::string& ctx,
                       std::vector<std::string>& warnings) -> RenderMode {
  const auto* s = std::get_if<std::string>(&v.data);
  if(!s) {
    warnings.push_back(ctx + ": invalid mode type; falling back to stock2d");
    return RenderMode::Stock2D;
  }
  const std::string lower = to_lower_ascii(*s);
  if(lower == "stock2d") return RenderMode::Stock2D;
  if(lower == "flat") return RenderMode::Flat;
  if(lower == "voxel") return RenderMode::Voxel;
  warnings.push_back(ctx + ": unknown render mode '" + *s + "'; falling back to stock2d");
  return RenderMode::Stock2D;
}

auto parse_camera(const JsonValue& v, const std::string& ctx, CameraPreset& out,
                  std::vector<std::string>& warnings, std::string& error) -> bool {
  const auto* obj = std::get_if<JsonObject>(&v.data);
  if(!obj) {
    error = ctx + " must be an object";
    return false;
  }
  constexpr float kMaxFloat = std::numeric_limits<float>::max();
  for(const auto& [key, val] : *obj) {
    if(key == "fov_deg") {
      if(!read_float(val, ctx + ".fov_deg", 5.0f, 120.0f, true, out.fov_deg, error)) return false;
    } else if(key == "pitch_deg") {
      if(!read_float(val, ctx + ".pitch_deg", -90.0f, 90.0f, true, out.pitch_deg, error)) return false;
    } else if(key == "distance") {
      if(!read_float(val, ctx + ".distance", 0.0f, kMaxFloat, false, out.distance, error)) return false;
    } else {
      warnings.push_back(ctx + ": unknown key '" + key + "' ignored");
    }
  }
  return true;
}

auto parse_light(const JsonValue& v, const std::string& ctx, LightPreset& out,
                 std::vector<std::string>& warnings, std::string& error) -> bool {
  const auto* obj = std::get_if<JsonObject>(&v.data);
  if(!obj) {
    error = ctx + " must be an object";
    return false;
  }
  constexpr float kMaxFloat = std::numeric_limits<float>::max();
  constexpr float kLowestFloat = std::numeric_limits<float>::lowest();
  for(const auto& [key, val] : *obj) {
    if(key == "ambient") {
      if(!read_float(val, ctx + ".ambient", 0.0f, 1.0f, true, out.ambient, error)) return false;
    } else if(key == "dir_x") {
      if(!read_float(val, ctx + ".dir_x", kLowestFloat, kMaxFloat, true, out.dir_x, error)) return false;
    } else if(key == "dir_y") {
      if(!read_float(val, ctx + ".dir_y", kLowestFloat, kMaxFloat, true, out.dir_y, error)) return false;
    } else if(key == "dir_z") {
      if(!read_float(val, ctx + ".dir_z", kLowestFloat, kMaxFloat, true, out.dir_z, error)) return false;
    } else if(key == "bloom") {
      if(!read_float(val, ctx + ".bloom", 0.0f, kMaxFloat, true, out.bloom, error)) return false;
    } else if(key == "dof") {
      if(!read_float(val, ctx + ".dof", 0.0f, kMaxFloat, true, out.dof, error)) return false;
    } else {
      warnings.push_back(ctx + ": unknown key '" + key + "' ignored");
    }
  }
  return true;
}

auto parse_layer(const JsonValue& v, const std::string& ctx, LayerRule& out,
                 std::vector<std::string>& warnings, std::string& error) -> bool {
  const auto* obj = std::get_if<JsonObject>(&v.data);
  if(!obj) {
    error = ctx + " must be an object";
    return false;
  }
  constexpr float kMaxFloat = std::numeric_limits<float>::max();
  constexpr float kLowestFloat = std::numeric_limits<float>::lowest();
  bool has_layer = false;
  for(const auto& [key, val] : *obj) {
    if(key == "layer") {
      std::int64_t idx = 0;
      if(!read_int_range(val, ctx + ".layer", 0, 3, idx, error)) return false;
      out.layer = static_cast<int>(idx);
      has_layer = true;
    } else if(key == "mode") {
      out.mode = parse_render_mode(val, ctx + ".mode", warnings);
    } else if(key == "depth") {
      if(!read_float(val, ctx + ".depth", kLowestFloat, kMaxFloat, true, out.depth, error)) return false;
    } else if(key == "tilt_deg") {
      if(!read_float(val, ctx + ".tilt_deg", -90.0f, 90.0f, true, out.tilt_deg, error)) return false;
    } else if(key == "overlay") {
      const auto* b = std::get_if<bool>(&val.data);
      if(!b) {
        error = ctx + ".overlay must be a boolean";
        return false;
      }
      out.overlay = *b;
    } else if(key == "shadow_receiver") {
      const auto* b = std::get_if<bool>(&val.data);
      if(!b) {
        error = ctx + ".shadow_receiver must be a boolean";
        return false;
      }
      out.shadow_receiver = *b;
    } else {
      warnings.push_back(ctx + ": unknown key '" + key + "' ignored");
    }
  }
  if(!has_layer) {
    error = ctx + " missing required 'layer'";
    return false;
  }
  return true;
}

auto parse_sprite(const JsonValue& v, const std::string& ctx, SpriteRule& out,
                  std::vector<std::string>& warnings, std::string& error) -> bool {
  const auto* obj = std::get_if<JsonObject>(&v.data);
  if(!obj) {
    error = ctx + " must be an object";
    return false;
  }
  constexpr float kMaxFloat = std::numeric_limits<float>::max();
  constexpr float kLowestFloat = std::numeric_limits<float>::lowest();
  bool has_tile_hash = false;
  for(const auto& [key, val] : *obj) {
    if(key == "tile_hash") {
      const auto* s = std::get_if<std::string>(&val.data);
      if(!s || !has_non_whitespace(*s)) {
        error = ctx + ".tile_hash must be a non-empty string";
        return false;
      }
      out.tile_hash = *s;
      has_tile_hash = true;
    } else if(key == "mode") {
      out.mode = parse_render_mode(val, ctx + ".mode", warnings);
    } else if(key == "depth_bias") {
      if(!read_float(val, ctx + ".depth_bias", kLowestFloat, kMaxFloat, true, out.depth_bias, error)) return false;
    } else if(key == "height_scale") {
      if(!read_float(val, ctx + ".height_scale", 0.0f, kMaxFloat, false, out.height_scale, error)) return false;
    } else if(key == "extrusion_depth") {
      if(!read_float(val, ctx + ".extrusion_depth", 0.0f, 10.0f, false, out.extrusion_depth, error)) return false;
    } else {
      warnings.push_back(ctx + ": unknown key '" + key + "' ignored");
    }
  }
  if(!has_tile_hash) {
    error = ctx + " missing required 'tile_hash'";
    return false;
  }
  return true;
}

auto parse_tile(const JsonValue& v, const std::string& ctx, TileRule& out,
                std::vector<std::string>& warnings, std::string& error) -> bool {
  const auto* obj = std::get_if<JsonObject>(&v.data);
  if(!obj) { error = ctx + " must be an object"; return false; }
  constexpr float kMaxFloat = std::numeric_limits<float>::max();
  constexpr float kLowestFloat = std::numeric_limits<float>::lowest();
  bool has_tile_hash = false, has_mode = false;
  for(const auto& [key, val] : *obj) {
    if(key == "tile_hash") {
      const auto* s = std::get_if<std::string>(&val.data);
      if(!s || !is_valid_lower_sha256_hex(*s)) {
        error = ctx + ".tile_hash must be 64 lowercase hex characters";
        return false;
      }
      out.tile_hash = *s;
      has_tile_hash = true;
    } else if(key == "mode") {
      const auto* s = std::get_if<std::string>(&val.data);
      if(!s) { error = ctx + ".mode must be a string"; return false; }
      if(*s == "stock2d") out.mode = RenderMode::Stock2D;
      else if(*s == "flat") out.mode = RenderMode::Flat;
      else if(*s == "voxel") out.mode = RenderMode::Voxel;
      else { error = ctx + ".mode must be 'stock2d', 'flat', or 'voxel'"; return false; }
      has_mode = true;
    } else if(key == "depth_bias") {
      if(!read_float(val, ctx + ".depth_bias", kLowestFloat, kMaxFloat, true, out.depth_bias, error)) return false;
    } else if(key == "extrusion_depth") {
      if(!read_float(val, ctx + ".extrusion_depth", 0.0f, 10.0f, false, out.extrusion_depth, error)) return false;
    } else {
      warnings.push_back(ctx + ": unknown key '" + key + "' ignored");
    }
  }
  if(!has_tile_hash) { error = ctx + " missing required 'tile_hash'"; return false; }
  if(!has_mode) { error = ctx + " missing required 'mode'"; return false; }
  return true;
}

struct ScenePreset {
  CameraPreset camera;
  LightPreset light;
  std::vector<LayerRule> layers;
  std::vector<SpriteRule> sprites;
  std::vector<TileRule> tiles;
  bool mode7_hdma_override = false;
  bool allow_color_math = false;
};

using PresetMap = std::unordered_map<std::string, ScenePreset>;

// Returns true if key matched a shared visual field; sets ok=false on parse error.
auto parse_visual_field(std::string_view key, const JsonValue& val, const std::string& ctx,
                        CameraPreset& camera, LightPreset& light,
                        std::vector<LayerRule>& layers, std::vector<SpriteRule>& sprites,
                        std::vector<TileRule>& tiles,
                        bool& mode7_hdma_override, bool& allow_color_math,
                        std::vector<std::string>& warnings, std::string& error, bool& ok) -> bool {
  if(key == "camera") {
    ok = parse_camera(val, ctx + ".camera", camera, warnings, error);
    return true;
  }
  if(key == "light") {
    ok = parse_light(val, ctx + ".light", light, warnings, error);
    return true;
  }
  if(key == "mode7_hdma_override") {
    const auto* b = std::get_if<bool>(&val.data);
    if(!b) { error = ctx + ".mode7_hdma_override must be a boolean"; ok = false; return true; }
    mode7_hdma_override = *b;
    return true;
  }
  if(key == "allow_color_math") {
    const auto* b = std::get_if<bool>(&val.data);
    if(!b) { error = ctx + ".allow_color_math must be a boolean"; ok = false; return true; }
    allow_color_math = *b;
    return true;
  }
  if(key == "layers") {
    const auto* arr = std::get_if<JsonArray>(&val.data);
    if(!arr) { error = ctx + ".layers must be an array"; ok = false; return true; }
    layers.clear();
    layers.reserve(arr->size());
    for(std::size_t j = 0; j < arr->size(); j++) {
      LayerRule rule;
      if(!parse_layer((*arr)[j], ctx + ".layers[" + std::to_string(j) + "]", rule, warnings, error)) {
        ok = false;
        return true;
      }
      layers.push_back(std::move(rule));
    }
    return true;
  }
  if(key == "sprites") {
    const auto* arr = std::get_if<JsonArray>(&val.data);
    if(!arr) { error = ctx + ".sprites must be an array"; ok = false; return true; }
    sprites.clear();
    sprites.reserve(arr->size());
    for(std::size_t j = 0; j < arr->size(); j++) {
      SpriteRule rule;
      if(!parse_sprite((*arr)[j], ctx + ".sprites[" + std::to_string(j) + "]", rule, warnings, error)) {
        ok = false;
        return true;
      }
      sprites.push_back(std::move(rule));
    }
    return true;
  }
  if(key == "tiles") {
    const auto* arr = std::get_if<JsonArray>(&val.data);
    if(!arr) { error = ctx + ".tiles must be an array"; ok = false; return true; }
    tiles.clear();
    tiles.reserve(arr->size());
    for(std::size_t j = 0; j < arr->size(); j++) {
      TileRule rule;
      if(!parse_tile((*arr)[j], ctx + ".tiles[" + std::to_string(j) + "]", rule, warnings, error)) {
        ok = false;
        return true;
      }
      tiles.push_back(std::move(rule));
    }
    return true;
  }
  return false;
}

auto parse_presets(const JsonValue& v, PresetMap& out,
                   std::vector<std::string>& warnings, std::string& error) -> bool {
  const auto* obj = std::get_if<JsonObject>(&v.data);
  if(!obj) { error = "presets must be an object"; return false; }
  for(const auto& [name, preset_val] : *obj) {
    const std::string ctx = "presets." + name;
    const auto* pobj = std::get_if<JsonObject>(&preset_val.data);
    if(!pobj) { error = ctx + " must be an object"; return false; }
    ScenePreset preset;
    for(const auto& [key, val] : *pobj) {
      bool ok = true;
      if(parse_visual_field(key, val, ctx, preset.camera, preset.light, preset.layers, preset.sprites,
                            preset.tiles, preset.mode7_hdma_override, preset.allow_color_math, warnings, error, ok)) {
        if(!ok) return false;
      } else {
        warnings.push_back(ctx + ": unknown key '" + key + "' ignored");
      }
    }
    out.emplace(name, std::move(preset));
  }
  return true;
}

auto parse_wram_match(const JsonValue& v, const std::string& ctx, std::vector<WramCondition>& out,
                      std::vector<std::string>& warnings, std::string& error) -> bool {
  const auto* arr = std::get_if<JsonArray>(&v.data);
  if(!arr || arr->empty()) { error = ctx + " must be a non-empty array"; return false; }
  out.clear();
  out.reserve(arr->size());
  for(std::size_t j = 0; j < arr->size(); j++) {
    const std::string entry_ctx = ctx + "[" + std::to_string(j) + "]";
    const auto* eobj = std::get_if<JsonObject>(&(*arr)[j].data);
    if(!eobj) { error = entry_ctx + " must be an object"; return false; }
    WramCondition cond;
    bool has_addr = false, has_value = false;
    for(const auto& [key, val] : *eobj) {
      std::int64_t num = 0;
      if(key == "addr") {
        if(!read_int_range(val, entry_ctx + ".addr", 0, MaxWramAddr - 1, num, error)) return false;
        cond.addr = static_cast<std::uint32_t>(num);
        has_addr = true;
      } else if(key == "value") {
        if(!read_int_range(val, entry_ctx + ".value", 0, 255, num, error)) return false;
        cond.value = static_cast<std::uint8_t>(num);
        has_value = true;
      } else if(key == "mask") {
        if(!read_int_range(val, entry_ctx + ".mask", 0, 255, num, error)) return false;
        cond.mask = static_cast<std::uint8_t>(num);
      } else {
        warnings.push_back(entry_ctx + ": unknown key '" + key + "' ignored");
      }
    }
    if(!has_addr) { error = entry_ctx + " missing required 'addr'"; return false; }
    if(!has_value) { error = entry_ctx + " missing required 'value'"; return false; }
    out.push_back(cond);
  }
  return true;
}

auto parse_scene(const JsonValue& v, std::size_t index, const PresetMap& presets, SceneRule& out,
                 std::vector<std::string>& warnings, std::string& error) -> bool {
  const std::string ctx = "scenes[" + std::to_string(index) + "]";
  const auto* obj = std::get_if<JsonObject>(&v.data);
  if(!obj) { error = ctx + " must be an object"; return false; }

  // Apply preset defaults before scene-level keys so overrides work regardless of JSON key order.
  for(const auto& [key, val] : *obj) {
    if(key != "preset") continue;
    const auto* name = std::get_if<std::string>(&val.data);
    if(!name || name->empty()) { error = ctx + ".preset must be a non-empty string"; return false; }
    const auto it = presets.find(*name);
    if(it == presets.end()) { error = ctx + ": unknown preset '" + *name + "'"; return false; }
    out.camera = it->second.camera;
    out.light = it->second.light;
    out.layers = it->second.layers;
    out.sprites = it->second.sprites;
    out.tiles = it->second.tiles;
    out.mode7_hdma_override = it->second.mode7_hdma_override;
    out.allow_color_math = it->second.allow_color_math;
    break;
  }

  bool seen_id = false, seen_wram_addr = false, seen_wram_value = false, seen_wram_match = false;
  for(const auto& [key, val] : *obj) {
    bool ok = true;
    if(key == "preset") {
      continue;
    } else if(key == "id") {
      const auto* s = std::get_if<std::string>(&val.data);
      if(!s) { error = ctx + ".id must be a string"; return false; }
      out.id = *s;
      seen_id = true;
    } else if(key == "wram_addr") {
      std::int64_t addr = 0;
      if(!read_int_range(val, ctx + ".wram_addr", 0, MaxWramAddr - 1, addr, error)) return false;
      out.wram_addr = static_cast<std::uint32_t>(addr);
      seen_wram_addr = true;
    } else if(key == "wram_value") {
      std::int64_t byte_val = 0;
      if(!read_int_range(val, ctx + ".wram_value", 0, 255, byte_val, error)) return false;
      out.wram_value = static_cast<std::uint8_t>(byte_val);
      seen_wram_value = true;
    } else if(key == "wram_match") {
      if(!parse_wram_match(val, ctx + ".wram_match", out.wram_match, warnings, error)) return false;
      seen_wram_match = true;
    } else if(parse_visual_field(key, val, ctx, out.camera, out.light, out.layers, out.sprites, out.tiles,
                                 out.mode7_hdma_override, out.allow_color_math, warnings, error, ok)) {
      if(!ok) return false;
    } else {
      warnings.push_back(ctx + ": unknown key '" + key + "' ignored");
    }
  }

  if(seen_wram_match && (seen_wram_addr || seen_wram_value)) {
    error = ctx + ": cannot mix 'wram_match' with 'wram_addr'/'wram_value'";
    return false;
  }
  if(seen_wram_addr != seen_wram_value) {
    error = ctx + ": selector requires both 'wram_addr' and 'wram_value'";
    return false;
  }
  out.has_selector = (seen_wram_addr && seen_wram_value) || seen_wram_match;
  if(!seen_id || !has_non_whitespace(out.id)) warnings.push_back(ctx + ": missing or empty 'id'");
  return true;
}

auto json_string(std::string_view value) -> std::string {
  std::string out = "\"";
  for(unsigned char c : value) {
    if(c == '"' || c == '\\') out += '\\';
    if(c < 0x20) out += std::format("\\u{:04x}", c);
    else out += static_cast<char>(c);
  }
  out += '"';
  if(std::ranges::any_of(value, [](unsigned char c) { return c >= 0x80; })) {
    JsonValue parsed;
    std::string error;
    if(!JsonParser(out).parse(parsed, error)) throw std::invalid_argument(error);
  }
  return out;
}

auto json_float(float value) -> std::string {
  if(!std::isfinite(value)) throw std::invalid_argument("non-finite profile number");
  // The shortest decimal for FLT_MAX exceeds the schema's upper bound.
  if(std::abs(value) == std::numeric_limits<float>::max()) return std::format("{}", double(value));
  return std::format("{}", value);
}

auto json_mode(RenderMode mode) -> std::string_view {
  switch(mode) {
    case RenderMode::Stock2D: return "stock2d";
    case RenderMode::Flat: return "flat";
    case RenderMode::Voxel: return "voxel";
  }
  throw std::invalid_argument("invalid render mode");
}

}  // namespace

bool Profile::matches_rom(std::string_view sha256) const {
  if(!is_valid_sha256_hex(sha256)) return false;
  for(const auto& candidate : rom_sha256) {
    if(!is_valid_sha256_hex(candidate)) continue;
    bool eq = true;
    for(std::size_t i = 0; i < 64; i++) {
      if(ascii_lower(candidate[i]) != ascii_lower(sha256[i])) {
        eq = false;
        break;
      }
    }
    if(eq) return true;
  }
  return false;
}

LoadResult parse_profile_json(std::string_view json_text) {
  LoadResult result;
  if(json_text.empty()) {
    result.error = "profile JSON is empty";
    return result;
  }
  if(json_text.size() > MaxProfileBytes) {
    result.error = "profile JSON exceeds 1 MiB limit";
    return result;
  }

  JsonValue root;
  JsonParser parser(json_text);
  if(!parser.parse(root, result.error)) return result;

  const auto* obj = std::get_if<JsonObject>(&root.data);
  if(!obj) {
    result.error = "profile JSON root must be an object";
    return result;
  }

  Profile parsed;
  PresetMap presets;
  const JsonValue* scenes_val = nullptr;
  bool seen_schema = false;
  bool seen_game_id = false;
  bool seen_hashes = false;

  for(const auto& [key, val] : *obj) {
    if(key == "schema_version") {
      std::int64_t ver = 0;
      if(!read_int_range(val, "schema_version", 1, std::numeric_limits<std::uint32_t>::max(), ver, result.error)) {
        return result;
      }
      if(ver != ProfileSchemaVersion) {
        result.error = "unsupported profile schema_version";
        return result;
      }
      parsed.schema_version = static_cast<std::uint32_t>(ver);
      seen_schema = true;
    } else if(key == "game_id") {
      const auto* s = std::get_if<std::string>(&val.data);
      if(!s || !has_non_whitespace(*s)) {
        result.error = "game_id must be a non-empty string";
        return result;
      }
      parsed.game_id = *s;
      seen_game_id = true;
    } else if(key == "rom_sha256") {
      const auto* arr = std::get_if<JsonArray>(&val.data);
      if(!arr || arr->empty()) {
        result.error = "rom_sha256 must be a non-empty array";
        return result;
      }
      parsed.rom_sha256.reserve(arr->size());
      for(std::size_t i = 0; i < arr->size(); i++) {
        const auto* h = std::get_if<std::string>(&(*arr)[i].data);
        if(!h || !is_valid_sha256_hex(*h)) {
          result.error = "rom_sha256[" + std::to_string(i) + "] must be a 64-char hex string";
          return result;
        }
        parsed.rom_sha256.push_back(to_lower_ascii(*h));
      }
      seen_hashes = true;
    } else if(key == "presets") {
      if(!parse_presets(val, presets, result.warnings, result.error)) return result;
    } else if(key == "scenes") {
      scenes_val = &val;
    } else {
      result.warnings.push_back("root: unknown key '" + key + "' ignored");
    }
  }

  // Parse scenes after presets so scene preset references resolve regardless of JSON key order.
  if(scenes_val) {
    const auto* arr = std::get_if<JsonArray>(&scenes_val->data);
    if(!arr) {
      result.error = "scenes must be an array";
      return result;
    }
    parsed.scenes.reserve(arr->size());
    for(std::size_t i = 0; i < arr->size(); i++) {
      SceneRule scene;
      if(!parse_scene((*arr)[i], i, presets, scene, result.warnings, result.error)) return result;
      parsed.scenes.push_back(std::move(scene));
    }
  }

  if(!seen_schema) {
    result.error = "missing required 'schema_version'";
    return result;
  }
  if(!seen_game_id) {
    result.error = "missing required 'game_id'";
    return result;
  }
  if(!seen_hashes) {
    result.error = "missing required 'rom_sha256'";
    return result;
  }

  result.profile = std::move(parsed);
  return result;
}

LoadResult load_profile_file(const std::string& path) {
  LoadResult result;
  std::error_code ec;
  const auto status = std::filesystem::status(path, ec);
  if(ec || !std::filesystem::exists(status)) {
    result.error = "cannot open profile file: " + path;
    return result;
  }
  if(!std::filesystem::is_regular_file(status)) {
    result.error = "profile path is not a regular file: " + path;
    return result;
  }

  // Reject empty or oversized files before reading the contents into memory.
  const std::uintmax_t file_bytes = std::filesystem::file_size(path, ec);
  if(ec) {
    result.error = "cannot stat profile file: " + path;
    return result;
  }
  if(file_bytes == 0) {
    result.error = "profile file is empty: " + path;
    return result;
  }
  if(file_bytes > MaxProfileBytes) {
    result.error = "profile file exceeds 1 MiB limit: " + path;
    return result;
  }

  std::ifstream in(path, std::ios::binary);
  if(!in) {
    result.error = "cannot open profile file: " + path;
    return result;
  }

  std::string content;
  content.resize(static_cast<std::size_t>(file_bytes) + 1);
  in.read(content.data(), static_cast<std::streamsize>(content.size()));
  const auto bytes_read = static_cast<std::size_t>(in.gcount());
  if(in.bad()) {
    result.error = "failed reading profile file: " + path;
    return result;
  }
  if(bytes_read == 0) {
    result.error = "profile file is empty: " + path;
    return result;
  }
  if(bytes_read > MaxProfileBytes) {
    result.error = "profile file exceeds 1 MiB limit: " + path;
    return result;
  }
  content.resize(bytes_read);

  return parse_profile_json(content);
}

std::string serialize_profile_json(const Profile& profile) {
  std::string out = std::format("{{\n  \"schema_version\": {},\n  \"game_id\": {},\n  \"rom_sha256\": [",
                                profile.schema_version, json_string(profile.game_id));
  for(std::size_t i = 0; i < profile.rom_sha256.size(); ++i) {
    if(i) out += ", ";
    out += json_string(profile.rom_sha256[i]);
  }
  out += "],\n  \"scenes\": [";
  for(std::size_t i = 0; i < profile.scenes.size(); ++i) {
    const auto& scene = profile.scenes[i];
    if(i) out += ',';
    out += "\n    {\n      \"id\": " + json_string(scene.id);
    auto array = [&](std::string_view name, const auto& entries, auto render) {
      if(entries.empty()) return;
      out += std::format(",\n      \"{}\": [", name);
      for(std::size_t j = 0; j < entries.size(); ++j) {
        if(j) out += ',';
        out += "\n        {" + render(entries[j]) + "}";
      }
      out += "\n      ]";
    };
    if(!scene.wram_match.empty()) {
      array("wram_match", scene.wram_match, [](const WramCondition& c) {
        return std::format(R"("addr": {}, "value": {}, "mask": {})", c.addr, c.value, c.mask);
      });
    } else if(scene.has_selector) {
      out += std::format(",\n      \"wram_addr\": {},\n      \"wram_value\": {}", scene.wram_addr, scene.wram_value);
    }
    const auto& camera = scene.camera;
    const auto& light = scene.light;
    out += ",\n      \"camera\": {" + std::format(R"("fov_deg": {}, "pitch_deg": {}, "distance": {})",
        json_float(camera.fov_deg), json_float(camera.pitch_deg), json_float(camera.distance)) + "}";
    out += ",\n      \"light\": {" + std::format(
        R"("ambient": {}, "dir_x": {}, "dir_y": {}, "dir_z": {}, "bloom": {}, "dof": {})",
        json_float(light.ambient), json_float(light.dir_x), json_float(light.dir_y),
        json_float(light.dir_z), json_float(light.bloom), json_float(light.dof)) + "}";
    if(scene.mode7_hdma_override) out += ",\n      \"mode7_hdma_override\": true";
    if(scene.allow_color_math) out += ",\n      \"allow_color_math\": true";
    array("layers", scene.layers, [](const LayerRule& rule) {
      return std::format(
          R"("layer": {}, "mode": "{}", "depth": {}, "tilt_deg": {}, "overlay": {}, "shadow_receiver": {})",
          rule.layer, json_mode(rule.mode), json_float(rule.depth), json_float(rule.tilt_deg),
          rule.overlay, rule.shadow_receiver);
    });
    auto tile_fields = [](const auto& rule) {
      auto fields = std::format(R"("tile_hash": {}, "mode": "{}", "depth_bias": {})",
                                json_string(rule.tile_hash), json_mode(rule.mode), json_float(rule.depth_bias));
      if(rule.extrusion_depth != 0) fields += ", \"extrusion_depth\": " + json_float(rule.extrusion_depth);
      return fields;
    };
    array("sprites", scene.sprites, [&](const SpriteRule& rule) {
      return tile_fields(rule) + ", \"height_scale\": " + json_float(rule.height_scale);
    });
    array("tiles", scene.tiles, tile_fields);
    out += "\n    }";
  }
  out += "\n  ]\n}\n";
  return out;
}

std::string save_profile_file(const std::string& path, const Profile& profile) {
  if(path.empty() || path.find('\0') != std::string::npos) return "invalid profile path";
  std::string json;
  try {
    json = serialize_profile_json(profile);
  } catch(const std::invalid_argument& error) {
    return error.what();
  }
  const auto result = parse_profile_json(json);
  if(!result.profile) return result.error;
  if(!result.warnings.empty()) return result.warnings.front();
  if(result.profile->scenes != profile.scenes) return "profile scenes changed during serialization";
  // The loader accepts legacy short IDs, but authored profiles require SHA-256.
  for(const auto& scene : profile.scenes) {
    for(const auto& sprite : scene.sprites) {
      if(!is_valid_sha256_hex(sprite.tile_hash)) return "invalid sprite tile_hash in scene " + scene.id;
    }
  }

  // An interrupted save must not block the next one or truncate another writer's file.
  const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  const auto tmp = std::format("{}.{}.tmp", path, stamp);
  auto* file = std::fopen(tmp.c_str(), "wbx");
  if(!file) return "cannot create temporary profile: " + tmp;
  const bool written = std::fwrite(json.data(), 1, json.size(), file) == json.size() && !std::ferror(file);
  if(std::fclose(file) != 0 || !written) {
    std::remove(tmp.c_str());
    return "failed to write temporary profile: " + tmp;
  }
  std::error_code ec;
  std::filesystem::rename(tmp, path, ec);
  if(ec) {
    std::remove(tmp.c_str());
    return "failed to replace profile " + path + ": " + ec.message();
  }
  return {};
}

bool upsert_layer_rule(SceneRule& scene, const LayerRule& rule) {
  if(rule.layer < 0 || rule.layer > 3 || !std::isfinite(rule.depth)
      || !std::isfinite(rule.tilt_deg) || std::abs(rule.tilt_deg) > 90) return false;
  auto it = std::ranges::find(scene.layers, rule.layer, &LayerRule::layer);
  if(it == scene.layers.end()) scene.layers.push_back(rule);
  else *it = rule;
  std::ranges::sort(scene.layers, {}, &LayerRule::layer);
  return true;
}

bool upsert_sprite_rule(SceneRule& scene, const SpriteRule& rule) {
  if(!has_non_whitespace(rule.tile_hash) || !std::isfinite(rule.depth_bias)
      || !std::isfinite(rule.height_scale) || rule.height_scale <= 0
      || !std::isfinite(rule.extrusion_depth) || rule.extrusion_depth < 0 || rule.extrusion_depth > 10) return false;
  const auto hash = to_lower_ascii(rule.tile_hash);
  for(auto& sprite : scene.sprites) {
    if(to_lower_ascii(sprite.tile_hash) == hash) {
      sprite = rule;
      return true;
    }
  }
  scene.sprites.push_back(rule);
  return true;
}

}  // namespace snes2dhd::profile
