// Wi-Fi for the web page (web.cpp). The ESP32-P4 has no radio: Wi-Fi runs on the board's ESP32-C6 over
// SDIO (esp_hosted, RigDeck's patched copy in components/).
//
// Always: MultiDeck's own hotspot "MultiDeck-XXXXXX" (address 192.168.4.1).
// Also, when one is known: the home network, from (first found)
//   1. MultiDeck's own setting (set on its web page, NVS namespace "multideck"), or
//   2. RigDeck's settings (settings.txt on the shared "storage" partition), so a board already set up
//      for RigDeck needs nothing more.
// The hotspot password is RigDeck's too when RigDeck has one, else "multideck".
//
// Nothing here may stop MultiDeck: it is the way back for every other firmware. If the Wi-Fi chip does
// not answer, MultiDeck carries on without Wi-Fi.
#include "net.h"
#include "launcher.h"
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_spiffs.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"

static const char* TAG = "net";
static std::mutex s_mx;
static md::NetInfo s_info;
static esp_netif_t* s_sta = nullptr;
static bool s_want = false;
static int s_retry = 0;
static esp_timer_handle_t s_retryTimer = nullptr;
static std::string s_ssid, s_pass;
static std::atomic<bool> s_started{false};

namespace md {
NetInfo netInfo() {
    std::lock_guard<std::mutex> l(s_mx);
    return s_info;
}
}  // namespace md

static void setSta(const char* state, const std::string& reason = "", const std::string& ip = "") {
    std::lock_guard<std::mutex> l(s_mx);
    s_info.staState = state;
    s_info.staReason = reason;
    s_info.staIp = ip;
}

// RigDeck's settings.txt: key=value lines. Mounted for the moment it takes to read them, never formatted.
struct RigDeckWifi { std::string apSsid, apPass, staSsid, staPass; bool found = false; };
static RigDeckWifi readRigDeck() {
    RigDeckWifi r;
    esp_vfs_spiffs_conf_t fs = {};
    fs.base_path = "/rdfs";
    fs.partition_label = "storage";
    fs.max_files = 2;
    fs.format_if_mount_failed = false;
    if (esp_vfs_spiffs_register(&fs) != ESP_OK) return r;
    FILE* f = fopen("/rdfs/settings.txt", "r");
    if (f) {
        char line[200];
        while (fgets(line, sizeof line, f)) {
            std::string l = line;
            while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
            size_t eq = l.find('=');
            if (eq == std::string::npos) continue;
            std::string k = l.substr(0, eq), v = l.substr(eq + 1);
            if (k == "apSsid") r.apSsid = v;
            else if (k == "apPass") r.apPass = v;
            else if (k == "staSsid") r.staSsid = v;
            else if (k == "staPass") r.staPass = v;
        }
        fclose(f);
        r.found = true;
    }
    esp_vfs_spiffs_unregister("storage");
    return r;
}

// MultiDeck's own home-network setting. "set" = it was saved on the web page (an empty name then means
// "hotspot only", even if RigDeck has a network).
static bool readOwn(std::string& ssid, std::string& pass) {
    nvs_handle_t h;
    if (nvs_open("multideck", NVS_READONLY, &h) != ESP_OK) return false;
    uint8_t set = 0;
    nvs_get_u8(h, "wifiset", &set);
    char b[72];
    size_t n = sizeof b;
    if (set && nvs_get_str(h, "ssid", b, &n) == ESP_OK) ssid = b;
    n = sizeof b;
    if (set && nvs_get_str(h, "pass", b, &n) == ESP_OK) pass = b;
    nvs_close(h);
    return set != 0;
}

static std::string reasonText(int r) {
    switch (r) {
        case 201: return "network not found (it must be a 2.4 GHz network)";
        case 210: case 211: return "its security type is not supported";
        case 212: return "signal too weak";
        case 15: case 202: case 204: return "wrong password?";
        case 2: case 203: case 205: return "the router refused the connection";
        case 200: return "signal lost";
        default: return "disconnected (reason " + std::to_string(r) + ")";
    }
}

static void staConnect() {
    if (!s_want) return;
    setSta("connecting");
    esp_wifi_connect();
}

static void onEvent(void*, esp_event_base_t base, int32_t id, void* data) {
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        staConnect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_CONNECTED) {
        setSta("getting an address");
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        if (!s_want) return;                            // left on purpose (staJoin)
        const wifi_event_sta_disconnected_t* e = (const wifi_event_sta_disconnected_t*)data;
        int delayS = s_retry < 5 ? (2 << s_retry) : 60;   // 2, 4, 8 ... 60 s; the hotspot stays up
        s_retry++;
        std::string why = reasonText(e ? e->reason : 0);
        ESP_LOGW(TAG, "home network: %s; again in %d s", why.c_str(), delayS);
        setSta("retrying", why);
        esp_timer_stop(s_retryTimer);
        esp_timer_start_once(s_retryTimer, (uint64_t)delayS * 1000000ULL);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t* e = (ip_event_got_ip_t*)data;
        char ip[20];
        snprintf(ip, sizeof ip, IPSTR, IP2STR(&e->ip_info.ip));
        s_retry = 0;
        ESP_LOGI(TAG, "home network connected: http://%s", ip);
        setSta("connected", "", ip);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_LOST_IP) {
        if (s_want) setSta("getting an address");
    }
}

static void staJoin() {
    // Leave the old network first, with s_want off, so its disconnect is not taken for a failure.
    s_want = false;
    esp_timer_stop(s_retryTimer);
    esp_wifi_disconnect();
    vTaskDelay(pdMS_TO_TICKS(200));
    if (s_ssid.empty()) {
        setSta("");
        return;
    }
    wifi_config_t sta = {};
    strlcpy((char*)sta.sta.ssid, s_ssid.c_str(), sizeof sta.sta.ssid);
    strlcpy((char*)sta.sta.password, s_pass.c_str(), sizeof sta.sta.password);
    sta.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;          // the strongest access point with this name
    sta.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    sta.sta.pmf_cfg.capable = true;
    esp_wifi_set_mode(WIFI_MODE_APSTA);
    esp_wifi_set_config(WIFI_IF_STA, &sta);
    s_want = true;
    s_retry = 0;
    ESP_LOGI(TAG, "joining \"%s\"", s_ssid.c_str());
    staConnect();
}

#define TRY(x) do { esp_err_t e_ = (x); if (e_ != ESP_OK) { ESP_LOGE(TAG, "%s: %s", #x, esp_err_to_name(e_)); return false; } } while (0)

static bool start() {
    TRY(esp_netif_init());
    esp_err_t e = esp_event_loop_create_default();
    if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) { ESP_LOGE(TAG, "event loop: %s", esp_err_to_name(e)); return false; }
    esp_netif_create_default_wifi_ap();
    s_sta = esp_netif_create_default_wifi_sta();

    uint8_t mac[6] = {};
    esp_read_mac(mac, ESP_MAC_BASE);
    char name[24];
    snprintf(name, sizeof name, "MultiDeck-%02X%02X%02X", mac[3], mac[4], mac[5]);
    if (s_sta) esp_netif_set_hostname(s_sta, name);

    RigDeckWifi rd = readRigDeck();
    std::string apPass = (rd.found && rd.apPass.size() >= 8) ? rd.apPass : (rd.found && rd.apPass.empty() ? "" : "multideck");
    std::string source;
    if (readOwn(s_ssid, s_pass)) source = s_ssid.empty() ? "hotspot only (set on MultiDeck's web page)" : "set on MultiDeck's web page";
    else if (rd.found && !rd.staSsid.empty()) { s_ssid = rd.staSsid; s_pass = rd.staPass; source = "RigDeck's settings"; }
    else source = "none set";
    {
        std::lock_guard<std::mutex> l(s_mx);
        s_info.apSsid = name;
        s_info.apPass = apPass;
        s_info.apIp = "192.168.4.1";
        s_info.staSsid = s_ssid;
        s_info.source = source;
    }

    esp_timer_create_args_t ta = {};
    ta.callback = [](void*) { staConnect(); };
    ta.name = "sta-retry";
    esp_timer_create(&ta, &s_retryTimer);

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    TRY(esp_wifi_init(&init));
    esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, onEvent, nullptr, nullptr);
    esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, onEvent, nullptr, nullptr);
    esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_LOST_IP, onEvent, nullptr, nullptr);

    wifi_config_t ap = {};
    strlcpy((char*)ap.ap.ssid, name, sizeof ap.ap.ssid);
    ap.ap.ssid_len = (uint8_t)strlen(name);
    strlcpy((char*)ap.ap.password, apPass.c_str(), sizeof ap.ap.password);
    ap.ap.channel = 6;
    ap.ap.max_connection = 4;
    ap.ap.authmode = apPass.empty() ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA2_PSK;
    TRY(esp_wifi_set_mode(s_ssid.empty() ? WIFI_MODE_AP : WIFI_MODE_APSTA));
    TRY(esp_wifi_set_config(WIFI_IF_AP, &ap));
    TRY(esp_wifi_start());
    {
        std::lock_guard<std::mutex> l(s_mx);
        s_info.up = true;
    }
    ESP_LOGI(TAG, "hotspot %s (http://192.168.4.1); home network: %s", name, s_ssid.empty() ? "none" : s_ssid.c_str());
    if (!s_ssid.empty()) staJoin();
    return true;
}

bool net_start() {
    if (s_started.exchange(true)) return true;
    bool ok = start();
    if (!ok) ESP_LOGE(TAG, "Wi-Fi did not start: MultiDeck carries on without it");
    return ok;
}

// From the web page. The reply is sent first; the change is made a moment later by a short task (a
// request that came over the home network would otherwise lose its connection mid-reply).
void net_set_home(const std::string& ssid, const std::string& pass) {
    nvs_handle_t h;
    if (nvs_open("multideck", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "wifiset", 1);
        nvs_set_str(h, "ssid", ssid.c_str());
        nvs_set_str(h, "pass", pass.c_str());
        nvs_commit(h);
        nvs_close(h);
    }
    {
        std::lock_guard<std::mutex> l(s_mx);
        s_info.staSsid = ssid;
        s_info.source = ssid.empty() ? "hotspot only (set on MultiDeck's web page)" : "set on MultiDeck's web page";
    }
    s_ssid = ssid;
    s_pass = pass;
    if (!md::netInfo().up) return;
    xTaskCreate([](void*) {
        vTaskDelay(pdMS_TO_TICKS(800));
        staJoin();
        vTaskDelete(nullptr);
    }, "sta-join", 4096, nullptr, 5, nullptr);
}
