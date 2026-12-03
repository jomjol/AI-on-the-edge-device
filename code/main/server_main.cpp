#include "server_main.h"

#include <string>

#include "server_help.h"
#include "ClassLogFile.h"

#include "time_sntp.h"

#include "connect_wlan.h"
#include "read_wlanini.h"

#include "version.h"

#include "esp_wifi.h"
#include <netdb.h>

#include "MainFlowControl.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "basic_auth.h"
#include "esp_chip_info.h"

#include <stdio.h>
#include <cstring>

#include "Helper.h"

httpd_handle_t server = NULL;   
std::string starttime = "";

static const char *TAG = "MAIN SERVER";

// Measure the complete handler lifetime, including response transmission.
// Only report slow requests to keep diagnostic logging overhead low.
class HttpHandlerTiming
{
public:
    explicit HttpHandlerTiming(const char *uri)
        : requestUri(uri), startUs(esp_timer_get_time())
    {
    }

    ~HttpHandlerTiming()
    {
        const int64_t elapsedUs = esp_timer_get_time() - startUs;
        if (elapsedUs >= 250000)
        {
            LogFile.WriteToFile(ESP_LOG_WARN, TAG,
                                std::string("Slow HTTP handler: ") + requestUri + " took " +
                                std::to_string((long long)(elapsedUs / 1000)) + " ms");
        }
    }

private:
    const char *requestUri;
    int64_t startUs;
};

// Writes JSON in small chunks so a complete response buffer is never allocated.
class JsonChunkWriter
{
public:
    explicit JsonChunkWriter(httpd_req_t *request)
        : req(request), used(0), error(ESP_OK)
    {
    }

    void appendLiteral(const char *text)
    {
        if (error != ESP_OK || text == nullptr)
        {
            return;
        }

        appendBytes(text, strlen(text));
    }

    void appendStringField(const char *key, const char *value, bool &firstField)
    {
        appendFieldPrefix(key, firstField);
        appendLiteral("\"");
        appendEscapedString(value);
        appendLiteral("\"");
    }

    void appendNumberField(const char *key, unsigned long long value, bool &firstField)
    {
        appendFieldPrefix(key, firstField);
        appendUnsignedDecimal(value);
    }

    void appendUnsignedStringField(const char *key, unsigned long long value, bool &firstField)
    {
        appendFieldPrefix(key, firstField);
        appendLiteral("\"");
        appendUnsignedDecimal(value);
        appendLiteral("\"");
    }

    void appendNullField(const char *key, bool &firstField)
    {
        appendFieldPrefix(key, firstField);
        appendLiteral("null");
    }

    esp_err_t finish()
    {
        if (error != ESP_OK)
        {
            return error;
        }

        flush();
        if (error != ESP_OK)
        {
            return error;
        }

        return httpd_resp_send_chunk(req, nullptr, 0);
    }

private:
    static constexpr size_t BUFFER_SIZE = 128;

    httpd_req_t *req;
    char buffer[BUFFER_SIZE];
    size_t used;
    esp_err_t error;

    void flush()
    {
        if (error != ESP_OK || used == 0)
        {
            return;
        }

        error = httpd_resp_send_chunk(req, buffer, used);
        used = 0;
    }

    void appendBytes(const char *data, size_t length)
    {
        if (error != ESP_OK)
        {
            return;
        }

        while (length > 0 && error == ESP_OK)
        {
            const size_t available = BUFFER_SIZE - used;
            const size_t copyLength = (length < available) ? length : available;

            memcpy(buffer + used, data, copyLength);
            used += copyLength;
            data += copyLength;
            length -= copyLength;

            if (used == BUFFER_SIZE)
            {
                flush();
            }
        }
    }

    // Avoid printf's optional long-long format support in the ESP-IDF minimal libc.
    void appendUnsignedDecimal(unsigned long long value)
    {
        char digits[20];
        size_t length = 0;
        do
        {
            digits[length++] = static_cast<char>('0' + (value % 10));
            value /= 10;
        } while (value != 0 && length < sizeof(digits));

        while (length > 0 && error == ESP_OK)
        {
            const char digit = digits[--length];
            appendBytes(&digit, 1);
        }
    }

    void appendEscapedString(const char *value)
    {
        if (error != ESP_OK) return;
        if (value == nullptr) value = "";

        const unsigned char *cursor =
            reinterpret_cast<const unsigned char *>(value);
        while (*cursor != '\0' && error == ESP_OK)
        {
            char escaped[7];
            size_t escapedLength = 1;
            switch (*cursor)
            {
            case '"': escaped[0] = '\\'; escaped[1] = '"'; escapedLength = 2; break;
            case '\\': escaped[0] = '\\'; escaped[1] = '\\'; escapedLength = 2; break;
            case '\b': escaped[0] = '\\'; escaped[1] = 'b'; escapedLength = 2; break;
            case '\f': escaped[0] = '\\'; escaped[1] = 'f'; escapedLength = 2; break;
            case '\n': escaped[0] = '\\'; escaped[1] = 'n'; escapedLength = 2; break;
            case '\r': escaped[0] = '\\'; escaped[1] = 'r'; escapedLength = 2; break;
            case '\t': escaped[0] = '\\'; escaped[1] = 't'; escapedLength = 2; break;
            default:
                if (*cursor < 0x20)
                {
                    const int length = snprintf(escaped, sizeof(escaped), "\\u%04x", *cursor);
                    if (length != 6) { error = ESP_FAIL; return; }
                    escapedLength = 6;
                }
                else if (*cursor < 0x80)
                {
                    escaped[0] = static_cast<char>(*cursor);
                }
                else
                {
                    // Preserve valid UTF-8; replace malformed bytes so the JSON remains parseable.
                    const unsigned char b1 = cursor[1];
                    const unsigned char b2 = (b1 != 0) ? cursor[2] : 0;
                    const unsigned char b3 = (b2 != 0) ? cursor[3] : 0;
                    size_t n = 0;
                    if (*cursor >= 0xC2 && *cursor <= 0xDF && b1 >= 0x80 && b1 <= 0xBF) n = 2;
                    else if (*cursor == 0xE0 && b1 >= 0xA0 && b1 <= 0xBF && b2 >= 0x80 && b2 <= 0xBF) n = 3;
                    else if (((*cursor >= 0xE1 && *cursor <= 0xEC) || (*cursor >= 0xEE && *cursor <= 0xEF)) && b1 >= 0x80 && b1 <= 0xBF && b2 >= 0x80 && b2 <= 0xBF) n = 3;
                    else if (*cursor == 0xED && b1 >= 0x80 && b1 <= 0x9F && b2 >= 0x80 && b2 <= 0xBF) n = 3;
                    else if (*cursor == 0xF0 && b1 >= 0x90 && b1 <= 0xBF && b2 >= 0x80 && b2 <= 0xBF && b3 >= 0x80 && b3 <= 0xBF) n = 4;
                    else if (*cursor >= 0xF1 && *cursor <= 0xF3 && b1 >= 0x80 && b1 <= 0xBF && b2 >= 0x80 && b2 <= 0xBF && b3 >= 0x80 && b3 <= 0xBF) n = 4;
                    else if (*cursor == 0xF4 && b1 >= 0x80 && b1 <= 0x8F && b2 >= 0x80 && b2 <= 0xBF && b3 >= 0x80 && b3 <= 0xBF) n = 4;
                    if (n != 0)
                    {
                        appendBytes(reinterpret_cast<const char *>(cursor), n);
                        cursor += n;
                        continue;
                    }
                    appendLiteral("\\ufffd");
                    ++cursor;
                    continue;
                }
                break;
            }
            appendBytes(escaped, escapedLength);
            ++cursor;
        }
    }

    void appendFieldPrefix(const char *key, bool &firstField)
    {
        if (error != ESP_OK)
        {
            return;
        }

        if (!firstField)
        {
            appendLiteral(",");
        }
        firstField = false;

        appendLiteral("\"");
        appendEscapedString(key);
        appendLiteral("\":");
    }
};



/* An HTTP GET handler */
esp_err_t info_get_handler(httpd_req_t *req)
{
    HttpHandlerTiming timing(req->uri);

#ifdef DEBUG_DETAIL_ON      
    LogFile.WriteHeapInfo("info_get_handler - Start");    
#endif

    LogFile.WriteToFile(ESP_LOG_DEBUG, TAG, "info_get_handler");    
    char _query[200];
    char _valuechar[30];    
    std::string _task;

    if (httpd_req_get_url_query_str(req, _query, 200) != ESP_OK)
    {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "invalid query string");
    }

    ESP_LOGD(TAG, "Query: %s", _query);

    if (httpd_query_key_value(_query, "type", _valuechar, 30) != ESP_OK)
    {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "missing or invalid 'type' query parameter (too long value?)");
    }

    ESP_LOGD(TAG, "type is found: %s", _valuechar);
    _task = std::string(_valuechar);

    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");

    if (_task.compare("GitBranch") == 0)
    {
        httpd_resp_sendstr(req, libfive_git_branch());
        return ESP_OK;        
    }
    else if (_task.compare("GitTag") == 0)
    {
        httpd_resp_sendstr(req, libfive_git_version());
        return ESP_OK;        
    }
    else if (_task.compare("GitRevision") == 0)
    {
        httpd_resp_sendstr(req, libfive_git_revision());
        return ESP_OK;        
    }
    else if (_task.compare("BuildTime") == 0)
    {
        httpd_resp_sendstr(req, build_time());
        return ESP_OK;        
    }
    else if (_task.compare("FirmwareVersion") == 0)
    {
        httpd_resp_sendstr(req, getFwVersion().c_str());
        return ESP_OK;        
    }
    else if (_task.compare("HTMLVersion") == 0)
    {
        httpd_resp_sendstr(req, getHTMLversion().c_str());
        return ESP_OK;        
    }
    else if (_task.compare("Hostname") == 0)
    {
        std::string zw;
        zw = std::string(wlan_config.hostname);
        httpd_resp_sendstr(req, zw.c_str());
        return ESP_OK;        
    }
    else if (_task.compare("IP") == 0)
    {
        std::string *zw;
        zw = getIPAddress();
        httpd_resp_sendstr(req, zw->c_str());
        return ESP_OK;        
    }
    else if (_task.compare("SSID") == 0)
    {
        std::string *zw;
        zw = getSSID();
        httpd_resp_sendstr(req, zw->c_str());
        return ESP_OK;        
    }
    else if (_task.compare("FlowStatus") == 0)
    {
        std::string zw;
        zw = std::string("FlowStatus");
        httpd_resp_sendstr(req, zw.c_str());
        return ESP_OK;        
    }
    else if (_task.compare("Round") == 0)
    {
        char formated[10] = "";    
        snprintf(formated, sizeof(formated), "%d", getCountFlowRounds());
        httpd_resp_sendstr(req, formated);
        return ESP_OK;        
    }
    else if (_task.compare("SDCardPartitionSize") == 0)
    {
        std::string zw;
        zw = getSDCardPartitionSize();
        httpd_resp_sendstr(req, zw.c_str());
        return ESP_OK;        
    }
    else if (_task.compare("SDCardFreePartitionSpace") == 0)
    {
        std::string zw;
        zw = getSDCardFreePartitionSpace();
        httpd_resp_sendstr(req, zw.c_str());
        return ESP_OK;        
    }
    else if (_task.compare("SDCardPartitionAllocationSize") == 0)
    {
        std::string zw;
        zw = getSDCardPartitionAllocationSize();
        httpd_resp_sendstr(req, zw.c_str());
        return ESP_OK;        
    }
    else if (_task.compare("SDCardManufacturer") == 0)
    {
        std::string zw;
        zw = getSDCardManufacturer(); 
        httpd_resp_sendstr(req, zw.c_str());
        return ESP_OK;        
    }
    else if (_task.compare("SDCardName") == 0)
    {
        std::string zw;
        zw = getSDCardName(); 
        httpd_resp_sendstr(req, zw.c_str());
        return ESP_OK;        
    }
    else if (_task.compare("SDCardCapacity") == 0)
    {
        std::string zw;
        zw = getSDCardCapacity();
        httpd_resp_sendstr(req, zw.c_str());
        return ESP_OK;        
    }
    else if (_task.compare("SDCardSectorSize") == 0)
    {
        std::string zw;
        zw = getSDCardSectorSize();
        httpd_resp_sendstr(req, zw.c_str());
        return ESP_OK;        
    }
    else if (_task.compare("ChipCores") == 0)
    {
        esp_chip_info_t chipInfo;
        esp_chip_info(&chipInfo);
        httpd_resp_sendstr(req, to_string(chipInfo.cores).c_str());
        return ESP_OK;        
    }
    else if (_task.compare("ChipRevision") == 0)
    {
        esp_chip_info_t chipInfo;
        esp_chip_info(&chipInfo);
        httpd_resp_sendstr(req, to_string(chipInfo.revision).c_str());
        return ESP_OK;        
    }
    else if (_task.compare("ChipFeatures") == 0)
    {
        esp_chip_info_t chipInfo;
        esp_chip_info(&chipInfo);
        httpd_resp_sendstr(req, to_string(chipInfo.features).c_str());
        return ESP_OK;      
    }
    else
    {
        char formatted[256];
        snprintf(formatted, sizeof(formatted), "Unknown value for parameter info 'type': '%s'\n", _task.c_str());
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, formatted);
    }

    return ESP_OK;
}


esp_err_t starttime_get_handler(httpd_req_t *req)
{
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    
    httpd_resp_send(req, starttime.c_str(), starttime.length()); 

    return ESP_OK;
}


static esp_err_t hello_main_handler_worker(httpd_req_t *req)
{
#ifdef DEBUG_DETAIL_ON      
    LogFile.WriteHeapInfo("hello_main_handler - Start");
#endif

    char filepath[50];
    ESP_LOGD(TAG, "uri: %s\n", req->uri);
    int _pos;
    esp_err_t res;

    char *base_path = (char*) req->user_ctx;
    std::string filetosend(base_path);

    const char *filename = get_path_from_uri(filepath, base_path,
                                             req->uri - 1, sizeof(filepath));    
    ESP_LOGD(TAG, "1 uri: %s, filename: %s, filepath: %s", req->uri, filename, filepath);

    if ((strcmp(req->uri, "/") == 0))
    {
        {
            filetosend = filetosend + "/html/index.html";
        }
    }
    else
    {
        filetosend = filetosend + "/html" + std::string(req->uri);
        _pos = filetosend.find("?");
        if (_pos > -1){
            filetosend = filetosend.substr(0, _pos);
        }
    }

    if (filetosend == "/sdcard/html/index.html") {
        if (isSetSystemStatusFlag(SYSTEM_STATUS_PSRAM_BAD) || // Initialization failed with crritical errors!
            isSetSystemStatusFlag(SYSTEM_STATUS_CAM_BAD) ||
            isSetSystemStatusFlag(SYSTEM_STATUS_SDCARD_CHECK_BAD) ||
            isSetSystemStatusFlag(SYSTEM_STATUS_FOLDER_CHECK_BAD)) 
        {
            LogFile.WriteToFile(ESP_LOG_ERROR, TAG, "We have a critical error, not serving main page!");

            char buf[20];
            std::string message = "<h1>AI on the Edge Device</h1><b>We have one or more critical errors:</b><br>";

            for (int i = 0; i < 32; i++) {
                if (isSetSystemStatusFlag((SystemStatusFlag_t)(1<<i))) {
                    snprintf(buf, sizeof(buf), "0x%08X", 1<<i);
                    message += std::string(buf) + "<br>";
                }
            }

            message += "<br>Please check logs with log viewer and/or <a href=\"https://jomjol.github.io/AI-on-the-edge-device-docs/Error-Codes\" target=_blank>jomjol.github.io/AI-on-the-edge-device-docs/Error-Codes</a> for more information!";
            message += "<br><br><button onclick=\"window.location.href='/reboot';\">Reboot</button>";
            message += "&nbsp;<button onclick=\"window.open('/ota_page.html');\">OTA Update</button>";
            message += "&nbsp;<button onclick=\"window.open('/log.html');\">Log Viewer</button>";
            message += "&nbsp;<button onclick=\"window.open('/info.html');\">Show System Info</button>";
            httpd_resp_send(req, message.c_str(), message.length());
            return ESP_OK;
        }
        else if (isSetupModusActive()) {
            ESP_LOGD(TAG, "System is in setup mode --> index.html --> setup.html");
            filetosend = "/sdcard/html/setup.html";
        }
    }

    ESP_LOGD(TAG, "Filename: %s", filename);
    
    ESP_LOGD(TAG, "File requested: %s", filetosend.c_str());

    if (!filename) {
        ESP_LOGE(TAG, "Filename is too long");
        /* Respond with 414 Error */
        httpd_resp_send_err(req, HTTPD_414_URI_TOO_LONG, "Filename too long");
        return ESP_FAIL;
    }

    res = send_file(req, filetosend);   // send_file() already terminates the chunked response

    if (res != ESP_OK)
        return res;

    /* Respond with an empty chunk to signal HTTP response completion */
//    httpd_resp_sendstr(req, "");
//    httpd_resp_send_chunk(req, NULL, 0);

#ifdef DEBUG_DETAIL_ON      
    LogFile.WriteHeapInfo("hello_main_handler - Stop");   
#endif

    return ESP_OK;
}



esp_err_t hello_main_handler(httpd_req_t *req)
{
    return dispatch_http_request_async(req, hello_main_handler_worker, "static file");
}

esp_err_t img_tmp_handler(httpd_req_t *req)
{
    char filepath[50];
    ESP_LOGD(TAG, "uri: %s", req->uri);

    char *base_path = (char*) req->user_ctx;
    std::string filetosend(base_path);

    const char *filename = get_path_from_uri(filepath, base_path,
                                             req->uri  + sizeof("/img_tmp/") - 1, sizeof(filepath));    
    ESP_LOGD(TAG, "1 uri: %s, filename: %s, filepath: %s", req->uri, filename, filepath);

    filetosend = filetosend + "/img_tmp/" + std::string(filename);
    ESP_LOGD(TAG, "File to upload: %s", filetosend.c_str());

    // send_file() already terminates the chunked response
    return send_file(req, filetosend);
}


static esp_err_t raw_jpg_capture_worker(httpd_req_t *req)
{
    bool previewCapture = false;
    char query[64] = "";
    char preview[8] = "";
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK &&
        httpd_query_key_value(query, "preview", preview, sizeof(preview)) == ESP_OK)
    {
        previewCapture = (strcmp(preview, "1") == 0);
    }
    return GetRawJPG(req, previewCapture);
}

static esp_err_t img_tmp_virtual_handler_worker(httpd_req_t *req)
{
#ifdef DEBUG_DETAIL_ON
    LogFile.WriteHeapInfo("img_tmp_virtual_handler - Start");
#endif

    char filepath[50];
    ESP_LOGD(TAG, "uri: %s", req->uri);

    char *base_path = (char*) req->user_ctx;
    const char *filename = get_path_from_uri(filepath, base_path,
                                             req->uri + sizeof("/img_tmp/") - 1, sizeof(filepath));
    if (filename == NULL)
    {
        httpd_resp_send_err(req, HTTPD_414_URI_TOO_LONG, "Filename too long");
        return ESP_FAIL;
    }

    const std::string fileName(filename);
    ESP_LOGD(TAG, "File to upload: %s", fileName.c_str());

    // The raw camera path is dispatched separately to the serialized camera worker.
    if (fileName == "raw.jpg")
    {
        return ESP_FAIL;
    }

    // Serve alg.jpg, alg_roi.jpg or digit and analog ROIs.
    if (ESP_OK == GetJPG(fileName, req))
        return ESP_OK;

#ifdef DEBUG_DETAIL_ON
    LogFile.WriteHeapInfo("img_tmp_virtual_handler - Done");
#endif

    // File was not served already --> serve img_tmp file.
    return img_tmp_handler(req);
}

esp_err_t img_tmp_virtual_handler(httpd_req_t *req)
{
    char filepath[50];
    char *base_path = (char*) req->user_ctx;
    const char *filename = get_path_from_uri(filepath, base_path,
                                             req->uri + sizeof("/img_tmp/") - 1, sizeof(filepath));
    if (filename == NULL)
    {
        httpd_resp_send_err(req, HTTPD_414_URI_TOO_LONG, "Filename too long");
        return ESP_FAIL;
    }

    if (strcmp(filename, "raw.jpg") == 0)
    {
        return dispatch_camera_http_request_async(req, raw_jpg_capture_worker, "raw capture");
    }

    return dispatch_http_request_async(req, img_tmp_virtual_handler_worker, "image response");
}

esp_err_t sysinfo_handler(httpd_req_t *req)
{
    // Take one snapshot of resource and card information for this response.
    const ESPHeapStats heap = getESPHeapStats();
    const SDCardDetails sdCard = getSDCardDetails();

    esp_chip_info_t chipInfo = {};
    esp_chip_info(&chipInfo);

    const std::string *hostnameValue = getHostname();
    const std::string *ipAddressValue = getIPAddress();
    const std::string *ssidValue = getSSID();

    const std::string hostname = hostnameValue ? *hostnameValue : std::string();
    const std::string ipAddress = ipAddressValue ? *ipAddressValue : std::string();
    const std::string ssid = ssidValue ? *ssidValue : std::string();
    const std::string uptime = getFormatedUptime(false);

    char cpuTemperature[16];
    snprintf(cpuTemperature, sizeof(cpuTemperature), "%d", (int)temperatureRead());

    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    httpd_resp_set_type(req, "application/json");

    JsonChunkWriter json(req);
    json.appendLiteral("[{");
    bool firstField = true;

    // Keep the original /sysinfo fields and their string types for existing clients.
    json.appendStringField("firmware", libfive_git_version(), firstField);
    json.appendStringField("firmwareVersion", getFwVersion().c_str(), firstField);
    json.appendStringField("htmlVersion", getHTMLversion().c_str(), firstField);
    json.appendStringField("buildtime", build_time(), firstField);
    json.appendStringField("gitbranch", libfive_git_branch(), firstField);
    json.appendStringField("gittag", libfive_git_version(), firstField);
    json.appendStringField("gitrevision", libfive_git_revision(), firstField);
    json.appendStringField("html", getHTMLversion().c_str(), firstField);
    json.appendStringField("cputemp", cpuTemperature, firstField);
    json.appendStringField("hostname", hostname.c_str(), firstField);
    json.appendStringField("IPv4", ipAddress.c_str(), firstField);
    json.appendUnsignedStringField("freeHeapMem", heap.totalFree, firstField);

    // Additional fields consumed by info.html.
    json.appendStringField("starttime", starttime.c_str(), firstField);
    json.appendStringField("uptime", uptime.c_str(), firstField);
    json.appendStringField("SSID", ssid.c_str(), firstField);

    json.appendNumberField("chipCores", chipInfo.cores, firstField);
    json.appendNumberField("chipRevision", chipInfo.revision, firstField);
    json.appendNumberField("chipFeatures", chipInfo.features, firstField);

    if (sdCard.cardAvailable)
    {
        json.appendStringField("sdCardManufacturer", sdCard.manufacturer.c_str(), firstField);
        json.appendStringField("sdCardName", sdCard.name.c_str(), firstField);
        json.appendStringField("sdCardCapacity", sdCard.capacityMB.c_str(), firstField);
        json.appendStringField("sdCardSectorSize", sdCard.sectorSizeBytes.c_str(), firstField);
    }
    else
    {
        json.appendNullField("sdCardManufacturer", firstField);
        json.appendNullField("sdCardName", firstField);
        json.appendNullField("sdCardCapacity", firstField);
        json.appendNullField("sdCardSectorSize", firstField);
    }

    if (sdCard.partitionAvailable)
    {
        json.appendStringField("sdCardPartitionSize", sdCard.partitionSizeMB.c_str(), firstField);
        json.appendStringField("sdCardFreePartitionSpace", sdCard.partitionFreeMB.c_str(), firstField);
        json.appendStringField("sdCardPartitionAllocationSize",
                               sdCard.partitionAllocationSizeBytes.c_str(), firstField);
    }
    else
    {
        json.appendNullField("sdCardPartitionSize", firstField);
        json.appendNullField("sdCardFreePartitionSpace", firstField);
        json.appendNullField("sdCardPartitionAllocationSize", firstField);
    }

    json.appendNumberField("RAMTotalFree", heap.totalFree, firstField);
    json.appendNumberField("ExtRAMFree", heap.externalFree, firstField);
    json.appendNumberField("ExtRAMLargestFree", heap.externalLargestFreeBlock, firstField);
    json.appendNumberField("ExtRAMMinFree", heap.externalMinFree, firstField);
    json.appendNumberField("IntRAMFree", heap.internalFree, firstField);
    json.appendNumberField("IntRAMLargestFree", heap.internalLargestFreeBlock, firstField);
    json.appendNumberField("IntRAMMinFree", heap.internalMinFree, firstField);

    json.appendLiteral("}]");
    return json.finish();
}

void register_server_main_uri(httpd_handle_t server, const char *base_path)
{
    httpd_uri_t info_get_handle = {
        .uri       = "/info",  // Match all URIs of type /path/to/file
        .method    = HTTP_GET,
        .handler = APPLY_BASIC_AUTH_FILTER(info_get_handler),
        .user_ctx  = (void*) base_path    // Pass server data as context
    };
    httpd_register_uri_handler(server, &info_get_handle);

    httpd_uri_t sysinfo_handle = {
        .uri       = "/sysinfo",  // Match all URIs of type /path/to/file
        .method    = HTTP_GET,
        .handler = APPLY_BASIC_AUTH_FILTER(sysinfo_handler),
        .user_ctx  = (void*) base_path    // Pass server data as context
    };
    httpd_register_uri_handler(server, &sysinfo_handle);

    httpd_uri_t starttime_tmp_handle = {
        .uri       = "/starttime",  // Match all URIs of type /path/to/file
        .method    = HTTP_GET,
        .handler = APPLY_BASIC_AUTH_FILTER(starttime_get_handler),
        .user_ctx  = NULL    // Pass server data as context
    };
    httpd_register_uri_handler(server, &starttime_tmp_handle);

    httpd_uri_t img_tmp_handle = {
        .uri       = "/img_tmp/*",  // Match all URIs of type /path/to/file
        .method    = HTTP_GET,
        .handler = APPLY_BASIC_AUTH_FILTER(img_tmp_virtual_handler),
        .user_ctx  = (void*) base_path    // Pass server data as context
    };
    httpd_register_uri_handler(server, &img_tmp_handle);

    httpd_uri_t main_rest_handle = {
        .uri       = "/*",  // Match all URIs of type /path/to/file
        .method    = HTTP_GET,
        .handler = APPLY_BASIC_AUTH_FILTER(hello_main_handler),
        .user_ctx  = (void*) base_path    // Pass server data as context
    };
    httpd_register_uri_handler(server, &main_rest_handle);

}


httpd_handle_t start_webserver(void)
{
    httpd_handle_t server = NULL;
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();

    config.task_priority = tskIDLE_PRIORITY + 5; // Tested: higher server priority improves Web-UI responsiveness under load
    config.stack_size = 8 * 2048; // 16 KB; tested with image and OTA requests
    config.core_id = 1; // previously -> 2023-01-02: 0, 2022-12-11: tskNO_AFFINITY;
    config.server_port = 80;
    config.ctrl_port = 32768;
    config.max_open_sockets = 5; // Conservative HTTP client limit; lwIP socket pool configured separately
    config.max_uri_handlers = 37; // Make sure this fits all URI handlers. Memory usage in bytes: 6*max_uri_handlers
    config.max_resp_headers = 8;                        
    config.backlog_conn = 5;                        
    config.lru_purge_enable = true; // this cuts old connections if new ones are needed.               
    config.recv_wait_timeout = 5; // default: 5 20210924 --> previously 30              
    config.send_wait_timeout = 5; // default: 5 20210924 --> previously 30                    
    config.global_user_ctx = NULL;                        
    config.global_user_ctx_free_fn = NULL;                
    config.global_transport_ctx = NULL;                   
    config.global_transport_ctx_free_fn = NULL;           
    config.open_fn = NULL;                                
    config.close_fn = NULL;     
//    config.uri_match_fn = NULL;                            
    config.uri_match_fn = httpd_uri_match_wildcard;

    starttime = getCurrentTimeString("%Y%m%d-%H%M%S");

    // Start the httpd server
    ESP_LOGI(TAG, "Starting server on port: '%d'", config.server_port);
    if (httpd_start(&server, &config) == ESP_OK) {
        // Set URI handlers
        ESP_LOGI(TAG, "Registering URI handlers");
        return server;
    }

    ESP_LOGI(TAG, "Error starting server!");
    return NULL;
}


void stop_webserver(httpd_handle_t server)
{
    httpd_stop(server);
}


void disconnect_handler(void* arg, esp_event_base_t event_base, 
                               int32_t event_id, void* event_data)
{
    httpd_handle_t* server = (httpd_handle_t*) arg;
    if (*server) {
        ESP_LOGI(TAG, "Stopping webserver");
        stop_webserver(*server);
        *server = NULL;
    }
}


void connect_handler(void* arg, esp_event_base_t event_base, 
                            int32_t event_id, void* event_data)
{
    httpd_handle_t* server = (httpd_handle_t*) arg;
    if (*server == NULL) {
        ESP_LOGI(TAG, "Starting webserver");
        *server = start_webserver();
    }
}
