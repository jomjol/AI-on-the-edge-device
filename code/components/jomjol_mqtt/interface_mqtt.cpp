#ifdef ENABLE_MQTT
#include "interface_mqtt.h"

#include "esp_log.h"
#include "esp_timer.h"
#include "connect_wlan.h"
#include "mqtt_client.h"
#include "ClassLogFile.h"
#include "MainFlowControl.h"
#include "cJSON.h"
#include "../../include/defines.h"
#include <mutex>
#include <new>
#include <utility>

static const char *TAG = "MQTT IF";

std::map<std::string, std::function<void()>>* connectFunktionMap = NULL;
std::map<std::string, std::function<bool(std::string, char*, int)>>* subscribeFunktionMap = NULL;
static std::mutex connectFunctionMutex;
static std::mutex subscribeFunctionMutex;
// Serialize the outbox-size check and enqueue operation across application tasks.
static std::mutex mqttPublishMutex;

// Keep the MQTT outbox bounded so a slow or unavailable broker cannot consume
// an unbounded amount of internal heap. QoS acknowledgements release entries.
static constexpr size_t MQTT_MAX_OUTBOX_BYTES = 12 * 1024;
static constexpr size_t MQTT_OUTBOX_ENTRY_OVERHEAD = 64;

int failedOnRound = -1;
int MQTTReconnectCnt = 0;
 
esp_mqtt_event_id_t esp_mqtt_ID = MQTT_EVENT_ANY;
// ESP_EVENT_ANY_ID

bool mqtt_enabled = false;
bool mqtt_configOK = false;
bool mqtt_initialized = false;
bool mqtt_connected = false;

esp_mqtt_client_handle_t client = NULL;
std::string uri, client_id, lwt_topic, lwt_connected, lwt_disconnected, user, password, maintopic, domoticz_in_topic;
std::string caCert, clientCert, clientKey;
bool validateServerCert = true;
int keepalive;
bool SetRetainFlag;
void (*callbackOnConnected)(std::string, bool) = NULL;

bool MQTTPublish(std::string _key, std::string _content, int qos, bool retained_flag)
{
    if (!mqtt_enabled) {
        return false;
    }

    if (failedOnRound == getCountFlowRounds()) {
        return true; // A previous queue failure already stopped MQTT publishing for this round.
    }

#ifdef DEBUG_DETAIL_ON
    LogFile.WriteHeapInfo("MQTT Publish");
#endif

    MQTT_Init(); // Re-Init client if not initialized yet/anymore

    if (!mqtt_initialized || !mqtt_connected || client == NULL) {
        LogFile.WriteToFile(ESP_LOG_DEBUG, TAG, "Publish skipped. Client not initialized or not connected. (topic: " + _key + ")");
        return false;
    }

    // esp_mqtt_client_enqueue() only adds the message to the outbox. The MQTT task
    // performs the network operation, keeping socket waits out of the calling task.
    // Serialize the size check with enqueue so concurrent publishers respect the cap.
    std::lock_guard<std::mutex> publishLock(mqttPublishMutex);

    const int outboxSize = esp_mqtt_client_get_outbox_size(client);
    const size_t estimatedEntrySize = _key.length() + _content.length() + MQTT_OUTBOX_ENTRY_OVERHEAD;
    if (outboxSize < 0 ||
        static_cast<size_t>(outboxSize) + estimatedEntrySize > MQTT_MAX_OUTBOX_BYTES) {
        failedOnRound = getCountFlowRounds();
        LogFile.WriteToFile(ESP_LOG_WARN, TAG,
                            "MQTT outbox limit reached (" + std::to_string(outboxSize) +
                            " bytes); skipping further MQTT messages in this round");
        return false;
    }

    const int64_t enqueueStartUs = esp_timer_get_time();
    const int msg_id = esp_mqtt_client_enqueue(client, _key.c_str(), _content.c_str(), 0, qos, retained_flag, true);
    const int64_t enqueueDurationUs = esp_timer_get_time() - enqueueStartUs;

    if (msg_id < 0) {
        failedOnRound = getCountFlowRounds();
        LogFile.WriteToFile(ESP_LOG_WARN, TAG,
                            "Failed to enqueue MQTT topic '" + _key +
                            "' (outbox=" + std::to_string(outboxSize) + " bytes); skipping further MQTT messages in this round");
        return false;
    }

    // Log only unusually slow enqueue operations. Normal publishes should not
    // generate an additional SD-card write just for timing instrumentation.
    if (enqueueDurationUs >= 10000) {
        LogFile.WriteToFile(ESP_LOG_WARN, TAG,
                            "MQTT enqueue for topic '" + _key + "' took " +
                            std::to_string(enqueueDurationUs / 1000) + " ms (outbox=" +
                            std::to_string(outboxSize) + " bytes)");
    }

    if (_content.length() > 80) {
        _content.resize(80);
        _content.append("..");
    }

    LogFile.WriteToFile(ESP_LOG_DEBUG, TAG, "Queued topic: " + _key + ", content: " + _content);
    return true;
}

static esp_err_t mqtt_event_handler_cb(esp_mqtt_event_handle_t event) {
    std::string topic = "";
    switch (event->event_id) {
        case MQTT_EVENT_BEFORE_CONNECT:
            mqtt_initialized = true;
            break;
        
        case MQTT_EVENT_CONNECTED:
            MQTTReconnectCnt = 0;
            mqtt_initialized = true;
            mqtt_connected = true;
            MQTTconnected();
            break;
        
        case MQTT_EVENT_DISCONNECTED:
            mqtt_connected = false;
            MQTTReconnectCnt++;
            LogFile.WriteToFile(ESP_LOG_WARN, TAG, "Disconnected, trying to reconnect");

            if (MQTTReconnectCnt >= 5) {
                MQTTReconnectCnt = 0;
                LogFile.WriteToFile(ESP_LOG_ERROR, TAG, "Disconnected, multiple reconnect attempts failed, still retrying...");
            }
            break;
        
        case MQTT_EVENT_SUBSCRIBED:
            ESP_LOGD(TAG, "MQTT_EVENT_SUBSCRIBED, msg_id=%d", event->msg_id);
            break;
        
        case MQTT_EVENT_UNSUBSCRIBED:
            ESP_LOGD(TAG, "MQTT_EVENT_UNSUBSCRIBED, msg_id=%d", event->msg_id);
            break;
        
        case MQTT_EVENT_PUBLISHED:
            ESP_LOGD(TAG, "MQTT_EVENT_PUBLISHED, msg_id=%d", event->msg_id);
            break;
        
        case MQTT_EVENT_DATA:
            ESP_LOGD(TAG, "MQTT_EVENT_DATA");
            ESP_LOGD(TAG, "TOPIC=%.*s", event->topic_len, event->topic);
            ESP_LOGD(TAG, "DATA=%.*s", event->data_len, event->data);
            topic.assign(event->topic, event->topic_len);
            {
                // Keep callback targets alive until invocation finishes. Unregister waits for this lock.
                std::lock_guard<std::mutex> lock(subscribeFunctionMutex);
                if (subscribeFunktionMap != NULL) {
                    const auto handler = subscribeFunktionMap->find(topic);
                    if (handler != subscribeFunktionMap->end()) {
                        ESP_LOGD(TAG, "call subcribe function for topic %s", topic.c_str());
                        handler->second(topic, event->data, event->data_len);
                    }
                } else {
                    ESP_LOGW(TAG, "no handler available\r\n");
                }
            }
            break;
        
        case MQTT_EVENT_ERROR:
            // http://docs.oasis-open.org/mqtt/mqtt/v3.1.1/os/mqtt-v3.1.1-os.html#_Toc398718033 --> chapter 3.2.2.3 

            // The server does not support the level of the MQTT protocol requested by the client
            // NOTE: Only protocol 3.1.1 is supported (refer to setting in sdkconfig)
            if (event->error_handle->connect_return_code == MQTT_CONNECTION_REFUSE_PROTOCOL) {
                LogFile.WriteToFile(ESP_LOG_ERROR, TAG, "Connection refused, unacceptable protocol version (0x01)");  
            }
            // The client identifier is correct UTF-8 but not allowed by the server
            // e.g. clientID empty (cannot be the case -> default set in firmware)
            else if (event->error_handle->connect_return_code == MQTT_CONNECTION_REFUSE_ID_REJECTED) {
                LogFile.WriteToFile(ESP_LOG_ERROR, TAG, "Connection refused, identifier rejected (0x02)");
            }
            // The network connection has been made but the MQTT service is unavailable
            else if (event->error_handle->connect_return_code == MQTT_CONNECTION_REFUSE_SERVER_UNAVAILABLE) {
                LogFile.WriteToFile(ESP_LOG_ERROR, TAG, "Connection refused, Server unavailable (0x03)");
            }
            // The data in the user name or password is malformed
            else if (event->error_handle->connect_return_code == MQTT_CONNECTION_REFUSE_BAD_USERNAME) {
                LogFile.WriteToFile(ESP_LOG_ERROR, TAG, "Connection refused, malformed data in username or password (0x04)");
            }
            // The client is not authorized to connect
            else if (event->error_handle->connect_return_code == MQTT_CONNECTION_REFUSE_NOT_AUTHORIZED) {
                LogFile.WriteToFile(ESP_LOG_ERROR, TAG, "Connection refused, not authorized. Check username/password (0x05)");
            }
            else {
                LogFile.WriteToFile(ESP_LOG_ERROR, TAG, "Other event id:" + event->error_handle->connect_return_code);
                ESP_LOGE(TAG, "Other event id:%d", event->error_handle->connect_return_code);
            }

            #ifdef DEBUG_DETAIL_ON 
                ESP_LOGD(TAG, "MQTT_EVENT_ERROR - esp_mqtt_error_codes:");
                ESP_LOGD(TAG, "error_type:%d", event->error_handle->error_type);
                ESP_LOGD(TAG, "connect_return_code:%d", event->error_handle->connect_return_code);
                ESP_LOGD(TAG, "esp_transport_sock_errno:%d", event->error_handle->esp_transport_sock_errno);
                ESP_LOGD(TAG, "esp_tls_last_esp_err:%d", event->error_handle->esp_tls_last_esp_err);
                ESP_LOGD(TAG, "esp_tls_stack_err:%d", event->error_handle->esp_tls_stack_err);
                ESP_LOGD(TAG, "esp_tls_cert_verify_flags:%d", event->error_handle->esp_tls_cert_verify_flags);
            #endif

            break;
        
        default:
            ESP_LOGD(TAG, "Other event id:%d", event->event_id);
            break;
    }
    return ESP_OK;
}

static void mqtt_event_handler(void *handler_args, esp_event_base_t base, int32_t event_id, void *event_data) {
    ESP_LOGD(TAG, "Event dispatched from event loop base=%s, event_id=%d", base, (int)event_id);
    mqtt_event_handler_cb((esp_mqtt_event_handle_t) event_data);
}

bool MQTT_Configure(std::string _mqttURI, std::string _clientid, std::string _user, std::string _password,
        std::string _maintopic, std::string _domoticz_in_topic, std::string _lwt, std::string _lwt_connected, std::string _lwt_disconnected,
        std::string _cacertfilename, bool _validateServerCert, std::string _clientcertfilename, std::string _clientkeyfilename, 
                    int _keepalive, bool _SetRetainFlag, void *_callbackOnConnected) {
    if ((_mqttURI.length() == 0) || (_maintopic.length() == 0) || (_clientid.length() == 0)) 
    {
        LogFile.WriteToFile(ESP_LOG_ERROR, TAG, "Init aborted! Config error (URI, MainTopic or ClientID missing)");
        return false;
    }

    uri = _mqttURI;
    client_id = _clientid;
    lwt_topic = _maintopic + "/" + _lwt;
    lwt_connected = _lwt_connected;
    lwt_disconnected = _lwt_disconnected;
    keepalive = _keepalive;
    SetRetainFlag = _SetRetainFlag;
    maintopic = _maintopic;
    domoticz_in_topic = _domoticz_in_topic;
    callbackOnConnected = ( void (*)(std::string, bool) )(_callbackOnConnected);

    if (_clientcertfilename.length() && _clientkeyfilename.length()) {
        std::ifstream cert_ifs(_clientcertfilename);
        if (cert_ifs.is_open()) {
            std::string cert_content((std::istreambuf_iterator<char>(cert_ifs)), (std::istreambuf_iterator<char>()));
            clientCert = cert_content;
            cert_ifs.close();
            LogFile.WriteToFile(ESP_LOG_INFO, TAG, "using clientCert: " + _clientcertfilename);
        }
        else {
            LogFile.WriteToFile(ESP_LOG_INFO, TAG, "could not open clientCert: " + _clientcertfilename);
        }

        std::ifstream key_ifs(_clientkeyfilename);
        if (key_ifs.is_open()) {
            std::string key_content((std::istreambuf_iterator<char>(key_ifs)), (std::istreambuf_iterator<char>()));
            clientKey = key_content;
            key_ifs.close();
            LogFile.WriteToFile(ESP_LOG_INFO, TAG, "using clientKey: " + _clientkeyfilename);
        }
        else {
            LogFile.WriteToFile(ESP_LOG_INFO, TAG, "could not open clientKey: " + _clientkeyfilename);
        }
    }

    if (_cacertfilename.length()) {
        std::ifstream ca_ifs(_cacertfilename);
        if (ca_ifs.is_open()) {
            std::string content((std::istreambuf_iterator<char>(ca_ifs)), (std::istreambuf_iterator<char>()));
            caCert = content;
            ca_ifs.close();
            LogFile.WriteToFile(ESP_LOG_INFO, TAG, "using caCert: " + _cacertfilename);
        }
        else {
            LogFile.WriteToFile(ESP_LOG_INFO, TAG, "could not open caCert: " + _cacertfilename);
        }
    }

    validateServerCert = _validateServerCert;

    if (_user.length() && _password.length()){
        user = _user;
        password = _password;
    }

    #ifdef __HIDE_PASSWORD
        LogFile.WriteToFile(ESP_LOG_DEBUG, TAG, "URI: " + uri + ", clientname: " + client_id + ", user: " + user + ", password: XXXXXXXX, maintopic: "
                            + maintopic + ", last-will-topic: " + lwt_topic + ", keepAlive: " + std::to_string(keepalive) + ", RetainFlag: " + std::to_string(SetRetainFlag)); 
    #else
        LogFile.WriteToFile(ESP_LOG_DEBUG, TAG, "URI: " + uri + ", clientname: " + client_id + ", user: " + user + ", password: " + password  + ", maintopic: "
                            + maintopic + ", last-will-topic: " + lwt_topic + ", keepAlive: " + std::to_string(keepalive)  + ", RetainFlag: " + std::to_string(SetRetainFlag)); 
     #endif

    mqtt_configOK = true;
    return true;
}

int MQTT_Init() { 
    if (mqtt_initialized) {
        return 0;
    }

    if (mqtt_configOK) {                           
        mqtt_enabled = true;
    } else {
        LogFile.WriteToFile(ESP_LOG_DEBUG, TAG, "Init called, but client is not yet configured.");
        return 0;
    }

    if (!getWIFIisConnected()) {
        LogFile.WriteToFile(ESP_LOG_DEBUG, TAG, "Init called, but WIFI is not yet connected.");
        return 0;
    }

    LogFile.WriteToFile(ESP_LOG_INFO, TAG, "Init");
    MQTTdestroy_client(false);

    esp_mqtt_client_config_t mqtt_cfg = { };

    mqtt_cfg.broker.address.uri = uri.c_str();
    mqtt_cfg.credentials.client_id = client_id.c_str();
    mqtt_cfg.network.disable_auto_reconnect = false;     // Reconnection routine active (Default: false)
    mqtt_cfg.network.reconnect_timeout_ms = 15000;       // Try to reconnect to broker (Default: 10000ms)
    mqtt_cfg.network.timeout_ms = 20000;                 // Network Timeout (Default: 10000ms)
    mqtt_cfg.session.message_retransmit_timeout = 3000;  // Time after message resent when broker not acknowledged (QoS1, QoS2)
    mqtt_cfg.session.last_will.topic = lwt_topic.c_str();
    mqtt_cfg.session.last_will.retain = 1;
    mqtt_cfg.session.last_will.msg = lwt_disconnected.c_str();
    mqtt_cfg.session.last_will.msg_len = (int)(lwt_disconnected.length());
    mqtt_cfg.session.keepalive = keepalive;
    mqtt_cfg.buffer.size = 2048;                         // size of MQTT send/receive buffer

    if (caCert.length()) {
        mqtt_cfg.broker.verification.certificate = caCert.c_str();
        mqtt_cfg.broker.verification.certificate_len = caCert.length() + 1;

        // Skip any validation of server certificate CN field, this reduces the
        // security of TLS and makes the *MQTT* client susceptible to MITM attacks
        mqtt_cfg.broker.verification.skip_cert_common_name_check = !validateServerCert;
    }

    if (clientCert.length() && clientKey.length()) {
        mqtt_cfg.credentials.authentication.certificate = clientCert.c_str();
        mqtt_cfg.credentials.authentication.certificate_len = clientCert.length() + 1;

        mqtt_cfg.credentials.authentication.key = clientKey.c_str();
        mqtt_cfg.credentials.authentication.key_len = clientKey.length() + 1;
    }

    if (user.length() && password.length()){
        mqtt_cfg.credentials.username = user.c_str();
        mqtt_cfg.credentials.authentication.password = password.c_str();
    }

    #ifdef DEBUG_DETAIL_ON  
        LogFile.WriteHeapInfo("MQTT Client Init");
    #endif

    client = esp_mqtt_client_init(&mqtt_cfg);
    if (client)
    {
        esp_err_t ret = esp_mqtt_client_register_event(client, esp_mqtt_ID, mqtt_event_handler, client);
        if (ret != ESP_OK)
        {
            LogFile.WriteToFile(ESP_LOG_ERROR, TAG, "Could not register event (ret=" + std::to_string(ret) + ")!");
            esp_mqtt_client_destroy(client);
            client = NULL;
            mqtt_connected = false;
            mqtt_initialized = false;
            return -1;
        }

        #ifdef DEBUG_DETAIL_ON  
            LogFile.WriteHeapInfo("MQTT Client Start");
        #endif
        ret = esp_mqtt_client_start(client);
        if (ret != ESP_OK)
        {
            LogFile.WriteToFile(ESP_LOG_ERROR, TAG, "Client start failed (retval=" + std::to_string(ret) + ")!");
            esp_mqtt_client_destroy(client);
            client = NULL;
            mqtt_connected = false;
            mqtt_initialized = false;
            return -1;
        }
        else {
            LogFile.WriteToFile(ESP_LOG_INFO, TAG, "Client started, waiting for established connection...");
            mqtt_initialized = true;
            return 1;
        }
    }
    else
    {
        LogFile.WriteToFile(ESP_LOG_ERROR, TAG, "Init failed, no handle created!");
        mqtt_initialized = false;
        return -1;
    }

}

void MQTTdestroy_client(bool _disable = false) {
    if (client) {
        if (mqtt_connected) {
            MQTTdestroySubscribeFunction();      
            esp_mqtt_client_disconnect(client);
            mqtt_connected = false;
        }
        esp_mqtt_client_stop(client);
        esp_mqtt_client_destroy(client);
        client = NULL;
        mqtt_initialized = false;
    }

    if (_disable) // Disable MQTT service, avoid restart with MQTTPublish
        mqtt_configOK = false;
}

bool getMQTTisEnabled() {
    return mqtt_enabled;
}

bool getMQTTisConnected() {
    return mqtt_connected;
}

bool mqtt_handler_flow_start(std::string _topic, char* _data, int _data_len) 
{
    ESP_LOGD(TAG, "Handler called: topic %s, data %.*s", _topic.c_str(), _data_len, _data);

    MQTTCtrlFlowStart(_topic);
    return ESP_OK;
}

bool mqtt_handler_set_prevalue(std::string _topic, char* _data, int _data_len) 
{
    //ESP_LOGD(TAG, "Handler called: topic %s, data %.*s", _topic.c_str(), _data_len, _data);
    //example: {"numbersname": "main", "value": 12345.1234567}

    if (_data != NULL && _data_len > 0) {
        // MQTT event payloads are length-delimited and are not guaranteed to be NUL-terminated.
        cJSON *jsonData = cJSON_ParseWithLength(_data, static_cast<size_t>(_data_len));
        if (jsonData == NULL) {
            LogFile.WriteToFile(ESP_LOG_WARN, TAG, "handler_set_prevalue: invalid JSON payload");
            return ESP_FAIL;
        }

        cJSON *numbersname = cJSON_GetObjectItemCaseSensitive(jsonData, "numbersname");
        cJSON *value = cJSON_GetObjectItemCaseSensitive(jsonData, "value");
        bool updateOkay = false;

        if (cJSON_IsString(numbersname) && numbersname->valuestring != NULL) {
            if (cJSON_IsNumber(value)) {
                LogFile.WriteToFile(ESP_LOG_DEBUG, TAG, "handler_set_prevalue called: numbersname: " + std::string(numbersname->valuestring) +
                                                         ", value: " + std::to_string(value->valuedouble));
                updateOkay = flowctrl.UpdatePrevalue(std::to_string(value->valuedouble),
                                                     std::string(numbersname->valuestring), true);
            } else {
                LogFile.WriteToFile(ESP_LOG_WARN, TAG, "handler_set_prevalue: value not a valid number (\"value\": 12345.12345)");
            }
        } else {
            LogFile.WriteToFile(ESP_LOG_WARN, TAG, "handler_set_prevalue: numbersname not a valid string (\"numbersname\": \"main\")");
        }

        cJSON_Delete(jsonData);
        return updateOkay;
    }
    else {
        LogFile.WriteToFile(ESP_LOG_WARN, TAG, "handler_set_prevalue: handler called, but no data received");
    }

    return ESP_FAIL;
}

void MQTTconnected(){
    if (mqtt_connected) {
        LogFile.WriteToFile(ESP_LOG_INFO, TAG, "Connected to broker");
        
        {
            // Callback owners cannot be destroyed until a connect callback has returned.
            std::lock_guard<std::mutex> lock(connectFunctionMutex);
            if (connectFunktionMap != NULL) {
                for(std::map<std::string, std::function<void()>>::iterator it = connectFunktionMap->begin(); it != connectFunktionMap->end(); ++it) {
                    it->second();
                    ESP_LOGD(TAG, "call connect function %s", it->first.c_str());
                }
            }
        }

        // Subcribe to topics
        // Note: Further subsriptions are handled in GPIO class
        //*****************************************
        std::function<bool(std::string topic, char* data, int data_len)> subHandler1 = mqtt_handler_flow_start;     
        MQTTregisterSubscribeFunction(maintopic + "/ctrl/flow_start", subHandler1);        // subcribe to maintopic/ctrl/flow_start

        std::function<bool(std::string topic, char* data, int data_len)> subHandler2 = mqtt_handler_set_prevalue;     
        MQTTregisterSubscribeFunction(maintopic + "/ctrl/set_prevalue", subHandler2);      // subcribe to maintopic/ctrl/set_prevalue

       {
            std::lock_guard<std::mutex> lock(subscribeFunctionMutex);
            if (subscribeFunktionMap != NULL && client != NULL) {
                for(std::map<std::string, std::function<bool(std::string, char*, int)>>::iterator it = subscribeFunktionMap->begin(); it != subscribeFunktionMap->end(); ++it) {
                    const int msg_id = esp_mqtt_client_subscribe(client, it->first.c_str(), 0);
                    LogFile.WriteToFile(ESP_LOG_DEBUG, TAG, "topic " + it->first + " subscribe requested, msg_id=" + std::to_string(msg_id));
                }
            }
        }

        /* Send Static Topics and Homeassistant Discovery */
        if (callbackOnConnected) {                              // Call onConnected callback routine --> mqtt_server
            callbackOnConnected(maintopic, SetRetainFlag);
        }
    }
}

void MQTTregisterConnectFunction(std::string name, std::function<void()> func){
    ESP_LOGD(TAG, "MQTTregisterConnectFunction %s\r\n", name.c_str());
    std::lock_guard<std::mutex> lock(connectFunctionMutex);
    if (connectFunktionMap == NULL) {
        connectFunktionMap = new (std::nothrow) std::map<std::string, std::function<void()>>();
        if (connectFunktionMap == NULL) {
            ESP_LOGE(TAG, "Unable to allocate MQTT connect callback map");
            return;
        }
    }

    if (connectFunktionMap->find(name) != connectFunktionMap->end()) {
        ESP_LOGW(TAG, "connect function %s already registered", name.c_str());
        return;
    }

    connectFunktionMap->emplace(name, std::move(func));
    if (mqtt_connected) {
        connectFunktionMap->find(name)->second();
    }
}

void MQTTunregisterConnectFunction(std::string name){
    ESP_LOGD(TAG, "unregisterConnectFunction %s\r\n", name.c_str());
    std::lock_guard<std::mutex> lock(connectFunctionMutex);
    if (connectFunktionMap != NULL) {
        connectFunktionMap->erase(name);
        if (connectFunktionMap->empty()) {
            delete connectFunktionMap;
            connectFunktionMap = NULL;
        }
    }
}

void MQTTregisterSubscribeFunction(std::string topic, std::function<bool(std::string, char*, int)> func){
    ESP_LOGD(TAG, "registerSubscribeFunction %s", topic.c_str());
    std::lock_guard<std::mutex> lock(subscribeFunctionMutex);
    if (subscribeFunktionMap == NULL) {
        subscribeFunktionMap = new (std::nothrow) std::map<std::string, std::function<bool(std::string, char*, int)>>();
        if (subscribeFunktionMap == NULL) {
            ESP_LOGE(TAG, "Unable to allocate MQTT subscription callback map");
            return;
        }
    }

    if (subscribeFunktionMap->find(topic) != subscribeFunktionMap->end()) {
        ESP_LOGW(TAG, "topic %s already registered for subscription", topic.c_str());
        return;
    }
    subscribeFunktionMap->emplace(topic, std::move(func));
}

void MQTTunregisterSubscribeFunction(std::string topic) {
    std::lock_guard<std::mutex> lock(subscribeFunctionMutex);
    if (subscribeFunktionMap == NULL) return;
    const auto handler = subscribeFunktionMap->find(topic);
    if (handler == subscribeFunktionMap->end()) return;

    if (mqtt_connected && client != NULL) {
        const int msg_id = esp_mqtt_client_unsubscribe(client, topic.c_str());
        ESP_LOGD(TAG, "topic %s unsubscribe requested, msg_id=%d", topic.c_str(), msg_id);
    }
    subscribeFunktionMap->erase(handler);
    if (subscribeFunktionMap->empty()) {
        delete subscribeFunktionMap;
        subscribeFunktionMap = NULL;
    }
}

void MQTTdestroySubscribeFunction(){
    std::lock_guard<std::mutex> lock(subscribeFunctionMutex);
    if (subscribeFunktionMap != NULL) {
        if (mqtt_connected && client != NULL) {
            for(std::map<std::string, std::function<bool(std::string, char*, int)>>::iterator it = subscribeFunktionMap->begin(); it != subscribeFunktionMap->end(); ++it) {
                int msg_id = esp_mqtt_client_unsubscribe(client, it->first.c_str());
                ESP_LOGD(TAG, "topic %s unsubscribe successful, msg_id=%d", it->first.c_str(), msg_id);
            }
        }

        subscribeFunktionMap->clear();
        delete subscribeFunktionMap;
        subscribeFunktionMap = NULL;
    }
}
#endif //ENABLE_MQTT
