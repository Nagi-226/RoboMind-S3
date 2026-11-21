// board_status_json.cpp —— 纯 cJSON 构建，host/板端共用，保证字段名与 DiskPulse 协议同源。
#include "board_status_json.h"

#include "cJSON.h"

namespace board_status {

namespace {
cJSON* mem_json(const MemStats& m)
{
    cJSON* o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "total", static_cast<double>(m.total));
    cJSON_AddNumberToObject(o, "free", static_cast<double>(m.free));
    cJSON_AddNumberToObject(o, "largest_free_block", static_cast<double>(m.largest_free_block));
    return o;
}
}

std::string build_status_json(const Metrics& m)
{
    cJSON* root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "type", "status");

    cJSON* flash = cJSON_AddArrayToObject(root, "flash");
    for (const auto& p : m.flash) {
        cJSON* o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "name", p.name.c_str());
        cJSON_AddNumberToObject(o, "offset", static_cast<double>(p.offset));
        cJSON_AddNumberToObject(o, "size", static_cast<double>(p.size));
        cJSON_AddNumberToObject(o, "used", static_cast<double>(p.used));
        cJSON_AddItemToArray(flash, o);
    }

    cJSON_AddItemToObject(root, "heap", mem_json(m.heap));
    if (m.has_psram) {
        cJSON_AddItemToObject(root, "psram", mem_json(m.psram));
    } else {
        cJSON_AddNullToObject(root, "psram");
    }

    cJSON* tasks = cJSON_AddArrayToObject(root, "tasks");
    for (const auto& t : m.tasks) {
        cJSON* o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "name", t.name.c_str());
        cJSON_AddNumberToObject(o, "high_water_mark", static_cast<double>(t.high_water_mark));
        cJSON_AddItemToArray(tasks, o);
    }

    cJSON* files = cJSON_AddArrayToObject(root, "files");
    for (const auto& f : m.files) {
        cJSON* o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "path", f.path.c_str());
        cJSON_AddNumberToObject(o, "size", static_cast<double>(f.size));
        cJSON_AddStringToObject(o, "type", f.is_dir ? "dir" : "file");
        cJSON_AddItemToArray(files, o);
    }

    char* txt = cJSON_PrintUnformatted(root);
    std::string out = txt ? txt : "";
    cJSON_free(txt);
    cJSON_Delete(root);
    return out;
}

std::string build_ack_json(bool ok)
{
    cJSON* root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "type", "ack");
    cJSON_AddBoolToObject(root, "ok", ok);
    char* txt = cJSON_PrintUnformatted(root);
    std::string out = txt ? txt : "";
    cJSON_free(txt);
    cJSON_Delete(root);
    return out;
}

} // namespace board_status