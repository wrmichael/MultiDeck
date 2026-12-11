// MultiDeck's web page: put firmware on the microSD card from a phone or computer, name it, delete it,
// start it, and set the home Wi-Fi network. Served at the board's address (shown on the screen) and at
// http://192.168.4.1 on its hotspot.
//
//   GET  /                     the page (main/web/index.html)          GET /fwcheck.js, /font.ttf
//   GET  /api/status           card, Wi-Fi, firmware list (as the screen shows it)
//   GET  /api/state            small: change counter, copy progress, Wi-Fi (the page polls it)
//   POST /api/upload?name=X    body: the .bin. Written as firmware/.up-X, checked, then renamed to X
//   POST /api/name?name=X      body: name file text (first line title, then description); empty removes it
//   POST /api/delete?name=X    removes X and its name file
//   POST /api/start?name=X     starts X on the board (name "slot:0" / "slot:1": firmware only on the board)
//   POST /api/wifi             form: ssid, pass. MultiDeck's own home-network setting ("" = hotspot only)
//   GET  /log.txt              the board's log (last 128 kB), to download
#include "consolelog.h"
#include "fwimage.h"
#include "launcher.h"
#include "net.h"
#include "sdcard.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <sys/stat.h>
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "sdkconfig.h"

static const char* TAG = "web";
#ifndef CONFIG_MULTIDECK_FW_DIR
#define CONFIG_MULTIDECK_FW_DIR "/sdcard/firmware"
#endif
static const uint32_t MAX_UPLOAD = 16u * 1024 * 1024;

extern const char index_html_start[] asm("_binary_index_html_start");
extern const char index_html_end[] asm("_binary_index_html_end");
extern const char fwcheck_js_start[] asm("_binary_fwcheck_js_start");
extern const char fwcheck_js_end[] asm("_binary_fwcheck_js_end");
extern "C" const uint8_t audiowide_call_ttf[];
extern "C" const size_t audiowide_call_ttf_len;

// ---- helpers --------------------------------------------------------------------------------------
static std::string urlDecode(const std::string& s) {
    std::string o;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '+') o += ' ';
        else if (s[i] == '%' && i + 2 < s.size() && isxdigit((unsigned char)s[i + 1]) && isxdigit((unsigned char)s[i + 2])) {
            char h[3] = {s[i + 1], s[i + 2], 0};
            o += (char)strtol(h, nullptr, 16);
            i += 2;
        } else o += s[i];
    }
    return o;
}
static std::string param(httpd_req_t* req, const char* key) {
    size_t len = httpd_req_get_url_query_len(req);
    if (len == 0 || len > 600) return "";
    std::string q(len + 1, 0);
    if (httpd_req_get_url_query_str(req, &q[0], len + 1) != ESP_OK) return "";
    char v[400];
    if (httpd_query_key_value(q.c_str(), key, v, sizeof v) != ESP_OK) return "";
    return urlDecode(v);
}
static void parseForm(const std::string& body, std::map<std::string, std::string>& out) {
    size_t p = 0;
    while (p < body.size()) {
        size_t amp = body.find('&', p);
        if (amp == std::string::npos) amp = body.size();
        size_t eq = body.find('=', p);
        if (eq != std::string::npos && eq < amp) out[urlDecode(body.substr(p, eq - p))] = urlDecode(body.substr(eq + 1, amp - eq - 1));
        p = amp + 1;
    }
}
static std::string js(const std::string& s) {
    std::string o = "\"";
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') { o += '\\'; o += (char)c; }
        else if (c == '\n') o += "\\n";
        else if (c == '\r') o += "\\r";
        else if (c == '\t') o += "\\t";
        else if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); o += b; }
        else o += (char)c;
    }
    return o + "\"";
}
static esp_err_t sendJson(httpd_req_t* req, const std::string& body) {
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, body.data(), body.size());
}
static esp_err_t fail(httpd_req_t* req, const char* status, const std::string& msg) {
    httpd_resp_set_status(req, status);
    return sendJson(req, "{\"ok\":false,\"error\":" + js(msg) + "}");
}
static esp_err_t ok(httpd_req_t* req, const std::string& msg) { return sendJson(req, "{\"ok\":true,\"message\":" + js(msg) + "}"); }

static bool readBody(httpd_req_t* req, std::string& out, size_t max) {
    if (req->content_len > max) return false;
    out.resize(req->content_len);
    size_t got = 0;
    int timeouts = 0;
    while (got < out.size()) {
        int r = httpd_req_recv(req, &out[got], out.size() - got);
        if (r == HTTPD_SOCK_ERR_TIMEOUT) { if (++timeouts > 3) return false; continue; }
        if (r <= 0) return false;
        got += (size_t)r;
    }
    return true;
}

// A plain file name for the card: letters, digits, space . _ - ( ) +, ending in .bin, not hidden.
static bool goodName(const std::string& n) {
    if (n.size() < 5 || n.size() > 80 || n[0] == '.' || n[0] == '_' || n[0] == ' ') return false;
    for (unsigned char c : n)
        if (!(isalnum(c) || c == ' ' || c == '.' || c == '_' || c == '-' || c == '(' || c == ')' || c == '+')) return false;
    if (n.find("..") != std::string::npos) return false;
    std::string e = n.substr(n.size() - 4);
    for (auto& c : e) c = (char)tolower((unsigned char)c);
    return e == ".bin";
}
static std::string fwPath(const std::string& n) { return std::string(CONFIG_MULTIDECK_FW_DIR) + "/" + n; }
static std::string txtPath(const std::string& n) { return fwPath(n.substr(0, n.size() - 4) + ".txt"); }
static bool haveCard() {
    char info[64];
    return sdcard_mounted(info, sizeof info);
}
static size_t fileRead(void* ctx, uint32_t off, void* buf, size_t n) {
    FILE* f = (FILE*)ctx;
    if (fseek(f, (long)off, SEEK_SET) != 0) return 0;
    return fread(buf, 1, n, f);
}
struct BusyCard { BusyCard() { md::cardBusy(true); } ~BusyCard() { md::cardBusy(false); } };

// ---- pages ----------------------------------------------------------------------------------------
static esp_err_t hIndex(httpd_req_t* req) {
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
    return httpd_resp_send(req, index_html_start, index_html_end - index_html_start);
}
static esp_err_t hJs(httpd_req_t* req) {
    httpd_resp_set_type(req, "text/javascript; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
    return httpd_resp_send(req, fwcheck_js_start, fwcheck_js_end - fwcheck_js_start);
}
static esp_err_t hFont(httpd_req_t* req) {
    httpd_resp_set_type(req, "font/ttf");
    httpd_resp_set_hdr(req, "Cache-Control", "max-age=86400");
    return httpd_resp_send(req, (const char*)audiowide_call_ttf, audiowide_call_ttf_len);
}

// The board's log (consolelog.c), as a file to download: for troubleshooting without a serial cable.
static esp_err_t hLog(httpd_req_t* req) {
    char* buf = (char*)heap_caps_malloc(CONSOLELOG_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf) return fail(req, "500 Internal Server Error", "Out of memory.");
    size_t n = consolelog_copy(buf, CONSOLELOG_SIZE);
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "Content-Disposition", "attachment; filename=\"multideck-log.txt\"");
    std::string head = "MultiDeck " + md::fwVersion() + ": the last " + std::to_string(n / 1024) + " kB of the board's log\n\n";
    esp_err_t r = httpd_resp_send_chunk(req, head.data(), head.size());
    for (size_t off = 0; r == ESP_OK && off < n; off += 4096)
        r = httpd_resp_send_chunk(req, buf + off, std::min<size_t>(4096, n - off));
    free(buf);
    if (r == ESP_OK) r = httpd_resp_send_chunk(req, nullptr, 0);
    return r;
}

static std::string progressJson() {
    md::Progress p = md::progress();
    static const char* names[] = {"idle", "erasing", "copying", "checking", "starting", "failed"};
    return std::string("{\"launching\":") + (md::launching() ? "true" : "false") + ",\"phase\":\"" + names[p.phase] +
           "\",\"percent\":" + std::to_string(p.percent) + ",\"message\":" + js(p.message) + "}";
}
static std::string wifiJson() {
    md::NetInfo n = md::netInfo();
    return std::string("{\"up\":") + (n.up ? "true" : "false") + ",\"apSsid\":" + js(n.apSsid) + ",\"apPass\":" + js(n.apPass) +
           ",\"apIp\":" + js(n.apIp) + ",\"staSsid\":" + js(n.staSsid) + ",\"staState\":" + js(n.staState) + ",\"staIp\":" + js(n.staIp) +
           ",\"staReason\":" + js(n.staReason) + ",\"source\":" + js(n.source) + "}";
}

static esp_err_t hState(httpd_req_t* req) {
    return sendJson(req, "{\"v\":" + std::to_string(md::catalogVersion()) + ",\"progress\":" + progressJson() + ",\"wifi\":" + wifiJson() + "}");
}

static esp_err_t hStatus(httpd_req_t* req) {
    md::Catalog c;
    md::scan(c, false);
    std::string o = "{\"version\":" + js(md::fwVersion()) + ",\"v\":" + std::to_string(md::catalogVersion()) + ",\"sd\":{\"ok\":" +
                    (c.sdOk ? "true" : "false") + ",\"info\":" + js(c.sdInfo) + ",\"total\":" + std::to_string(c.sdTotal) +
                    ",\"free\":" + std::to_string(c.sdFree) + "},\"dir\":" + js(c.dir.size() > 7 ? c.dir.substr(7) : c.dir) +
                    ",\"progress\":" + progressJson() + ",\"wifi\":" + wifiJson() + ",\"hint\":" + js(md::returnHint()) + ",\"files\":[";
    bool first = true;
    for (const auto& e : c.entries) {
        if (!first) o += ',';
        first = false;
        o += "{\"file\":" + js(e.path.empty() ? "slot:" + std::to_string(e.slot) : e.file) + ",\"onCard\":" + (e.path.empty() ? "false" : "true") +
             ",\"title\":" + js(e.title) + ",\"desc\":" + js(e.desc) + ",\"project\":" + js(e.project) + ",\"version\":" + js(e.version) +
             ",\"idf\":" + js(e.idf) + ",\"built\":" + js(e.built) + ",\"size\":" + std::to_string(e.fileSize) +
             ",\"appLen\":" + std::to_string(e.appLen) + ",\"merged\":" + (e.merged ? "true" : "false") +
             ",\"slot\":" + std::to_string(e.slot) + ",\"last\":" + (e.last ? "true" : "false") + ",\"problem\":" + js(e.problem) +
             ",\"warning\":" + js(e.warning) + "}";
    }
    return sendJson(req, o + "]}");
}

// ---- changes --------------------------------------------------------------------------------------
static esp_err_t hUpload(httpd_req_t* req) {
    std::string name = param(req, "name");
    if (!goodName(name)) return fail(req, "400 Bad Request", "Use a plain file name ending in .bin (letters, digits, space . _ - ( ) +).");
    if (!haveCard()) return fail(req, "503 Service Unavailable", "There is no microSD card in the board.");
    if (md::launching()) return fail(req, "409 Conflict", "The board is starting a firmware right now.");
    size_t len = req->content_len;
    if (len < 300) return fail(req, "400 Bad Request", "The file is too small to be firmware.");
    if (len > MAX_UPLOAD) return fail(req, "413 Payload Too Large", "The file is too big (16 MB at most).");
    uint64_t total = 0, freeb = 0;
    sdcard_space(&total, &freeb);
    struct stat st;
    uint64_t old = stat(fwPath(name).c_str(), &st) == 0 ? (uint64_t)st.st_size : 0;
    if (freeb + old < len + 256 * 1024) return fail(req, "507 Insufficient Storage", "Not enough room on the card.");

    BusyCard busy;
    mkdir(CONFIG_MULTIDECK_FW_DIR, 0777);
    std::string tmp = fwPath(".up-" + name), fin = fwPath(name);
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f) return fail(req, "500 Internal Server Error", "Could not write to the card.");
    const size_t BUF = 16 * 1024;
    char* buf = (char*)heap_caps_malloc(BUF, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    if (!buf) buf = (char*)malloc(BUF);
    if (!buf) { fclose(f); remove(tmp.c_str()); return fail(req, "500 Internal Server Error", "Out of memory."); }
    size_t got = 0;
    int timeouts = 0;
    bool good = true;
    std::string why;
    while (got < len) {
        int r = httpd_req_recv(req, buf, std::min(BUF, len - got));
        if (r == HTTPD_SOCK_ERR_TIMEOUT) { if (++timeouts > 3) { good = false; why = "The upload stopped."; break; } continue; }
        if (r <= 0) { good = false; why = "The connection was lost during the upload."; break; }
        timeouts = 0;
        if (fwrite(buf, 1, (size_t)r, f) != (size_t)r) { good = false; why = "Writing to the card failed (is it full or locked?)."; break; }
        got += (size_t)r;
    }
    free(buf);
    if (fclose(f) != 0 && good) { good = false; why = "Writing to the card failed."; }
    if (!good) {
        remove(tmp.c_str());
        ESP_LOGW(TAG, "upload of %s failed: %s", name.c_str(), why.c_str());
        return fail(req, "500 Internal Server Error", why);
    }
    // the same check as the screen makes
    fwi_info_t* fi = (fwi_info_t*)malloc(sizeof(fwi_info_t));
    f = fi ? fopen(tmp.c_str(), "rb") : nullptr;
    if (!f) { free(fi); remove(tmp.c_str()); return fail(req, "500 Internal Server Error", "Could not read the upload back."); }
    fwi_inspect(fileRead, f, (uint32_t)len, fi);
    fclose(f);
    if (!fi->ok) {
        std::string e = fi->error;
        free(fi);
        remove(tmp.c_str());
        return fail(req, "422 Unprocessable Entity", "Not kept: " + e);
    }
    std::string project = fi->project, version = fi->version;
    // Read it back from the card and check its SHA-256: a card that stores data wrongly is caught here, not
    // when the firmware is started (seen on hardware: a card that put sectors of a file in the wrong place).
    if (fi->has_sha) {
        f = fopen(tmp.c_str(), "rb");
        uint8_t* rb = (uint8_t*)malloc(16 * 1024);
        bool same = false;
        if (f && rb && fseek(f, (long)fi->app_offset, SEEK_SET) == 0) {
            fwi_sha256_t c;
            fwi_sha256_init(&c);
            uint32_t left = fi->app_len - 32;
            bool rdok = true;
            while (left) {
                size_t k = std::min<uint32_t>(16 * 1024, left);
                if (fread(rb, 1, k, f) != k) { rdok = false; break; }
                fwi_sha256_update(&c, rb, k);
                left -= k;
            }
            uint8_t d[32];
            fwi_sha256_final(&c, d);
            same = rdok && memcmp(d, fi->sha256, 32) == 0;
        }
        if (f) fclose(f);
        free(rb);
        if (!same) {
            free(fi);
            remove(tmp.c_str());
            ESP_LOGE(TAG, "upload of %s: read back from the card, its SHA-256 does not match", name.c_str());
            return fail(req, "500 Internal Server Error",
                        "The card did not store the file correctly (read back, it does not match). The card may be failing "
                        "or smaller than it claims; try another card.");
        }
    }
    free(fi);
    remove(fin.c_str());                                  // FAT rename does not replace
    if (rename(tmp.c_str(), fin.c_str()) != 0) { remove(tmp.c_str()); return fail(req, "500 Internal Server Error", "Could not rename the upload."); }
    ESP_LOGI(TAG, "uploaded %s (%u bytes, %s %s)", name.c_str(), (unsigned)len, project.c_str(), version.c_str());
    md::catalogChanged();
    return ok(req, name + " is on the card.");
}

static esp_err_t hName(httpd_req_t* req) {
    std::string name = param(req, "name");
    if (!goodName(name)) return fail(req, "400 Bad Request", "Bad file name.");
    if (!haveCard()) return fail(req, "503 Service Unavailable", "There is no microSD card in the board.");
    std::string body;
    if (!readBody(req, body, 1024)) return fail(req, "400 Bad Request", "The name and description are too long (1 kB at most).");
    while (!body.empty() && (body.back() == '\n' || body.back() == '\r' || body.back() == ' ')) body.pop_back();
    std::string p = txtPath(name);
    if (body.empty()) {
        remove(p.c_str());
    } else {
        FILE* f = fopen(p.c_str(), "w");
        if (!f) return fail(req, "500 Internal Server Error", "Could not write the name file.");
        bool w = fwrite(body.data(), 1, body.size(), f) == body.size() && fputc('\n', f) != EOF;
        if (fclose(f) != 0 || !w) return fail(req, "500 Internal Server Error", "Could not write the name file.");
    }
    md::catalogChanged();
    return ok(req, "Saved.");
}

static esp_err_t hDelete(httpd_req_t* req) {
    std::string name = param(req, "name");
    if (!goodName(name)) return fail(req, "400 Bad Request", "Bad file name.");
    if (!haveCard()) return fail(req, "503 Service Unavailable", "There is no microSD card in the board.");
    if (md::launching()) return fail(req, "409 Conflict", "The board is starting a firmware right now.");
    if (remove(fwPath(name).c_str()) != 0) return fail(req, "404 Not Found", name + " is not on the card.");
    remove(txtPath(name).c_str());
    std::string upper = name.substr(0, name.size() - 4) + ".TXT";
    remove(fwPath(upper).c_str());
    ESP_LOGI(TAG, "deleted %s", name.c_str());
    md::catalogChanged();
    return ok(req, name + " deleted from the card.");
}

static esp_err_t hStart(httpd_req_t* req) {
    std::string name = param(req, "name");
    if (!(goodName(name) || name == "slot:0" || name == "slot:1")) return fail(req, "400 Bad Request", "Bad file name.");
    if (md::launching()) return fail(req, "409 Conflict", "The board is already starting a firmware.");
    md::requestStart(name);
    return ok(req, "Starting on the board.");
}

static esp_err_t hWifi(httpd_req_t* req) {
    std::string body;
    if (!readBody(req, body, 512)) return fail(req, "400 Bad Request", "Too long.");
    std::map<std::string, std::string> f;
    parseForm(body, f);
    std::string ssid = f["ssid"], pass = f["pass"];
    if (ssid.size() > 32) return fail(req, "400 Bad Request", "The network name is 32 characters at most.");
    if (!pass.empty() && (pass.size() < 8 || pass.size() > 63)) return fail(req, "400 Bad Request", "A Wi-Fi password has 8 to 63 characters.");
    esp_err_t r = ok(req, ssid.empty() ? "Hotspot only from now on." : "Joining \"" + ssid + "\". The board's address there is shown on its screen.");
    net_set_home(ssid, pass);
    return r;
}

void web_start() {
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 8192;
    cfg.max_uri_handlers = 16;
    cfg.recv_wait_timeout = 30;                           // card writes can pause an upload
    cfg.lru_purge_enable = true;
    httpd_handle_t srv = nullptr;
    if (httpd_start(&srv, &cfg) != ESP_OK) { ESP_LOGE(TAG, "web server did not start"); return; }
    static const httpd_uri_t uris[] = {
        {"/", HTTP_GET, hIndex, nullptr},
        {"/fwcheck.js", HTTP_GET, hJs, nullptr},
        {"/font.ttf", HTTP_GET, hFont, nullptr},
        {"/log.txt", HTTP_GET, hLog, nullptr},
        {"/api/status", HTTP_GET, hStatus, nullptr},
        {"/api/state", HTTP_GET, hState, nullptr},
        {"/api/upload", HTTP_POST, hUpload, nullptr},
        {"/api/name", HTTP_POST, hName, nullptr},
        {"/api/delete", HTTP_POST, hDelete, nullptr},
        {"/api/start", HTTP_POST, hStart, nullptr},
        {"/api/wifi", HTTP_POST, hWifi, nullptr},
    };
    for (auto& u : uris) httpd_register_uri_handler(srv, &u);
    ESP_LOGI(TAG, "web page started");
}
