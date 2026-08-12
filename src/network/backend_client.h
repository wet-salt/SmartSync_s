#pragma once

#include <Arduino.h>
#include "network/map_model.h"
#include "config/smartsync_secrets.h"

struct BackendNavigationResult {
    String display_name;
    String display_name_en;
    String from_node_code;
    String to_node_code;
    String destination;
    String direction;
    String guidance_cn;
    String guidance_en;
    String audio_file;
    int total_distance = 0;
};

// 业务端 API 网关（原 http://20.196.218.72:10138 已失效，502）
#define BACKEND_BASE_URL        "https://service.ss.leeinx.com"
#define BACKEND_TERMINAL_CODE   SMARTSYNC_BACKEND_TERMINAL_CODE
#define BACKEND_TERMINAL_SECRET SMARTSYNC_BACKEND_SECRET
// 当前子站注册的 B 级节点（已在管理端注册，B_1F_01 = 大厅入口指引）
#define BACKEND_NODE_ID         "B_1F_01"

// Demo deployment: a physical RC522 card triggers a random local patient and
// navigation result, without requiring that card UID to exist in the backend.
// Set to 0 after the hospital patient/NFC binding service is available.
#ifndef SMARTSYNC_ENABLE_VIRTUAL_PATIENTS
#define SMARTSYNC_ENABLE_VIRTUAL_PATIENTS 1
#endif

// Test fixture override. Clear this string after binding a physical RC522 UID.
#ifndef BACKEND_TEST_NFC_UID
#define BACKEND_TEST_NFC_UID     ""
#endif

bool backend_client_login();
bool backend_client_navigate_nfc(const String& scanned_uid,
                                 BackendNavigationResult& result);

// ── 局部地图 ────────────────────────────────────────────────
// 登录后拉取以本子站注册节点为中心、radius 跳内的局部地图。
// 返回 true 表示成功拿到地图数据；失败时返回 false。
// 内部会先尝试读 Flash 缓存（版本一致则直接用缓存，避免重复请求）。
bool backend_client_fetch_local_map(int radius,
                                    BackendLocalMap& out_map);
