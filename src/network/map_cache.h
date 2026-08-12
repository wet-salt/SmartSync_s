#pragma once

#include <Arduino.h>
#include "network/map_model.h"

// ======================================================
//  局部地图 Flash 缓存
//  用 Preferences(NVS) 保存后端返回的原始地图 JSON 与版本号，
//  版本一致时直接复用缓存，避免每次启动重复请求。
// ======================================================

// 读取缓存。成功返回 true，并把 version 与原始 JSON 带出。
bool map_cache_load(int32_t& out_version, String& out_json);

// 写入缓存。version 与 JSON 一起持久化。
bool map_cache_save(int32_t version, const String& json);

// 清空缓存（通常不需要，保留接口备用）。
void map_cache_clear();

// 解析后端 local-map 的 data 段 JSON 到 BackendLocalMap。
bool map_parse_payload(const String& json, BackendLocalMap& out_map);

// 启动阶段立即取得可显示地图：优先使用上次成功缓存；首次启动或缓存
// 损坏时使用固件内置的 1F 演示地图。该接口不访问网络。
bool map_load_startup(BackendLocalMap& out_map, bool& out_from_cache);
