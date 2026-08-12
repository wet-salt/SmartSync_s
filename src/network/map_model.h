#pragma once

#include <Arduino.h>

// ======================================================
//  局部地图数据模型（与后端 /api/substation/local-map 契约对应）
// ======================================================

#define MAP_MAX_NODES     32
#define MAP_MAX_EDGES     48
#define MAP_MAX_FEATURES  24

// 节点：n[]
struct MapNode {
    char id[32];       // 节点编号，如 B_1F_01
    char type[16];     // device / destination / elevator / stairs
    char name[64];     // UTF-8 显示名称
    int8_t floor;      // 楼层
    int32_t x;         // 逻辑坐标 x
    int32_t y;         // 逻辑坐标 y
};

// 边：e[]
struct MapEdge {
    char from[32];     // 起点节点 id
    char to[32];       // 终点节点 id
    char direction[12];// forward / left / right / backward
    int32_t meters;    // 距离（米）
    char floor_change[16]; // 楼层切换类型（电梯/楼梯/空）
};

// 特性：p[]（房间矩形 / 文字标签）
struct MapFeature {
    char id[32];       // 特性 id，如 ROOM_1F_LOBBY
    char type[16];     // room / label
    char name[64];     // UTF-8 名称，如 大厅入口
    char geom[8];      // rect / text
    int32_t x, y;      // 位置（rect 左上角 / text 锚点）
    int32_t w, h, r;   // rect 宽高圆角
    char fill[8];      // 填充色 "#57b65f"
    char text_color[8];// 文字色 "#ffffff"
};

// 完整局部地图
struct BackendLocalMap {
    int32_t version = 0;          // v 协议版本
    char station[32] = "";        // s 子站编码
    char center[32] = "";         // c 中心节点（子站注册位置）
    int8_t floor = 1;             // f 中心楼层
    int8_t radius = 2;            // r 邻接跳数
    int32_t bounds[4] = {0,0,0,0};// b [minX,minY,maxX,maxY]

    int node_count = 0;
    MapNode nodes[MAP_MAX_NODES];
    int edge_count = 0;
    MapEdge edges[MAP_MAX_EDGES];
    int feature_count = 0;
    MapFeature features[MAP_MAX_FEATURES];
};
