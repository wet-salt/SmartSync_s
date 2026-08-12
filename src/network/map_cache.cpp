#include "map_cache.h"

#include <Preferences.h>
#include <ArduinoJson.h>

// 命名空间 / 键
#define MAP_CACHE_NS       "localmap"
#define MAP_CACHE_KEY_VER  "version"
#define MAP_CACHE_KEY_JSON "json"

// 首次开机也能立即显示的本地底图。后台取得后端 local-map 后仍会用
// ui_set_local_map() 覆盖它，因此这里不是动态地图的替代品。
static const char DEFAULT_LOCAL_MAP_JSON[] = R"json(
{
  "v": 0, "r": 2, "f": 1,
  "s": "DEMO-12", "c": "B_1F_01", "b": [0, 0, 800, 620],
  "n": [
    {"id":"B_1F_01","t":"device","n":"当前位置","f":1,"x":400,"y":290},
    {"id":"B_1F_02","t":"device","n":"左侧路口","f":1,"x":250,"y":290},
    {"id":"B_1F_03","t":"device","n":"右侧路口","f":1,"x":550,"y":290},
    {"id":"B_1F_04","t":"device","n":"挂号收费处","f":1,"x":110,"y":170},
    {"id":"B_1F_05","t":"device","n":"门诊药房","f":1,"x":690,"y":170},
    {"id":"B_1F_06","t":"device","n":"内科诊室","f":1,"x":140,"y":435},
    {"id":"B_1F_07","t":"device","n":"候诊区","f":1,"x":660,"y":435},
    {"id":"LOBBY_1F","t":"destination","n":"1楼大厅入口","f":1,"x":400,"y":435}
  ],
  "e": [
    {"f":"B_1F_01","t":"B_1F_02","d":"left","m":8,"c":""},
    {"f":"B_1F_01","t":"B_1F_03","d":"right","m":8,"c":""},
    {"f":"B_1F_02","t":"B_1F_04","d":"left","m":6,"c":""},
    {"f":"B_1F_02","t":"B_1F_06","d":"forward","m":10,"c":""},
    {"f":"B_1F_03","t":"B_1F_05","d":"right","m":7,"c":""},
    {"f":"B_1F_03","t":"B_1F_07","d":"forward","m":9,"c":""},
    {"f":"B_1F_01","t":"LOBBY_1F","d":"forward","m":8,"c":""}
  ],
  "p": [
    {"id":"ROOM_1F_REGISTER","t":"room","n":"挂号收费处","g":["rect",20,40,180,135,14],"s":["#2D8FE6","#FFFFFF"]},
    {"id":"ROOM_1F_WASH","t":"label","n":"洗手间","g":["text",210,40],"s":["#3EB5D8"]},
    {"id":"ROOM_1F_LOBBY","t":"room","n":"1楼大厅入口","g":["rect",310,400,180,135,14],"s":["#43AD51","#FFFFFF"]},
    {"id":"ROOM_1F_PHARMACY","t":"room","n":"门诊药房","g":["rect",600,40,180,135,14],"s":["#2D8FE6","#FFFFFF"]}
  ]
}
)json";

template <size_t N>
static void copy_text(char (&dest)[N], const char* source) {
    if (!source) source = "";
    snprintf(dest, N, "%s", source);
}

bool map_cache_load(int32_t& out_version, String& out_json) {
    Preferences prefs;
    if (!prefs.begin(MAP_CACHE_NS, true)) {
        Serial.println("[MapCache] begin(read) failed");
        return false;
    }
    bool has_ver = prefs.isKey(MAP_CACHE_KEY_VER);
    bool has_json = prefs.isKey(MAP_CACHE_KEY_JSON);
    if (has_ver) out_version = prefs.getInt(MAP_CACHE_KEY_VER, 0);
    if (has_json) out_json = prefs.getString(MAP_CACHE_KEY_JSON, "");
    prefs.end();

    if (!has_ver || !has_json || out_json.isEmpty()) {
        Serial.println("[MapCache] no cached map");
        return false;
    }
    Serial.printf("[MapCache] loaded cached map v%d (%d bytes)\n",
                  out_version, out_json.length());
    return true;
}

bool map_cache_save(int32_t version, const String& json) {
    Preferences prefs;
    if (!prefs.begin(MAP_CACHE_NS, false)) {
        Serial.println("[MapCache] begin(write) failed");
        return false;
    }
    bool ok = prefs.putInt(MAP_CACHE_KEY_VER, version) &&
              prefs.putString(MAP_CACHE_KEY_JSON, json);
    prefs.end();
    Serial.printf("[MapCache] saved map v%d (%d bytes) -> %s\n",
                  version, json.length(), ok ? "OK" : "FAIL");
    return ok;
}

void map_cache_clear() {
    Preferences prefs;
    if (prefs.begin(MAP_CACHE_NS, false)) {
        prefs.remove(MAP_CACHE_KEY_VER);
        prefs.remove(MAP_CACHE_KEY_JSON);
        prefs.end();
        Serial.println("[MapCache] cleared");
    }
}

// 解析后端 local-map 的 data 段
bool map_parse_payload(const String& json, BackendLocalMap& out_map) {
    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, json);
    if (err) {
        Serial.printf("[MapCache] JSON parse failed: %s\n", err.c_str());
        return false;
    }

    // Value-initialize every nested array so missing/short JSON fields cannot
    // leave stale coordinates or unterminated strings from an earlier parse.
    out_map = BackendLocalMap{};
    out_map.version   = doc["v"] | 0;
    out_map.radius    = doc["r"] | 2;
    out_map.floor     = doc["f"] | 1;

    const char* s = doc["s"] | "";
    const char* c = doc["c"] | "";
    copy_text(out_map.station, s);
    copy_text(out_map.center, c);

    // b: [minX, minY, maxX, maxY]
    JsonArray b = doc["b"];
    int bi = 0;
    for (JsonVariant v : b) {
        if (bi >= 4) break;
        out_map.bounds[bi++] = v.as<int32_t>();
    }

    // n: 节点
    out_map.node_count = 0;
    for (JsonVariant v : doc["n"].as<JsonArray>()) {
        if (out_map.node_count >= MAP_MAX_NODES) break;
        JsonObject n = v.as<JsonObject>();
        MapNode& node = out_map.nodes[out_map.node_count];
        copy_text(node.id, n["id"] | "");
        copy_text(node.type, n["t"] | "");
        copy_text(node.name, n["n"] | "");
        node.floor = n["f"] | 1;
        node.x     = n["x"] | 0;
        node.y     = n["y"] | 0;
        out_map.node_count++;
    }

    // e: 边
    out_map.edge_count = 0;
    for (JsonVariant v : doc["e"].as<JsonArray>()) {
        if (out_map.edge_count >= MAP_MAX_EDGES) break;
        JsonObject e = v.as<JsonObject>();
        MapEdge& edge = out_map.edges[out_map.edge_count];
        copy_text(edge.from, e["f"] | "");
        copy_text(edge.to, e["t"] | "");
        copy_text(edge.direction, e["d"] | "");
        edge.meters = e["m"] | 0;
        copy_text(edge.floor_change, e["c"] | "");
        out_map.edge_count++;
    }

    // p: 特性（room / label）
    out_map.feature_count = 0;
    for (JsonVariant v : doc["p"].as<JsonArray>()) {
        if (out_map.feature_count >= MAP_MAX_FEATURES) break;
        JsonObject p = v.as<JsonObject>();
        MapFeature& feat = out_map.features[out_map.feature_count];
        copy_text(feat.id, p["id"] | "");
        copy_text(feat.type, p["t"] | "");
        copy_text(feat.name, p["n"] | "");

        JsonArray g = p["g"].as<JsonArray>();
        if (!g.isNull() && g.size() > 0) {
            copy_text(feat.geom, g[0] | "");
            if (g.size() > 1) feat.x = g[1].as<int32_t>();
            if (g.size() > 2) feat.y = g[2].as<int32_t>();
            if (g.size() > 3) feat.w = g[3].as<int32_t>();
            if (g.size() > 4) feat.h = g[4].as<int32_t>();
            if (g.size() > 5) feat.r = g[5].as<int32_t>();
        }
        JsonArray s_arr = p["s"].as<JsonArray>();
        if (!s_arr.isNull() && s_arr.size() > 0) {
            copy_text(feat.fill, s_arr[0] | "");
            if (s_arr.size() > 1)
                copy_text(feat.text_color, s_arr[1] | "");
        }
        out_map.feature_count++;
    }

    Serial.printf("[MapCache] parsed map v%d: %d nodes, %d edges, %d features\n",
                  out_map.version, out_map.node_count,
                  out_map.edge_count, out_map.feature_count);
    return out_map.node_count > 0;
}

bool map_load_startup(BackendLocalMap& out_map, bool& out_from_cache) {
    out_from_cache = false;

    int32_t cached_version = 0;
    String cached_json;
    if (map_cache_load(cached_version, cached_json)) {
        if (map_parse_payload(cached_json, out_map)) {
            out_from_cache = true;
            Serial.printf("[MapStartup] displaying cached map v%d immediately\n",
                          cached_version);
            return true;
        }
        Serial.println("[MapStartup] cached map invalid; using built-in map");
    }

    if (map_parse_payload(String(DEFAULT_LOCAL_MAP_JSON), out_map)) {
        Serial.println("[MapStartup] displaying built-in map immediately");
        return true;
    }

    Serial.println("[MapStartup] built-in map parse failed");
    return false;
}
