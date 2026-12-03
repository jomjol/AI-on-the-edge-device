#include "ClassControllCamera.h"
#include "ClassLogFile.h"

#include <stdio.h>
#include "driver/gpio.h"
#include "esp_timer.h"
#include "esp_log.h"

#include "Helper.h"
#include "statusled.h"
#include "CImageBasis.h"
#include "psram.h"

#include "server_ota.h"

#include "../../include/defines.h"

#include <esp_event.h>
#include <esp_log.h>
#include <esp_system.h>
#include <nvs_flash.h>
#include <sys/param.h>
#include <string.h>
#include <limits.h>
#include <algorithm>
#include <new>
#include <sys/stat.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "server_camera.h"
#include "esp_camera.h"
#include "esp_heap_caps.h"

#include "driver/ledc.h"
#include "MainFlowControl.h"

#include "ov2640_sharpness.h"
#include "ov2640_specialEffect.h"
#include "ov2640_contrast_brightness.h"

#if (ESP_IDF_VERSION_MAJOR >= 5)
#include "soc/periph_defs.h"
#include "esp_private/periph_ctrl.h"
#include "soc/gpio_sig_map.h"
#include "soc/gpio_periph.h"
#include "soc/io_mux_reg.h"
#include "esp_rom_gpio.h"
#define gpio_pad_select_gpio esp_rom_gpio_pad_select_gpio
#define gpio_matrix_in(a, b, c) esp_rom_gpio_connect_in_signal(a, b, c)
#define gpio_matrix_out(a, b, c, d) esp_rom_gpio_connect_out_signal(a, b, c, d)
#define ets_delay_us(a) esp_rom_delay_us(a)
#endif

camera_controll_config_temp_t CCstatus;
CCamera Camera;

static const char *TAG = "CAM";

static int sensorValueOrDefault(int value, int fallback, int minimum, int maximum)
{
    return (value < minimum || value > maximum) ? fallback : value;
}

static int sensorBooleanOrDefault(int value, int fallback)
{
    return (value == 0 || value == 1) ? value : fallback;
}

static bool isSupportedFrameSize(int value)
{
    switch (static_cast<framesize_t>(value))
    {
    case FRAMESIZE_QVGA:
    case FRAMESIZE_VGA:
        return true;
    default:
        return false;
    }
}

/* Camera live stream */
#define PART_BOUNDARY "123456789000000000000987654321"
static const char *_STREAM_CONTENT_TYPE = "multipart/x-mixed-replace;boundary=" PART_BOUNDARY;
static const char *_STREAM_BOUNDARY = "\r\n--" PART_BOUNDARY "\r\n";
static const char *_STREAM_PART = "Content-Type: image/jpeg\r\nContent-Length: %u\r\n\r\n";

#define DEMO_IMAGE_SIZE 30000 // Max size of demo image in bytes

// Camera module bus communications frequency.
// Originally: config.xclk_freq_mhz = 20000000, but this lead to visual artifacts on many modules.
// See https://github.com/espressif/esp32-camera/issues/150#issuecomment-726473652 et al.
#if !defined(XCLK_FREQ_MHZ)
// int xclk = 8;
int xclk = 20; // Orginal value
#else
int xclk = XCLK_FREQ_MHZ;
#endif

static camera_config_t camera_config = {
    .pin_pwdn = CAM_PIN_PWDN,
    .pin_reset = CAM_PIN_RESET,
    .pin_xclk = CAM_PIN_XCLK,
    .pin_sccb_sda = CAM_PIN_SIOD,
    .pin_sccb_scl = CAM_PIN_SIOC,

    .pin_d7 = CAM_PIN_D7,
    .pin_d6 = CAM_PIN_D6,
    .pin_d5 = CAM_PIN_D5,
    .pin_d4 = CAM_PIN_D4,
    .pin_d3 = CAM_PIN_D3,
    .pin_d2 = CAM_PIN_D2,
    .pin_d1 = CAM_PIN_D1,
    .pin_d0 = CAM_PIN_D0,
    .pin_vsync = CAM_PIN_VSYNC,
    .pin_href = CAM_PIN_HREF,
    .pin_pclk = CAM_PIN_PCLK,

    .xclk_freq_hz = (xclk * 1000000),
    .ledc_timer = LEDC_TIMER_0,     // LEDC timer to be used for generating XCLK
    .ledc_channel = LEDC_CHANNEL_0, // LEDC channel to be used for generating XCLK

    .pixel_format = PIXFORMAT_JPEG, // YUV422,GRAYSCALE,RGB565,JPEG
    .frame_size = FRAMESIZE_VGA,    // QQVGA-UXGA Do not use sizes above QVGA when not JPEG
    // .frame_size = FRAMESIZE_UXGA,    //QQVGA-UXGA Do not use sizes above QVGA when not JPEG
    .jpeg_quality = 12,                 // 0-63 lower number means higher quality
    .fb_count = 1,                     // if more than one, i2s runs in continuous mode. Use only with JPEG
    .fb_location = CAMERA_FB_IN_PSRAM, /*!< The location where the frame buffer will be allocated */
    .grab_mode = CAMERA_GRAB_LATEST,   // only from new esp32cam version
    .sccb_i2c_port = 0,               // unused when the SCCB pins are configured above
};

typedef struct
{
    httpd_req_t *req;
    size_t len;
} jpg_chunking_t;

// The camera driver and sensor register access are not safe to use concurrently.
// Recursive locking allows public methods to safely call other locked methods.
class ScopedCameraLock
{
public:
    explicit ScopedCameraLock(SemaphoreHandle_t mutex, TickType_t timeout = pdMS_TO_TICKS(5000))
        : m_mutex(mutex),
          m_acquired(mutex != NULL && xSemaphoreTakeRecursive(mutex, timeout) == pdTRUE)
    {
    }

    ~ScopedCameraLock()
    {
        if (m_acquired)
        {
            xSemaphoreGiveRecursive(m_mutex);
        }
    }

    bool acquired() const { return m_acquired; }

private:
    SemaphoreHandle_t m_mutex;
    bool m_acquired;
};

// Owns one camera framebuffer and returns it exactly once on every exit path.
class ScopedCameraOperationLock
{
public:
    explicit ScopedCameraOperationLock(SemaphoreHandle_t mutex, TickType_t timeout = pdMS_TO_TICKS(5000))
        : m_mutex(mutex),
          m_acquired(mutex != NULL && xSemaphoreTakeRecursive(mutex, timeout) == pdTRUE)
    {
    }

    ~ScopedCameraOperationLock()
    {
        release();
    }

    bool acquired() const { return m_acquired; }

    void release()
    {
        if (m_acquired)
        {
            xSemaphoreGiveRecursive(m_mutex);
            m_acquired = false;
        }
    }

private:
    SemaphoreHandle_t m_mutex;
    bool m_acquired;
};

// Owns one camera framebuffer and returns it exactly once on every exit path.
class ScopedCameraFrame
{
public:
    ScopedCameraFrame(camera_fb_t *frame, SemaphoreHandle_t cameraMutex)
        : m_frame(frame), m_cameraMutex(cameraMutex)
    {
    }

    ~ScopedCameraFrame() { release(); }

    ScopedCameraFrame(const ScopedCameraFrame &) = delete;
    ScopedCameraFrame &operator=(const ScopedCameraFrame &) = delete;

    camera_fb_t *get() const { return m_frame; }

    void release()
    {
        if (m_frame == NULL) return;

        // Frame return touches camera-driver state and must use the driver lock.
        ScopedCameraLock cameraLock(m_cameraMutex, portMAX_DELAY);
        if (!cameraLock.acquired())
        {
            ESP_LOGE(TAG, "Unable to lock camera driver to return framebuffer");
            return;
        }

        esp_camera_fb_return(m_frame);
        m_frame = NULL;
    }

private:
    camera_fb_t *m_frame;
    SemaphoreHandle_t m_cameraMutex;
};

class ScopedCameraCaptureIndicators
{
public:
    ScopedCameraCaptureIndicators(CCamera &camera, bool statusLed, bool flashLed)
        : m_camera(camera), m_statusLed(statusLed), m_flashLed(flashLed)
    {
        if (m_statusLed) m_camera.SetCaptureStatusLedActive(true);
        if (m_flashLed) m_camera.SetCaptureFlashActive(true);
    }

    ~ScopedCameraCaptureIndicators()
    {
        release();
    }

    void release()
    {
        if (m_flashLed)
        {
            m_camera.SetCaptureFlashActive(false);
            m_flashLed = false;
        }
        if (m_statusLed)
        {
            m_camera.SetCaptureStatusLedActive(false);
            m_statusLed = false;
        }
    }

    ScopedCameraCaptureIndicators(const ScopedCameraCaptureIndicators &) = delete;
    ScopedCameraCaptureIndicators &operator=(const ScopedCameraCaptureIndicators &) = delete;

private:
    CCamera &m_camera;
    bool m_statusLed;
    bool m_flashLed;
};

CCamera::CCamera(void)
    : m_cameraMutex(xSemaphoreCreateRecursiveMutex()),
      m_cameraOperationMutex(xSemaphoreCreateRecursiveMutex()),
      m_driverInitialized(false),
      m_temporarySettingsActive(false),
      m_previewCapturePending(false),
      m_previewCaptureDelayMs(0),
      m_captureFlashUsers(0),
      m_captureStatusLedUsers(0),
      m_manualFlashOn(false),
      m_manualStatusLedOn(false)
{
#ifdef DEBUG_DETAIL_ON
    ESP_LOGD(TAG, "CreateClassCamera");
#endif

    CCstatus.ImageQuality = camera_config.jpeg_quality;
    CCstatus.ImageFrameSize = camera_config.frame_size;
    CCstatus.CamXclkFreqMhz = xclk;
    CCstatus.ImageLedIntensity = SetLEDIntensity(LedIntensity);
    CCstatus.WaitBeforePicture = 2;
    SetImageWidthHeightFromResolution(CCstatus);

    ledc_init();
}

esp_err_t CCamera::InitCam(void)
{
    // Driver teardown/reinitialization must not invalidate a leased framebuffer.
    ScopedCameraOperationLock frameLease(m_cameraOperationMutex);
    if (!frameLease.acquired()) return ESP_ERR_TIMEOUT;
    ScopedCameraLock cameraLock(m_cameraMutex);
    if (!cameraLock.acquired())
    {
        ESP_LOGE(TAG, "InitCam: camera mutex unavailable");
        CCstatus.CameraInitSuccessful = false;
        return ESP_ERR_NO_MEM;
    }

    ESP_LOGD(TAG, "Init Camera");
    CCstatus.CameraInitSuccessful = false;

    // Release an earlier driver instance before resetting and reinitializing.
    if (m_driverInitialized)
    {
        const esp_err_t deinitResult = esp_camera_deinit();
        if (deinitResult != ESP_OK)
        {
            ESP_LOGE(TAG, "Camera deinitialization failed: %s", esp_err_to_name(deinitResult));
            return deinitResult;
        }
        m_driverInitialized = false;
    }

    PowerResetCamera();
    vTaskDelay(pdMS_TO_TICKS(200));

    const esp_err_t err = esp_camera_init(&camera_config);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "Camera Init Failed: %s", esp_err_to_name(err));
        return err;
    }
    m_driverInitialized = true;

    sensor_t *s = esp_camera_sensor_get();
    if (s == NULL)
    {
        ESP_LOGE(TAG, "Camera sensor handle is unavailable");
    }
    else
    {
        CCstatus.CamSensor_id = s->id.PID;
        switch (CCstatus.CamSensor_id)
        {
        case OV2640_PID:
            ESP_LOGI(TAG, "OV2640 camera module detected");
            CCstatus.CameraInitSuccessful = true;
            break;
        case OV3660_PID:
            ESP_LOGI(TAG, "OV3660 camera module detected");
            CCstatus.CameraInitSuccessful = true;
            break;
        case OV5640_PID:
            ESP_LOGI(TAG, "OV5640 camera module detected");
            CCstatus.CameraInitSuccessful = true;
            break;
        default:
            ESP_LOGE(TAG, "Camera module is unknown and not properly supported!");
            break;
        }
    }

    if (!CCstatus.CameraInitSuccessful)
    {
        const esp_err_t cleanupResult = esp_camera_deinit();
        if (cleanupResult != ESP_OK)
        {
            ESP_LOGE(TAG, "Failed to clean up unsupported camera: %s", esp_err_to_name(cleanupResult));
        }
        m_driverInitialized = (cleanupResult != ESP_OK);
        return ESP_FAIL;
    }

    return ESP_OK;
}

bool CCamera::testCamera(void)
{
    ScopedCameraOperationLock frameLease(m_cameraOperationMutex);
    if (!frameLease.acquired()) return false;
    ScopedCameraLock cameraLock(m_cameraMutex);
    if (!cameraLock.acquired())
    {
        ESP_LOGW(TAG, "testCamera: camera mutex unavailable");
        return false;
    }

    ScopedCameraFrame frame(esp_camera_fb_get(), m_cameraMutex);
    if (frame.get() == NULL)
    {
        ESP_LOGW(TAG, "testCamera: framebuffer capture failed");
        return false;
    }

    return true;
}

void CCamera::ledc_init(void)
{
#ifdef USE_PWM_LEDFLASH
    // Prepare and then apply the LEDC PWM timer configuration
    ledc_timer_config_t ledc_timer = {};

    ledc_timer.speed_mode = LEDC_MODE;
    ledc_timer.timer_num = LEDC_TIMER;
    ledc_timer.duty_resolution = LEDC_DUTY_RES;
    ledc_timer.freq_hz = LEDC_FREQUENCY; // Set output frequency at 5 kHz
    ledc_timer.clk_cfg = LEDC_AUTO_CLK;

    ESP_ERROR_CHECK(ledc_timer_config(&ledc_timer));

    // Prepare and then apply the LEDC PWM channel configuration
    ledc_channel_config_t ledc_channel = {};

    ledc_channel.speed_mode = LEDC_MODE;
    ledc_channel.channel = LEDC_CHANNEL;
    ledc_channel.timer_sel = LEDC_TIMER;
    ledc_channel.intr_type = LEDC_INTR_DISABLE;
    ledc_channel.gpio_num = LEDC_OUTPUT_IO;
    ledc_channel.duty = 0; // Set duty to 0%
    ledc_channel.hpoint = 0;
    // ledc_channel.flags.output_invert = LEDC_OUTPUT_INVERT;

    ESP_ERROR_CHECK(ledc_channel_config(&ledc_channel));
#endif
}

int CCamera::SetLEDIntensity(int _intrel)
{
    ScopedCameraOperationLock operationLock(m_cameraOperationMutex);
    if (!operationLock.acquired()) return LedIntensity;
    ScopedCameraLock cameraLock(m_cameraMutex);
    if (!cameraLock.acquired()) return LedIntensity;

    LedIntensity = static_cast<int>(
        static_cast<float>(std::min(std::max(0, _intrel), 100)) / 100.0f * 8191.0f);
    if (m_manualFlashOn || m_captureFlashUsers > 0) UpdateFlashOutputLocked();
    ESP_LOGD(TAG, "Set led_intensity to %i of 8191", LedIntensity);
    return LedIntensity;
}

bool CCamera::getCameraInitSuccessful(void)
{
    ScopedCameraOperationLock operationLock(m_cameraOperationMutex);
    if (!operationLock.acquired()) return false;
    ScopedCameraLock cameraLock(m_cameraMutex);
    return cameraLock.acquired() && CCstatus.CameraInitSuccessful;
}

esp_err_t CCamera::setSensorDatenFromCCstatus(void)
{
    ScopedCameraOperationLock operationLock(m_cameraOperationMutex);
    if (!operationLock.acquired()) return ESP_ERR_TIMEOUT;
    ScopedCameraLock cameraLock(m_cameraMutex);
    if (!cameraLock.acquired()) return ESP_ERR_TIMEOUT;
    const esp_err_t result = ApplySettings(CCstatus);
    if (result == ESP_OK)
    {
        m_temporarySettingsActive = false;
        m_previewCapturePending = false;
        m_previewCaptureDelayMs = 0;
    }
    return result;
}

esp_err_t CCamera::ApplySettings(CameraSettings &settings)
{
    ScopedCameraOperationLock operationLock(m_cameraOperationMutex);
    if (!operationLock.acquired()) return ESP_ERR_TIMEOUT;
    ScopedCameraLock cameraLock(m_cameraMutex);
    if (!cameraLock.acquired())
    {
        ESP_LOGW(TAG, "ApplySettings: camera mutex unavailable");
        return ESP_ERR_TIMEOUT;
    }
    if (!m_driverInitialized)
    {
        ESP_LOGW(TAG, "ApplySettings: camera driver is not initialized");
        return ESP_ERR_INVALID_STATE;
    }

    sensor_t *s = esp_camera_sensor_get();
    if (s == NULL)
    {
        ESP_LOGE(TAG, "ApplySettings: camera sensor unavailable");
        return ESP_FAIL;
    }

    if (settings.CamXclkFreqMhz < 1 || settings.CamXclkFreqMhz > 20)
    {
        settings.CamXclkFreqMhz = xclk;
    }
    SetImageWidthHeightFromResolution(settings);

    int firstError = s->set_xclk(s, camera_config.ledc_timer, settings.CamXclkFreqMhz);
    const auto recordError = [&firstError](int result)
    {
        if (firstError == 0 && result != 0) firstError = result;
    };

    recordError(s->set_framesize(s, settings.ImageFrameSize));
    SetCamContrastBrightness(s, settings.ImageContrast, settings.ImageBrightness);
    recordError(s->set_saturation(s, settings.ImageSaturation));
    recordError(s->set_quality(s, settings.ImageQuality));
    recordError(SetCamGainceiling(s, settings.ImageGainceiling));

    recordError(s->set_gain_ctrl(s, settings.ImageAgc));
    recordError(s->set_exposure_ctrl(s, settings.ImageAec));
    recordError(s->set_hmirror(s, settings.ImageHmirror));
    recordError(s->set_vflip(s, settings.ImageVflip));
    recordError(s->set_whitebal(s, settings.ImageAwb));
    recordError(s->set_aec2(s, settings.ImageAec2));
    recordError(s->set_aec_value(s, settings.ImageAecValue));
    SetCamSpecialEffect(s, settings.ImageSpecialEffect);
    recordError(s->set_wb_mode(s, settings.ImageWbMode));
    recordError(s->set_ae_level(s, settings.ImageAeLevel));

    recordError(s->set_dcw(s, settings.ImageDcw));
    recordError(s->set_bpc(s, settings.ImageBpc));
    recordError(s->set_wpc(s, settings.ImageWpc));
    recordError(s->set_awb_gain(s, settings.ImageAwbGain));
    recordError(s->set_agc_gain(s, settings.ImageAgcGain));
    recordError(s->set_raw_gma(s, settings.ImageRawGma));
    recordError(s->set_lenc(s, settings.ImageLenc));
    SetCamSharpness(settings.ImageAutoSharpness, settings.ImageSharpness);
    // The OV2640 driver does not implement denoise control and its set_denoise()
    // callback always returns -1, even when the requested level is zero. Treat
    // this unsupported optional control as a no-op instead of aborting camera setup.
    if (s->id.PID != OV2640_PID)
    {
        recordError(s->set_denoise(s, settings.ImageDenoiseLevel));
    }

    const esp_err_t geometryResult = SetQualityZoomSize(settings);
    if (geometryResult != ESP_OK) return geometryResult;

    LedIntensity = min(8191, max(0, settings.ImageLedIntensity));
    if (m_manualFlashOn || m_captureFlashUsers > 0) UpdateFlashOutputLocked();
    vTaskDelay(pdMS_TO_TICKS(100));
    return firstError == 0 ? ESP_OK : ESP_FAIL;
}

esp_err_t CCamera::ApplyPreviewSettings(const CameraSettings &settings)
{
    ScopedCameraOperationLock operationLock(m_cameraOperationMutex);
    if (!operationLock.acquired()) return ESP_ERR_TIMEOUT;
    ScopedCameraLock cameraLock(m_cameraMutex);
    if (!cameraLock.acquired()) return ESP_ERR_TIMEOUT;
    CameraSettings previewSettings = settings;
    // Mark the hardware as temporary before applying: ApplySettings may fail after
    // changing some sensor registers, so the next normal operation must still restore CCstatus.
    m_temporarySettingsActive = true;
    const esp_err_t result = ApplySettings(previewSettings);
    if (result == ESP_OK)
    {
        m_previewCapturePending = true;
        const int waitSeconds = std::max(0, settings.WaitBeforePicture);
        m_previewCaptureDelayMs = waitSeconds > INT_MAX / 1000 ? INT_MAX : waitSeconds * 1000;
    }
    else
    {
        m_previewCapturePending = false;
        m_previewCaptureDelayMs = 0;
    }
    return result;
}

esp_err_t CCamera::RestoreCommittedSettingsIfNeeded(void)
{
    ScopedCameraOperationLock operationLock(m_cameraOperationMutex);
    if (!operationLock.acquired()) return ESP_ERR_TIMEOUT;
    ScopedCameraLock cameraLock(m_cameraMutex);
    if (!cameraLock.acquired()) return ESP_ERR_TIMEOUT;
    if (!m_temporarySettingsActive) return ESP_OK;
    const esp_err_t result = ApplySettings(CCstatus);
    if (result == ESP_OK)
    {
        m_temporarySettingsActive = false;
        m_previewCapturePending = false;
        m_previewCaptureDelayMs = 0;
    }
    return result;
}

esp_err_t CCamera::getSensorDatenToCCstatus(void)
{
    ScopedCameraOperationLock operationLock(m_cameraOperationMutex);
    if (!operationLock.acquired()) return ESP_ERR_TIMEOUT;
    ScopedCameraLock cameraLock(m_cameraMutex);
    if (!cameraLock.acquired())
    {
        ESP_LOGW(TAG, "getSensorDatenToCCstatus: camera mutex unavailable");
        return ESP_ERR_TIMEOUT;
    }

    sensor_t *s = esp_camera_sensor_get();
    if (s == NULL)
    {
        ESP_LOGE(TAG, "getSensorDatenToCCstatus: camera sensor unavailable");
        return ESP_FAIL;
    }

    CCstatus.CamSensor_id = s->id.PID;
    const int frameSize = static_cast<int>(s->status.framesize);
    CCstatus.ImageFrameSize = static_cast<framesize_t>(
        isSupportedFrameSize(frameSize) ? frameSize : static_cast<int>(FRAMESIZE_VGA));

    CCstatus.CamXclkFreqMhz = sensorValueOrDefault(
        static_cast<int>(s->xclk_freq_hz / 1000000U), xclk, 1, 20);
    CCstatus.ImageContrast = sensorValueOrDefault(s->status.contrast, 0, -2, 2);
    CCstatus.ImageBrightness = sensorValueOrDefault(s->status.brightness, 0, -2, 2);
    CCstatus.ImageSaturation = sensorValueOrDefault(s->status.saturation, 0, -2, 2);
    CCstatus.ImageQuality = sensorValueOrDefault(s->status.quality, 12, 6, 63);
    CCstatus.ImageGainceiling = static_cast<gainceiling_t>(
        sensorValueOrDefault(static_cast<int>(s->status.gainceiling), 0, 0, 6));

    CCstatus.ImageAgc = sensorBooleanOrDefault(s->status.agc, 1);
    CCstatus.ImageAec = sensorBooleanOrDefault(s->status.aec, 1);
    CCstatus.ImageHmirror = sensorBooleanOrDefault(s->status.hmirror, 0);
    CCstatus.ImageVflip = sensorBooleanOrDefault(s->status.vflip, 0);
    CCstatus.ImageAwb = sensorBooleanOrDefault(s->status.awb, 1);
    CCstatus.ImageAec2 = sensorBooleanOrDefault(s->status.aec2, 1);
    CCstatus.ImageAecValue = sensorValueOrDefault(s->status.aec_value, 600, 0, 1200);
    CCstatus.ImageSpecialEffect = sensorValueOrDefault(s->status.special_effect, 0, 0, 6);
    CCstatus.ImageWbMode = sensorValueOrDefault(s->status.wb_mode, 0, 0, 4);
    CCstatus.ImageAeLevel = (CCstatus.CamSensor_id == OV2640_PID)
        ? sensorValueOrDefault(s->status.ae_level, 0, -2, 2)
        : sensorValueOrDefault(s->status.ae_level, 0, -5, 5);

    CCstatus.ImageDcw = sensorBooleanOrDefault(s->status.dcw, 1);
    CCstatus.ImageBpc = sensorBooleanOrDefault(s->status.bpc, 1);
    CCstatus.ImageWpc = sensorBooleanOrDefault(s->status.wpc, 1);
    CCstatus.ImageAwbGain = sensorBooleanOrDefault(s->status.awb_gain, 1);
    CCstatus.ImageAgcGain = sensorValueOrDefault(s->status.agc_gain, 8, 0, 30);
    CCstatus.ImageRawGma = sensorBooleanOrDefault(s->status.raw_gma, 1);
    CCstatus.ImageLenc = sensorBooleanOrDefault(s->status.lenc, 1);
    CCstatus.ImageSharpness = (CCstatus.CamSensor_id == OV2640_PID)
        ? sensorValueOrDefault(s->status.sharpness, 0, -2, 2)
        : sensorValueOrDefault(s->status.sharpness, 0, -3, 3);
    CCstatus.ImageDenoiseLevel = (CCstatus.CamSensor_id == OV2640_PID)
        ? 0 : sensorValueOrDefault(s->status.denoise, 0, 0, 8);

    CCstatus.ImageLedIntensity = min(8191, max(0, LedIntensity));
    SetImageWidthHeightFromResolution(CCstatus);
    return ESP_OK;
}

// on the OV5640, gainceiling must be set with the real value (x2>>>gainceilingLevel = 2, .... x128>>>gainceilingLevel = 128)
int CCamera::SetCamGainceiling(sensor_t *s, gainceiling_t gainceilingLevel)
{
    ScopedCameraOperationLock operationLock(m_cameraOperationMutex);
    if (!operationLock.acquired()) return ESP_ERR_TIMEOUT;
    ScopedCameraLock cameraLock(m_cameraMutex);
    if (!cameraLock.acquired())
    {
        ESP_LOGW(TAG, "SetCamGainceiling: camera mutex unavailable");
        return ESP_ERR_TIMEOUT;
    }
    if (s == NULL) return ESP_ERR_INVALID_ARG;

    if (s->id.PID == OV2640_PID)
    {
        return s->set_gainceiling(s, gainceilingLevel);
    }

    const int level = (1 << (static_cast<int>(gainceilingLevel) + 1));
    const int highResult = s->set_reg(s, 0x3A18, 0xFF, (level >> 8) & 3);
    const int lowResult = s->set_reg(s, 0x3A19, 0xFF, level & 0xFF);
    const int result = highResult != 0 ? highResult : lowResult;
    if (result == 0) s->status.gainceiling = gainceilingLevel;
    return result;
}

void CCamera::SetCamSharpness(bool autoSharpnessEnabled, int sharpnessLevel)
{
    ScopedCameraOperationLock operationLock(m_cameraOperationMutex);
    if (!operationLock.acquired()) return;
    ScopedCameraLock cameraLock(m_cameraMutex);
    if (!cameraLock.acquired())
    {
        ESP_LOGW(TAG, "SetCamSharpness: camera mutex unavailable");
        return;
    }

    sensor_t *s = esp_camera_sensor_get();

    if (s != NULL)
    {
        if (s->id.PID == OV2640_PID)
        {
            sharpnessLevel = min(2, max(-2, sharpnessLevel));
            // The OV2640 does not officially support sharpness, so the detour is made with the ov2640_sharpness.cpp.
            if (autoSharpnessEnabled)
            {
                ov2640_enable_auto_sharpness(s);
            }
            else
            {
                ov2640_set_sharpness(s, sharpnessLevel);
            }
        }
        else
        {
            sharpnessLevel = min(3, max(-3, sharpnessLevel));
            // for CAMERA_OV5640 and CAMERA_OV3660
            if (autoSharpnessEnabled)
            {
                // autoSharpness is not supported, default to zero
                s->set_sharpness(s, 0);
            }
            else
            {
                s->set_sharpness(s, sharpnessLevel);
            }
        }
    }
    else
    {
        LogFile.WriteToFile(ESP_LOG_ERROR, TAG, "SetCamSharpness, Failed to get Cam control structure");
    }
}

void CCamera::SetCamSpecialEffect(sensor_t *s, int specialEffect)
{
    ScopedCameraOperationLock operationLock(m_cameraOperationMutex);
    if (!operationLock.acquired()) return;
    ScopedCameraLock cameraLock(m_cameraMutex);
    if (!cameraLock.acquired())
    {
        ESP_LOGW(TAG, "SetCamSpecialEffect: camera mutex unavailable");
        return;
    }

    if (s == NULL) return;

    if (s->id.PID == OV2640_PID)
    {
        ov2640_set_special_effect(s, specialEffect);
    }
    else
    {
        s->set_special_effect(s, specialEffect);
    }
}

void CCamera::SetCamContrastBrightness(sensor_t *s, int _contrast, int _brightness)
{
    ScopedCameraOperationLock operationLock(m_cameraOperationMutex);
    if (!operationLock.acquired()) return;
    ScopedCameraLock cameraLock(m_cameraMutex);
    if (!cameraLock.acquired())
    {
        ESP_LOGW(TAG, "SetCamContrastBrightness: camera mutex unavailable");
        return;
    }

    if (s == NULL) return;

    if (s->id.PID == OV2640_PID)
    {
        ov2640_set_contrast_brightness(s, _contrast, _brightness);
    }
    else
    {
        s->set_contrast(s, _contrast);     // -2 to 2
        s->set_brightness(s, _brightness); // -2 to 2
    }
}

// - It always zooms to the image center when offsets are zero
// - if imageSize = 0 then the image is not zoomed
// - if imageSize = max value, then the image is fully zoomed in
// - a zoom step is >>> Width + 32 px / Height + 24 px
void CCamera::SanitizeZoomParams(const CameraSettings &settings, int imageSize,
                                   int frameSizeX, int frameSizeY, int &imageWidth, int &imageHeight,
                                   int &zoomOffsetX, int &zoomOffsetY)
{
    imageWidth = min(frameSizeX, max(1, settings.ImageWidth + imageSize * 32));
    imageHeight = min(frameSizeY, max(1, settings.ImageHeight + imageSize * 24));

    const int availableX = max(0, frameSizeX - imageWidth);
    const int availableY = max(0, frameSizeY - imageHeight);
    const int halfX = availableX / 2;
    const int halfY = availableY / 2;

    zoomOffsetX = halfX + min(halfX, max(-halfX, zoomOffsetX));
    zoomOffsetY = halfY + min(halfY, max(-halfY, zoomOffsetY));
}

esp_err_t CCamera::SetZoomSize(const CameraSettings &settings)
{
    ScopedCameraOperationLock operationLock(m_cameraOperationMutex);
    if (!operationLock.acquired()) return ESP_ERR_TIMEOUT;
    ScopedCameraLock cameraLock(m_cameraMutex);
    if (!cameraLock.acquired()) return ESP_ERR_TIMEOUT;

    sensor_t *s = esp_camera_sensor_get();
    if (s == NULL) return ESP_FAIL;

    // The ESP32 pipeline is deliberately limited to VGA output. Sensor-side
    // windowing below performs zoom/cropping without creating larger RAM frames.
    CameraSettings outputSettings = settings;
    SetImageWidthHeightFromResolution(outputSettings);

    if (!outputSettings.ImageZoomEnabled)
    {
        return s->set_framesize(s, outputSettings.ImageFrameSize) == 0 ? ESP_OK : ESP_FAIL;
    }

    int frameSizeX = 0;
    int frameSizeY = 0;
    int maxZoom = 0;
    switch (s->id.PID)
    {
    case OV5640_PID:
        frameSizeX = 2592;
        frameSizeY = 1944;
        maxZoom = 59;
        break;
    case OV3660_PID:
        frameSizeX = 2048;
        frameSizeY = 1536;
        maxZoom = 43;
        break;
    case OV2640_PID:
        frameSizeX = 1600;
        frameSizeY = 1200;
        maxZoom = 29;
        break;
    default:
        ESP_LOGE(TAG, "SetZoomSize: unsupported sensor PID 0x%04x", s->id.PID);
        return ESP_ERR_NOT_SUPPORTED;
    }

    const int zoomSize = min(maxZoom, max(0, outputSettings.ImageZoomSize));
    const int zoomDelta = maxZoom - zoomSize;
    int imageWidth = outputSettings.ImageWidth;
    int imageHeight = outputSettings.ImageHeight;
    int offsetX = outputSettings.ImageZoomOffsetX;
    int offsetY = outputSettings.ImageZoomOffsetY;

    SanitizeZoomParams(outputSettings, zoomDelta, frameSizeX, frameSizeY,
                       imageWidth, imageHeight, offsetX, offsetY);
    SetCamWindow(s, frameSizeX, frameSizeY, offsetX, offsetY,
                 imageWidth, imageHeight, outputSettings.ImageWidth, outputSettings.ImageHeight,
                 outputSettings.ImageVflip);
    return ESP_OK;
}

esp_err_t CCamera::SetQualityZoomSize(CameraSettings &settings)
{
    ScopedCameraOperationLock operationLock(m_cameraOperationMutex);
    if (!operationLock.acquired()) return ESP_ERR_TIMEOUT;
    ScopedCameraLock cameraLock(m_cameraMutex);
    if (!cameraLock.acquired()) return ESP_ERR_TIMEOUT;

    sensor_t *s = esp_camera_sensor_get();
    if (s == NULL) return ESP_FAIL;

    SetImageWidthHeightFromResolution(settings);
    int quality = settings.ImageQuality;
    if (s->id.PID != OV2640_PID)
    {
        quality = min(63, max(8, quality));
    }
    settings.ImageQuality = quality;

    const int result = s->set_quality(s, quality);
    if (result != 0) return ESP_FAIL;
    return SetZoomSize(settings);
}

void CCamera::SetCamWindow(sensor_t *s, int frameSizeX, int frameSizeY, int xOffset, int yOffset, int xTotal, int yTotal, int xOutput, int yOutput, int imageVflip)
{
    ScopedCameraOperationLock operationLock(m_cameraOperationMutex);
    if (!operationLock.acquired()) return;
    ScopedCameraLock cameraLock(m_cameraMutex);
    if (!cameraLock.acquired())
    {
        ESP_LOGW(TAG, "SetCamWindow: camera mutex unavailable");
        return;
    }

    if (s == NULL) return;

    if (s->id.PID == OV2640_PID)
    {
        s->set_res_raw(s, 0, 0, 0, 0, xOffset, yOffset, xTotal, yTotal, xOutput, yOutput, false, false);
    }
    else
    {
        // for CAMERA_OV5640 and CAMERA_OV3660
        bool scale = !(xOutput == xTotal && yOutput == yTotal);
        bool binning = (xTotal >= (frameSizeX >> 1));

        if (imageVflip == true)
        {
            s->set_res_raw(s, xOffset, yOffset, xOffset + xTotal - 1, yOffset + yTotal - 1, 0, 0, frameSizeX, frameSizeY, xOutput, yOutput, scale, binning);
        }
        else
        {
            s->set_res_raw(s, xOffset, yOffset, xOffset + xTotal, yOffset + yTotal, 0, 0, frameSizeX, frameSizeY, xOutput, yOutput, scale, binning);
        }
    }
}

static size_t jpg_encode_stream(void *arg, size_t index, const void *data, size_t len)
{
    jpg_chunking_t *j = (jpg_chunking_t *)arg;

    if (!index)
    {
        j->len = 0;
    }

    if (httpd_resp_send_chunk(j->req, (const char *)data, len) != ESP_OK)
    {
        return 0;
    }

    j->len += len;

    return len;
}

esp_err_t CCamera::CaptureToBasisImage(CImageBasis *_Image, int delay)
{
    ScopedCameraOperationLock operationLock(m_cameraOperationMutex);
    if (!operationLock.acquired())
    {
        ESP_LOGW(TAG, "CaptureToBasisImage: camera operation lock unavailable");
        return ESP_ERR_TIMEOUT;
    }

    const esp_err_t restoreResult = RestoreCommittedSettingsIfNeeded();
    if (restoreResult != ESP_OK) return restoreResult;

    if (_Image == NULL || !_Image->ImageOkay())
    {
        LogFile.WriteToFile(ESP_LOG_ERROR, TAG, "CaptureToBasisImage: target image is unavailable");
        return ESP_FAIL;
    }

#ifdef DEBUG_DETAIL_ON
    LogFile.WriteHeapInfo("CaptureToBasisImage - Start");
#endif

    ScopedCameraCaptureIndicators indicators(*this, true, delay > 0);
    if (delay > 0) vTaskDelay(pdMS_TO_TICKS(delay));

    camera_fb_t *fb = NULL;
    {
        ScopedCameraLock cameraLock(m_cameraMutex);
        if (!cameraLock.acquired()) return ESP_ERR_TIMEOUT;

        {
            ScopedCameraFrame warmupFrame(esp_camera_fb_get(), m_cameraMutex);
        }
        fb = esp_camera_fb_get();
    }

    if (fb == NULL)
    {
        LogFile.WriteToFile(ESP_LOG_ERROR, TAG, "CaptureToBasisImage: camera capture failed");
        return ESP_FAIL;
    }
    ScopedCameraFrame frame(fb, m_cameraMutex);

    uint8_t *frameData = fb->buf;
    size_t frameLength = fb->len;
    uint8_t *demoData = NULL;
    bool demoBufferAllocated = false;
    if (CCstatus.DemoMode)
    {
        if (!loadNextDemoImage(&demoData, &frameLength))
        {
            LogFile.WriteToFile(ESP_LOG_ERROR, TAG, "CaptureToBasisImage: could not load demo image");
            return ESP_FAIL;
        }
        frameData = demoData;
        demoBufferAllocated = true;
    }

    CImageBasis *tmpImage = new (std::nothrow) CImageBasis("tmpImage");
    const bool decoded = tmpImage != NULL &&
                         frameLength <= static_cast<size_t>(INT_MAX) &&
                         tmpImage->LoadFromMemory(frameData, static_cast<int>(frameLength));
    if (demoBufferAllocated) free_psram_heap("Demo image frame", demoData);

    frame.release();
    indicators.release();
    operationLock.release();

    if (!decoded || tmpImage == NULL || !tmpImage->ImageOkay())
    {
        delete tmpImage;
        LogFile.WriteToFile(ESP_LOG_ERROR, TAG, "CaptureToBasisImage: JPEG decode failed");
        LogFile.WriteHeapInfo("CaptureToBasisImage decode");
        return ESP_FAIL;
    }

    if (_Image->width != tmpImage->width || _Image->height != tmpImage->height ||
        _Image->channels != tmpImage->channels || tmpImage->channels != 3 ||
        tmpImage->width <= 0 || tmpImage->height <= 0 ||
        static_cast<size_t>(tmpImage->width) > SIZE_MAX / static_cast<size_t>(tmpImage->height) ||
        static_cast<size_t>(tmpImage->width) * static_cast<size_t>(tmpImage->height) > SIZE_MAX / 3U)
    {
        delete tmpImage;
        LogFile.WriteToFile(ESP_LOG_ERROR, TAG, "CaptureToBasisImage: decoded dimensions do not match target image");
        return ESP_FAIL;
    }

    const size_t expectedBytes =
        static_cast<size_t>(tmpImage->width) * static_cast<size_t>(tmpImage->height) * 3U;
    if (expectedBytes > static_cast<size_t>(INT_MAX))
    {
        delete tmpImage;
        LogFile.WriteToFile(ESP_LOG_ERROR, TAG, "CaptureToBasisImage: decoded image is too large");
        return ESP_FAIL;
    }

    uint8_t *source = tmpImage->RGBImageLock();
    if (source == NULL)
    {
        delete tmpImage;
        LogFile.WriteToFile(ESP_LOG_ERROR, TAG, "CaptureToBasisImage: decoded image lock failed");
        return ESP_FAIL;
    }

    const bool copied = _Image->CopyFromMemory(source, static_cast<int>(expectedBytes));
    tmpImage->RGBImageRelease();
    delete tmpImage;

#ifdef DEBUG_DETAIL_ON
    LogFile.WriteHeapInfo("CaptureToBasisImage - Done");
#endif
    return copied ? ESP_OK : ESP_FAIL;
}

esp_err_t CCamera::CaptureToFile(std::string nm, int delay)
{
    ScopedCameraOperationLock operationLock(m_cameraOperationMutex);
    if (!operationLock.acquired())
    {
        ESP_LOGW(TAG, "CaptureToFile: camera operation lock unavailable");
        return ESP_ERR_TIMEOUT;
    }

    const esp_err_t restoreResult = RestoreCommittedSettingsIfNeeded();
    if (restoreResult != ESP_OK) return restoreResult;

    const CameraSettings captureSettings = static_cast<const CameraSettings &>(CCstatus);
    ScopedCameraCaptureIndicators indicators(*this, true, delay > 0);
    if (delay > 0) vTaskDelay(pdMS_TO_TICKS(delay));

    camera_fb_t *fb = NULL;
    {
        ScopedCameraLock cameraLock(m_cameraMutex);
        if (!cameraLock.acquired()) return ESP_ERR_TIMEOUT;

        {
            ScopedCameraFrame warmupFrame(esp_camera_fb_get(), m_cameraMutex);
        }
        fb = esp_camera_fb_get();
    }

    if (fb == NULL)
    {
        LogFile.WriteToFile(ESP_LOG_ERROR, TAG, "CaptureToFile: Capture Failed. "
                                                "Check camera module and/or proper electrical connection");
        return ESP_FAIL;
    }
    ScopedCameraFrame frame(fb, m_cameraMutex);

#ifdef DEBUG_DETAIL_ON
    ESP_LOGD(TAG, "w %d, h %d, size %d", fb->width, fb->height, fb->len);
#endif

    nm = FormatFileName(nm);
#ifdef DEBUG_DETAIL_ON
    ESP_LOGD(TAG, "Save Camera to: %s", nm.c_str());
#endif

    const string fileType = toUpper(getFileType(nm));
    uint8_t *buffer = NULL;
    size_t bufferLength = 0;
    bool bufferNeedsFree = false;
    bool bufferInPsram = false;
    bool captureOkay = false;

    if (fileType == "BMP")
    {
        bufferNeedsFree = true;
        captureOkay = frame2bmp(fb, &buffer, &bufferLength) &&
                      buffer != NULL && bufferLength > 0;
    }
    else if (fileType == "JPG")
    {
        if (fb->format == PIXFORMAT_JPEG)
        {
            if (fb->buf != NULL && fb->len > 0)
            {
                buffer = static_cast<uint8_t *>(malloc_psram_heap(
                    "Capture file JPEG copy", fb->len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
                if (buffer != NULL)
                {
                    memcpy(buffer, fb->buf, fb->len);
                    bufferLength = fb->len;
                    bufferNeedsFree = true;
                    bufferInPsram = true;
                    captureOkay = true;
                }
            }
        }
        else
        {
            bufferNeedsFree = true;
            captureOkay = frame2jpg(fb, captureSettings.ImageQuality, &buffer, &bufferLength) &&
                          buffer != NULL && bufferLength > 0;
            if (!captureOkay) ESP_LOGE(TAG, "JPEG compression failed");
        }
    }

    // The buffer is now independent of the camera framebuffer. Release both
    // camera leases before opening or writing the SD-card file.
    frame.release();
    indicators.release();
    operationLock.release();

    if (captureOkay)
    {
        FILE *fp = fopen(nm.c_str(), "wb");
        if (fp == NULL)
        {
            LogFile.WriteToFile(ESP_LOG_ERROR, TAG, "CaptureToFile: Failed to open file " + nm);
            captureOkay = false;
        }
        else
        {
            const size_t written = fwrite(buffer, 1, bufferLength, fp);
            const int closeResult = fclose(fp);
            if (written != bufferLength || closeResult != 0)
            {
                LogFile.WriteToFile(ESP_LOG_ERROR, TAG, "CaptureToFile: incomplete write to " + nm);
                captureOkay = false;
            }
        }
    }
    else
    {
        LogFile.WriteToFile(ESP_LOG_ERROR, TAG, "CaptureToFile: unsupported image format, allocation or conversion failed");
    }

    if (bufferNeedsFree && buffer != NULL)
    {
        if (bufferInPsram) free_psram_heap("Capture file JPEG copy", buffer);
        else free(buffer);
    }

    return captureOkay ? ESP_OK : ESP_FAIL;
}

esp_err_t CCamera::CaptureToHTTP(httpd_req_t *req, int delay, bool previewCapture)
{
    if (req == NULL) return ESP_ERR_INVALID_ARG;

    uint8_t *responseData = NULL;
    size_t responseLength = 0;
    bool responseInPsram = false;
    bool responseStarted = false;
    esp_err_t captureResult = ESP_OK;
    const int64_t captureStart = esp_timer_get_time();

    {
        ScopedCameraOperationLock operationLock(m_cameraOperationMutex);
        if (!operationLock.acquired())
        {
            httpd_resp_set_status(req, "503 Service Unavailable");
            httpd_resp_send(req, "Camera is busy", HTTPD_RESP_USE_STRLEN);
            return ESP_ERR_TIMEOUT;
        }

        bool useTemporaryPreview = false;
        {
            ScopedCameraLock cameraLock(m_cameraMutex);
            if (!cameraLock.acquired())
            {
                captureResult = ESP_ERR_TIMEOUT;
            }
            else
            {
                useTemporaryPreview =
                    previewCapture && m_temporarySettingsActive && m_previewCapturePending;
                if (useTemporaryPreview) delay = m_previewCaptureDelayMs;
            }
        }

        if (captureResult == ESP_OK && !useTemporaryPreview)
        {
            captureResult = RestoreCommittedSettingsIfNeeded();
            if (captureResult == ESP_OK && previewCapture)
            {
                const int waitSeconds = std::max(0, CCstatus.WaitBeforePicture);
                delay = waitSeconds > INT_MAX / 1000 ? INT_MAX : waitSeconds * 1000;
            }
        }

        if (captureResult == ESP_OK)
        {
            ScopedCameraCaptureIndicators indicators(*this, true, delay > 0);
            if (delay > 0) vTaskDelay(pdMS_TO_TICKS(delay));

            camera_fb_t *fb = NULL;
            {
                ScopedCameraLock cameraLock(m_cameraMutex);
                if (!cameraLock.acquired())
                {
                    captureResult = ESP_ERR_TIMEOUT;
                }
                else
                {
                    {
                        ScopedCameraFrame warmupFrame(esp_camera_fb_get(), m_cameraMutex);
                    }
                    fb = esp_camera_fb_get();
                }
            }

            if (captureResult == ESP_OK && fb == NULL)
            {
                LogFile.WriteToFile(ESP_LOG_ERROR, TAG, "CaptureToHTTP: camera capture failed");
                captureResult = ESP_FAIL;
            }

            if (captureResult == ESP_OK)
            {
                ScopedCameraFrame frame(fb, m_cameraMutex);
                if (CCstatus.DemoMode)
                {
                    LogFile.WriteToFile(ESP_LOG_DEBUG, TAG, "Using Demo image!");
                    if (!loadNextDemoImage(&responseData, &responseLength))
                    {
                        LogFile.WriteToFile(ESP_LOG_ERROR, TAG, "CaptureToHTTP: could not load demo image");
                        captureResult = ESP_FAIL;
                    }
                    else
                    {
                        responseInPsram = true;
                    }
                }
                else if (fb->format == PIXFORMAT_JPEG)
                {
                    if (fb->buf == NULL || fb->len == 0)
                    {
                        captureResult = ESP_FAIL;
                    }
                    else
                    {
                        responseData = static_cast<uint8_t *>(malloc_psram_heap(
                            "HTTP JPEG copy", fb->len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
                        if (responseData == NULL)
                        {
                            LogFile.WriteToFile(ESP_LOG_ERROR, TAG, "CaptureToHTTP: unable to allocate JPEG copy");
                            captureResult = ESP_ERR_NO_MEM;
                        }
                        else
                        {
                            memcpy(responseData, fb->buf, fb->len);
                            responseLength = fb->len;
                            responseInPsram = true;
                        }
                    }
                }
                else if (!frame2jpg(fb, 80, &responseData, &responseLength) ||
                         responseData == NULL || responseLength == 0)
                {
                    if (responseData != NULL)
                    {
                        free(responseData);
                        responseData = NULL;
                    }
                    captureResult = ESP_FAIL;
                }

                frame.release();
            }

            if (captureResult == ESP_OK && useTemporaryPreview)
            {
                ScopedCameraLock cameraLock(m_cameraMutex);
                if (cameraLock.acquired()) m_previewCapturePending = false;
                else captureResult = ESP_ERR_TIMEOUT;
            }
        }
    }

    const int64_t captureEnd = esp_timer_get_time();
    if (captureResult == ESP_OK && responseData != NULL && responseLength > 0)
    {
        captureResult = httpd_resp_set_type(req, "image/jpeg");
        if (captureResult == ESP_OK)
        {
            captureResult = httpd_resp_set_hdr(req, "Content-Disposition", "inline; filename=raw.jpg");
        }
        if (captureResult == ESP_OK)
        {
            responseStarted = true;
            captureResult = httpd_resp_send(req, reinterpret_cast<const char *>(responseData),
                                            static_cast<ssize_t>(responseLength));
        }
    }
    else if (captureResult == ESP_OK)
    {
        captureResult = ESP_FAIL;
    }

    if (responseData != NULL)
    {
        if (responseInPsram)
        {
            free_psram_heap("HTTP image response", responseData);
        }
        else
        {
            free(responseData);
        }
        responseData = NULL;
    }

    ESP_LOGI(TAG, "HTTP JPEG capture: %uKB %ums",
             static_cast<unsigned int>(responseLength / 1024),
             static_cast<unsigned int>((captureEnd - captureStart) / 1000));

    if (captureResult != ESP_OK && !responseStarted)
    {
        httpd_resp_send_500(req);
    }
    return captureResult;
}

esp_err_t CCamera::CaptureToStream(httpd_req_t *req, bool FlashlightOn)
{
    if (req == NULL) return ESP_ERR_INVALID_ARG;

    {
        ScopedCameraOperationLock operationLock(m_cameraOperationMutex);
        if (!operationLock.acquired()) return ESP_ERR_TIMEOUT;
        const esp_err_t restoreResult = RestoreCommittedSettingsIfNeeded();
        if (restoreResult != ESP_OK) return restoreResult;
    }

    LogFile.WriteToFile(ESP_LOG_INFO, TAG, "Live stream started");
    ScopedCameraCaptureIndicators indicators(*this, FlashlightOn, FlashlightOn);

    esp_err_t result = httpd_resp_set_type(req, _STREAM_CONTENT_TYPE);
    if (result == ESP_OK)
    {
        result = httpd_resp_send_chunk(req, _STREAM_BOUNDARY, strlen(_STREAM_BOUNDARY));
    }

    // One warmup frame lets exposure and white balance settle before streaming.
    if (result == ESP_OK)
    {
        ScopedCameraOperationLock operationLock(m_cameraOperationMutex);
        if (!operationLock.acquired())
        {
            result = ESP_ERR_TIMEOUT;
        }
        else
        {
            ScopedCameraLock cameraLock(m_cameraMutex);
            if (!cameraLock.acquired())
            {
                result = ESP_ERR_TIMEOUT;
            }
            else
            {
                ScopedCameraFrame warmupFrame(esp_camera_fb_get(), m_cameraMutex);
            }
        }
    }

    char partBuffer[64];
    uint8_t *frameCopyBuffer = NULL;
    size_t frameCopyCapacity = 0;

    while (result == ESP_OK)
    {
        const int64_t frameStart = esp_timer_get_time();
        uint8_t *frameData = NULL;
        size_t frameLength = 0;
        bool frameDataOwned = false;

        {
            // Reserve the camera only long enough to acquire and detach a frame.
            // Network transmission below uses the independent copy and owns no
            // camera-driver or framebuffer resources.
            ScopedCameraOperationLock operationLock(m_cameraOperationMutex);
            if (!operationLock.acquired())
            {
                result = ESP_ERR_TIMEOUT;
            }
            else
            {
                camera_fb_t *fb = NULL;
                {
                    ScopedCameraLock cameraLock(m_cameraMutex);
                    if (!cameraLock.acquired())
                    {
                        result = ESP_ERR_TIMEOUT;
                    }
                    else
                    {
                        fb = esp_camera_fb_get();
                    }
                }

                if (result == ESP_OK && fb == NULL)
                {
                    LogFile.WriteToFile(ESP_LOG_ERROR, TAG, "CaptureToStream: Camera framebuffer not available");
                    result = ESP_FAIL;
                }

                if (result == ESP_OK)
                {
                    ScopedCameraFrame frame(fb, m_cameraMutex);
                    if (fb->format == PIXFORMAT_JPEG)
                    {
                        if (fb->buf == NULL || fb->len == 0)
                        {
                            result = ESP_FAIL;
                        }
                        else
                        {
                            if (fb->len > frameCopyCapacity)
                            {
                                uint8_t *newBuffer = static_cast<uint8_t *>(malloc_psram_heap(
                                    "Live stream JPEG copy", fb->len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
                                if (newBuffer == NULL)
                                {
                                    LogFile.WriteToFile(ESP_LOG_ERROR, TAG, "CaptureToStream: JPEG copy allocation failed");
                                    result = ESP_ERR_NO_MEM;
                                }
                                else
                                {
                                    if (frameCopyBuffer != NULL)
                                        free_psram_heap("Live stream JPEG copy", frameCopyBuffer);
                                    frameCopyBuffer = newBuffer;
                                    frameCopyCapacity = fb->len;
                                }
                            }

                            if (result == ESP_OK)
                            {
                                memcpy(frameCopyBuffer, fb->buf, fb->len);
                                frameData = frameCopyBuffer;
                                frameLength = fb->len;
                            }
                        }
                    }
                    else
                    {
                        if (!frame2jpg(fb, 80, &frameData, &frameLength) ||
                            frameData == NULL || frameLength == 0)
                        {
                            if (frameData != NULL)
                            {
                                free(frameData);
                                frameData = NULL;
                            }
                            result = ESP_FAIL;
                        }
                        else
                        {
                            frameDataOwned = true;
                        }
                    }

                    frame.release();
                }
            }
        }

        // All camera resources are released before any potentially blocking
        // socket operation. A slow or disconnected client cannot starve the flow.
        if (result == ESP_OK)
        {
            const int headerLength = snprintf(partBuffer, sizeof(partBuffer), _STREAM_PART,
                                               static_cast<unsigned int>(frameLength));
            if (headerLength < 0 || static_cast<size_t>(headerLength) >= sizeof(partBuffer))
            {
                result = ESP_FAIL;
            }
            else
            {
                result = httpd_resp_send_chunk(req, partBuffer, static_cast<size_t>(headerLength));
            }

            if (result == ESP_OK)
            {
                result = httpd_resp_send_chunk(req, reinterpret_cast<const char *>(frameData),
                                               static_cast<ssize_t>(frameLength));
            }
            if (result == ESP_OK)
            {
                result = httpd_resp_send_chunk(req, _STREAM_BOUNDARY, strlen(_STREAM_BOUNDARY));
            }
        }

        if (frameDataOwned && frameData != NULL) free(frameData);

        if (result != ESP_OK) break;

        const int64_t frameEnd = esp_timer_get_time();
        ESP_LOGD(TAG, "Stream frame: %uKB %ums",
                 static_cast<unsigned int>(frameLength / 1024),
                 static_cast<unsigned int>((frameEnd - frameStart) / 1000));
        const int64_t frameDurationMs = (frameEnd - frameStart) / 1000;
        if (CAM_LIVESTREAM_REFRESHRATE > frameDurationMs)
        {
            const TickType_t delayTicks =
                pdMS_TO_TICKS(CAM_LIVESTREAM_REFRESHRATE - frameDurationMs);
            vTaskDelay(delayTicks);
        }
    }

    if (frameCopyBuffer != NULL)
        free_psram_heap("Live stream JPEG copy", frameCopyBuffer);

    LogFile.WriteToFile(ESP_LOG_INFO, TAG, "Live stream stopped");
    return result;
}

void CCamera::UpdateFlashOutputLocked(void)
{
    const bool active = m_manualFlashOn || m_captureFlashUsers > 0;
#ifdef USE_PWM_LEDFLASH
    const uint32_t duty = active ? static_cast<uint32_t>(LedIntensity) : 0U;
    ESP_ERROR_CHECK(ledc_set_duty(LEDC_MODE, LEDC_CHANNEL, duty));
    ESP_ERROR_CHECK(ledc_update_duty(LEDC_MODE, LEDC_CHANNEL));
#else
    // The camera owns the board flash LED independently of the user GPIO handler.
    gpio_pad_select_gpio(FLASH_GPIO);
    gpio_set_direction(FLASH_GPIO, GPIO_MODE_OUTPUT);
    gpio_set_level(FLASH_GPIO, active ? 1 : 0);
#endif
}

void CCamera::UpdateStatusLedOutputLocked(void)
{
    if (xHandle_task_StatusLED != NULL) return;

    const bool active = m_manualStatusLedOn || m_captureStatusLedUsers > 0;
    gpio_pad_select_gpio(BLINK_GPIO);
    gpio_set_direction(BLINK_GPIO, GPIO_MODE_OUTPUT);
    // The on-board status LED is active-low.
    gpio_set_level(BLINK_GPIO, active ? 0 : 1);
}

void CCamera::SetCaptureFlashActive(bool active)
{
    // Indicator reference counts must always be balanced, even during long captures.
    ScopedCameraOperationLock operationLock(m_cameraOperationMutex, portMAX_DELAY);
    if (!operationLock.acquired()) return;
    ScopedCameraLock cameraLock(m_cameraMutex, portMAX_DELAY);
    if (!cameraLock.acquired()) return;

    if (active)
    {
        if (m_captureFlashUsers < UINT32_MAX) ++m_captureFlashUsers;
    }
    else if (m_captureFlashUsers > 0)
    {
        --m_captureFlashUsers;
    }
    UpdateFlashOutputLocked();
}

void CCamera::SetCaptureStatusLedActive(bool active)
{
    // Indicator reference counts must always be balanced, even during long captures.
    ScopedCameraOperationLock operationLock(m_cameraOperationMutex, portMAX_DELAY);
    if (!operationLock.acquired()) return;
    ScopedCameraLock cameraLock(m_cameraMutex, portMAX_DELAY);
    if (!cameraLock.acquired()) return;

    if (active)
    {
        if (m_captureStatusLedUsers < UINT32_MAX) ++m_captureStatusLedUsers;
    }
    else if (m_captureStatusLedUsers > 0)
    {
        --m_captureStatusLedUsers;
    }
    UpdateStatusLedOutputLocked();
}

void CCamera::LightOnOff(bool status)
{
    ScopedCameraOperationLock operationLock(m_cameraOperationMutex);
    if (!operationLock.acquired()) return;
    ScopedCameraLock cameraLock(m_cameraMutex);
    if (!cameraLock.acquired())
    {
        ESP_LOGW(TAG, "LightOnOff: camera mutex unavailable");
        return;
    }

    m_manualFlashOn = status;
    UpdateFlashOutputLocked();
}

void CCamera::LEDOnOff(bool status)
{
    ScopedCameraOperationLock operationLock(m_cameraOperationMutex);
    if (!operationLock.acquired()) return;
    ScopedCameraLock cameraLock(m_cameraMutex);
    if (!cameraLock.acquired()) return;

    m_manualStatusLedOn = status;
    UpdateStatusLedOutputLocked();
}

void CCamera::SetImageWidthHeightFromResolution(CameraSettings &settings)
{
    switch (settings.ImageFrameSize)
    {
    case FRAMESIZE_QVGA:
        settings.ImageWidth = 320;
        settings.ImageHeight = 240;
        break;
    case FRAMESIZE_VGA:
        settings.ImageWidth = CAMERA_MAX_FRAME_WIDTH;
        settings.ImageHeight = CAMERA_MAX_FRAME_HEIGHT;
        break;
    default:
        // Higher resolutions overload the ESP32 image-processing pipeline.
        // Zoom is implemented by sensor-side windowing, while the output stays VGA.
        ESP_LOGW(TAG, "Frame size %d exceeds the supported VGA limit; forcing VGA",
                 static_cast<int>(settings.ImageFrameSize));
        settings.ImageFrameSize = FRAMESIZE_VGA;
        settings.ImageWidth = CAMERA_MAX_FRAME_WIDTH;
        settings.ImageHeight = CAMERA_MAX_FRAME_HEIGHT;
        break;
    }
}

void CCamera::useDemoMode(void)
{
    ScopedCameraOperationLock operationLock(m_cameraOperationMutex);
    if (!operationLock.acquired()) return;

    char line[50];
    m_demoFiles.clear();
    FILE *fd = fopen("/sdcard/demo/files.txt", "r");
    if (fd == NULL) {
        LogFile.WriteToFile(ESP_LOG_ERROR, TAG, "Can not start Demo mode: '/sdcard/demo/files.txt' is missing!");
        CCstatus.DemoMode = false;
        return;
    }
    while (fgets(line, sizeof(line), fd) != NULL) {
        size_t length = strlen(line);
        while (length > 0 && (line[length-1] == '\n' || line[length-1] == '\r')) line[--length] = '\0';
        if (length > 0) m_demoFiles.push_back(line);
    }
    fclose(fd);
    if (m_demoFiles.empty()) {
        LogFile.WriteToFile(ESP_LOG_ERROR, TAG, "Can not start Demo mode: files.txt contains no image names");
        CCstatus.DemoMode = false;
        return;
    }
    LogFile.WriteToFile(ESP_LOG_INFO, TAG, "Using Demo mode (" + std::to_string(m_demoFiles.size()) + " files) instead of real camera image!");
    for (const auto& file : m_demoFiles) LogFile.WriteToFile(ESP_LOG_DEBUG, TAG, file);
    CCstatus.DemoMode = true;
}

bool CCamera::loadNextDemoImage(uint8_t **data, size_t *length)
{
    if (data == NULL || length == NULL || m_demoFiles.empty()) return false;
    *data = NULL;
    *length = 0;

    const size_t index = static_cast<size_t>(getCountFlowRounds()) % m_demoFiles.size();
    const std::string filename = "/sdcard/demo/" + m_demoFiles[index];
    LogFile.WriteToFile(ESP_LOG_DEBUG, TAG, "Using " + filename + " as demo image");

    FILE *fp = fopen(filename.c_str(), "rb");
    if (fp == NULL) return false;
    const long fileSize = GetFileSize(filename);
    if (fileSize <= 0 || fileSize > DEMO_IMAGE_SIZE) {
        fclose(fp);
        LogFile.WriteToFile(ESP_LOG_ERROR, TAG, "Demo image has invalid size: " + std::to_string(fileSize));
        return false;
    }

    uint8_t *buffer = static_cast<uint8_t*>(malloc_psram_heap(
        "Demo image frame", static_cast<size_t>(fileSize), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (buffer == NULL) {
        fclose(fp);
        LogFile.WriteToFile(ESP_LOG_ERROR, TAG, "Demo image PSRAM allocation failed");
        return false;
    }

    const size_t readBytes = fread(buffer, 1, static_cast<size_t>(fileSize), fp);
    const bool readOkay = (readBytes == static_cast<size_t>(fileSize)) && (ferror(fp) == 0);
    fclose(fp);
    if (!readOkay) {
        free_psram_heap("Demo image frame (short read)", buffer);
        return false;
    }

    *data = buffer;
    *length = readBytes;
    return true;
}


long CCamera::GetFileSize(std::string filename)
{
    struct stat stat_buf;
    long rc = stat(filename.c_str(), &stat_buf);
    return rc == 0 ? stat_buf.st_size : -1;
}
